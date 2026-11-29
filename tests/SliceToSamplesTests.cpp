// Chopping audio into slices, saving them as samples and filling the bundled
// DrumMachine (and Sampler) with them. Pure checks plus the real built VST3s
// hosted the way the app hosts them.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "hosting/HostedPluginState.h"
#include "hosting/PluginStateChange.h"
#include "io/AudioSlicer.h"
#include "io/DrumMachineKit.h"
#include "io/SliceExport.h"
#include "core/SampleIO.h"

using namespace dishsoap;
using Catch::Approx;

namespace
{
    std::unique_ptr<juce::AudioPluginInstance> loadBundled (const char* bundlePath,
                                                            juce::PluginDescription* descriptionOut = nullptr)
    {
        juce::VST3PluginFormat format;
        juce::OwnedArray<juce::PluginDescription> descriptions;
        // TARGET_FILE_DIR ends in Contents/<arch>; JUCE wants the bundle path itself.
        const auto path = juce::File (bundlePath).getFullPathName();
        INFO (path);
        REQUIRE (juce::File (path).isDirectory());
        format.findAllTypesForFile (descriptions, path);
        REQUIRE (descriptions.size() == 1);
        if (descriptionOut != nullptr)
            *descriptionOut = *descriptions[0];
        juce::String error;
        auto instance = format.createInstanceFromDescription (*descriptions[0], 48000.0, 512, error);
        INFO (error);
        REQUIRE (instance != nullptr);
        instance->setPlayConfigDetails (0, 2, 48000.0, 512);
        instance->prepareToPlay (48000.0, 512);
        return instance;
    }

    juce::AudioBuffer<float> sine (double rate, double seconds, double hz, float level = 0.5f)
    {
        juce::AudioBuffer<float> buffer (1, (int) std::lround (rate * seconds));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (0, i, level * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / rate));
        return buffer;
    }

    // Peak of the instance's output for one note held for `blocks` blocks.
    float renderNotePeak (juce::AudioPluginInstance& instance, int note, int blocks = 20)
    {
        juce::AudioBuffer<float> block (2, 512);
        float peak = 0.0f;
        for (int b = 0; b < blocks; ++b)
        {
            juce::MidiBuffer midi;
            if (b == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 127), 0);
            block.clear();
            instance.processBlock (block, midi);
            peak = juce::jmax (peak, block.getMagnitude (0, block.getNumSamples()));
        }
        return peak;
    }

    // Drum-like hits: a click of noise over a decaying low tone, at `times`.
    juce::AudioBuffer<float> hits (double rate, double seconds, const std::vector<double>& times,
                                   const std::vector<float>& levels = {})
    {
        juce::AudioBuffer<float> buffer (2, (int) std::lround (rate * seconds));
        buffer.clear();
        juce::Random random (1234);
        for (size_t h = 0; h < times.size(); ++h)
        {
            const float level = h < levels.size() ? levels[h] : 0.8f;
            const int start = (int) std::lround (times[h] * rate);
            const int length = juce::jmin ((int) (rate * 0.25), buffer.getNumSamples() - start);
            for (int i = 0; i < length; ++i)
            {
                const double t = i / rate;
                const float body = (float) (std::sin (juce::MathConstants<double>::twoPi * 90.0 * t)
                                            * std::exp (-t * 18.0));
                const float click = (random.nextFloat() * 2.0f - 1.0f) * (float) std::exp (-t * 120.0);
                const float sample = level * (0.7f * body + 0.3f * click);
                for (int c = 0; c < 2; ++c)
                    buffer.addSample (c, start + i, sample);
            }
        }
        return buffer;
    }

    juce::AudioBuffer<float> constant (int channels, int samples, float value)
    {
        juce::AudioBuffer<float> buffer (channels, samples);
        for (int c = 0; c < channels; ++c)
            juce::FloatVectorOperations::fill (buffer.getWritePointer (c), value, samples);
        return buffer;
    }

    std::unique_ptr<juce::AudioBuffer<float>> readWav (const juce::File& file, double* rateOut = nullptr,
                                                       int* bitsOut = nullptr)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release(), true));
        if (reader == nullptr)
            return nullptr;
        auto audio = std::make_unique<juce::AudioBuffer<float>> ((int) reader->numChannels,
                                                                 (int) reader->lengthInSamples);
        reader->read (audio.get(), 0, (int) reader->lengthInSamples, 0, true, true);
        if (rateOut != nullptr) *rateOut = reader->sampleRate;
        if (bitsOut != nullptr) *bitsOut = (int) reader->bitsPerSample;
        return audio;
    }

    juce::XmlElement* pad (juce::XmlElement& kit, int index)
    {
        auto pads = drum_kit::padElements (kit);
        return juce::isPositiveAndBelow (index, (int) pads.size()) ? pads[(size_t) index] : nullptr;
    }

    std::unique_ptr<juce::XmlElement> kitOf (juce::AudioPluginInstance& instance)
    {
        juce::MemoryBlock hosted;
        instance.getStateInformation (hosted);
        return hosted_state::pluginXml (hosted);
    }

    juce::MemoryBlock rawSamplerState (const juce::AudioBuffer<float>& audio, double rate)
    {
        juce::XmlElement state ("DishSoapSampler");
        state.setAttribute ("version", 2);
        auto* zones = state.createNewChildElement ("Zones");
        for (int i = 0; i < 2; ++i)
        {
            auto* zone = zones->createNewChildElement ("Zone");
            zone->setAttribute ("name", "Slice " + juce::String (i + 1));
            zone->setAttribute ("rate", rate);
            zone->setAttribute ("keyLow", 36 + i);
            zone->setAttribute ("keyHigh", 36 + i);
            zone->setAttribute ("root", 36 + i);
            zone->addTextElement (encodeAudioBase64 (audio, rate));
        }
        return hosted_state::binaryFromXml (state);
    }

    juce::StringArray samplerZoneNames (juce::AudioPluginInstance& instance)
    {
        juce::MemoryBlock hosted;
        instance.getStateInformation (hosted);
        auto xml = hosted_state::pluginXml (hosted);
        REQUIRE (xml != nullptr);
        juce::StringArray names;
        if (auto* zones = xml->getChildByName ("Zones"))
            for (auto* zone : zones->getChildWithTagNameIterator ("Zone"))
                names.add (zone->getStringAttribute ("name"));
        return names;
    }
}

TEST_CASE ("A VST3 Sampler ignores its raw state but loads it inside the host envelope",
           "[slices][hosted][sampler]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::PluginDescription description;
    auto sampler = loadBundled (DISHSOAP_SAMPLER_VST3_PATH, &description);
    REQUIRE (hosted_state::isVst3Format (description));

    const auto audio = sine (48000.0, 0.5, 220.0);
    const auto raw = rawSamplerState (audio, 48000.0);

    // What "Send to sampler" and the Auto-sampler used to store: JUCE's VST3
    // host finds no <IComponent> in it and applies nothing.
    const auto before = samplerZoneNames (*sampler);
    sampler->setStateInformation (raw.getData(), (int) raw.getSize());
    CHECK (samplerZoneNames (*sampler) == before);
    CHECK (! samplerZoneNames (*sampler).contains ("Slice 1"));

    const auto hosted = hosted_state::hostedStateFor (description, raw);
    REQUIRE (hosted_state::isVst3Envelope (hosted));
    CHECK (hosted_state::pluginState (hosted) == raw);
    sampler->setStateInformation (hosted.getData(), (int) hosted.getSize());
    CHECK (samplerZoneNames (*sampler) == juce::StringArray { "Slice 1", "Slice 2" });
    CHECK (renderNotePeak (*sampler, 37) > 0.05f);
}

// ── Finding cuts ──────────────────────────────────────────────────────────────

TEST_CASE ("Transient detection cuts just before each hit", "[slices][transients]")
{
    constexpr double rate = 48000.0;
    const std::vector<double> onsets { 0.25, 0.75, 1.125, 1.6 };
    const auto audio = hits (rate, 2.0, onsets);
    const auto cuts = audio_slicer::detectTransients (audio, rate, 0.5f);
    REQUIRE (cuts.size() == onsets.size());
    for (size_t i = 0; i < cuts.size(); ++i)
    {
        INFO ("hit " << i << " at " << onsets[i] << ", cut at " << cuts[i]);
        CHECK (cuts[i] <= onsets[i] + 0.0005);   // never shaves the attack
        CHECK (cuts[i] >= onsets[i] - 0.006);    // and no long silent lead-in
    }

    // Silence, and audio too short to judge, give no cuts.
    juce::AudioBuffer<float> silence (2, (int) rate);
    silence.clear();
    CHECK (audio_slicer::detectTransients (silence, rate, 1.0f).empty());
    CHECK (audio_slicer::detectTransients (constant (1, 1000, 0.5f), rate, 1.0f).empty());
}

TEST_CASE ("Higher transient sensitivity finds quieter hits too", "[slices][transients]")
{
    constexpr double rate = 44100.0;
    // Loud hits with ghost notes 30 dB down between them.
    const auto audio = hits (rate, 2.0, { 0.2, 0.45, 0.7, 0.95, 1.2, 1.45 },
                             { 0.9f, 0.03f, 0.9f, 0.03f, 0.9f, 0.03f });
    size_t previous = 0;
    for (const float sensitivity : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
    {
        const auto found = audio_slicer::detectTransients (audio, rate, sensitivity).size();
        INFO ("sensitivity " << sensitivity << " found " << found);
        CHECK (found >= previous);
        previous = found;
    }
    CHECK (audio_slicer::detectTransients (audio, rate, 0.0f).size() >= 3);
    CHECK (audio_slicer::detectTransients (audio, rate, 1.0f).size() == 6);

    // The minimum gap keeps one cut per hit, even for a flam.
    const auto flam = hits (rate, 1.0, { 0.3, 0.32 });
    CHECK (audio_slicer::detectTransients (flam, rate, 1.0f, 0.05).size() == 1);
}

TEST_CASE ("Grid, bar and equal cuts", "[slices][grid]")
{
    // 2 s at 120 BPM: a beat is 0.5 s.
    const auto eighths = audio_slicer::gridCuts (2.0, 0.5, audio_slicer::constantTempo (120.0));
    REQUIRE (eighths.size() == 7);
    CHECK (eighths.front() == Approx (0.25));
    CHECK (eighths.back() == Approx (1.75));

    // Bars of 4 beats over 5 s at 120 BPM: cuts at 2 s and 4 s.
    const auto bars = audio_slicer::gridCuts (5.0, 4.0, audio_slicer::constantTempo (120.0));
    CHECK (bars == std::vector<double> { 2.0, 4.0 });

    // A tempo map: the first two beats at 120 BPM, then 60 BPM.
    auto map = [] (double beat) { return beat <= 2.0 ? beat * 0.5 : 1.0 + (beat - 2.0); };
    const auto changing = audio_slicer::gridCuts (3.0, 1.0, map);
    REQUIRE (changing.size() == 3);
    CHECK (changing[0] == Approx (0.5));
    CHECK (changing[1] == Approx (1.0));
    CHECK (changing[2] == Approx (2.0));

    // A cut landing on the end is not a slice.
    CHECK (audio_slicer::gridCuts (1.0, 1.0, audio_slicer::constantTempo (120.0)) == std::vector<double> { 0.5 });
    CHECK (audio_slicer::gridCuts (1.0, 0.0, audio_slicer::constantTempo (120.0)).empty());

    const auto parts = audio_slicer::equalCuts (3.0, 4);
    REQUIRE (parts.size() == 3);
    CHECK (parts[0] == Approx (0.75));
    CHECK (parts[2] == Approx (2.25));
    CHECK (audio_slicer::equalCuts (3.0, 1).empty());
    CHECK ((int) audio_slicer::equalCuts (100.0, 1000).size() == audio_slicer::maximumSlices - 1);
}

TEST_CASE ("Slice points can be added, moved and removed by hand", "[slices][edit]")
{
    audio_slicer::SliceSet slices (4.0);
    CHECK (slices.numSlices() == 1);
    CHECK (slices.sliceStart (0) == 0.0);
    CHECK (slices.sliceEnd (0) == 4.0);

    slices.setCuts ({ 3.0, 1.0, std::nan (""), 1.004, -1.0, 4.0 });
    CHECK (slices.getCuts() == std::vector<double> { 1.0, 3.0 });   // sorted, junk and crowded cuts dropped
    CHECK (slices.numSlices() == 3);
    CHECK (slices.sliceAt (0.5) == 0);
    CHECK (slices.sliceAt (1.0) == 1);
    CHECK (slices.sliceAt (3.5) == 2);

    CHECK (slices.addCut (2.0) == 1);
    CHECK (slices.getCuts() == std::vector<double> { 1.0, 2.0, 3.0 });
    CHECK (slices.addCut (2.005) == -1);    // too close to a neighbour
    CHECK (slices.cutNear (2.03, 0.05) == 1);
    CHECK (slices.cutNear (2.5, 0.05) == -1);

    // A moved cut stays between its neighbours.
    CHECK (slices.moveCut (1, 2.5) == Approx (2.5));
    CHECK (slices.moveCut (1, 10.0) == Approx (3.0 - audio_slicer::minimumSliceSeconds));
    CHECK (slices.moveCut (1, 0.0) == Approx (1.0 + audio_slicer::minimumSliceSeconds));
    CHECK (slices.moveCut (7, 1.0) == 0.0);

    CHECK (slices.removeCut (0));
    CHECK (slices.numSlices() == 3);
    CHECK_FALSE (slices.removeCut (5));

    // At most maximumSlices: the rest are dropped and reported.
    std::vector<double> many;
    for (int i = 1; i < 300; ++i)
        many.push_back (i * 0.01 + 0.001);
    slices.setCuts (many);
    CHECK (slices.numSlices() == audio_slicer::maximumSlices);
    CHECK (slices.wasTruncated());
    CHECK (slices.addCut (3.9) == -1);
    slices.setCuts ({ 2.0 });
    CHECK_FALSE (slices.wasTruncated());
}

TEST_CASE ("Cuts snap to a zero crossing and slices fade at their edges", "[slices][render]")
{
    constexpr double rate = 48000.0;
    const auto tone = sine (rate, 1.0, 100.0);   // crosses zero every 5 ms
    const double snapped = audio_slicer::snapToZeroCrossing (tone, rate, 0.0112);
    CHECK (std::abs (snapped - 0.01) < 0.0005);
    CHECK (std::abs (tone.getSample (0, (int) std::lround (snapped * rate))) < 0.01f);

    const auto flat = constant (2, (int) rate, 0.5f);
    const auto slice = audio_slicer::renderSlice (flat, rate, 0.25, 0.5);
    REQUIRE (slice.getNumChannels() == 2);
    REQUIRE (slice.getNumSamples() == 12000);
    CHECK (slice.getSample (0, 0) == Approx (0.0f));
    CHECK (slice.getSample (1, slice.getNumSamples() - 1) < 0.01f);
    CHECK (slice.getSample (0, 6000) == Approx (0.5f));
    // 0.5 ms in, 4 ms out.
    CHECK (slice.getSample (0, 30) == Approx (0.5f));
    CHECK (slice.getSample (0, slice.getNumSamples() - 200) == Approx (0.5f));
    CHECK (slice.getSample (0, slice.getNumSamples() - 100) < 0.4f);

    const auto raw = audio_slicer::renderSlice (flat, rate, 0.25, 0.5, false);
    CHECK (raw.getSample (0, 0) == Approx (0.5f));
    CHECK (raw.getSample (0, raw.getNumSamples() - 1) == Approx (0.5f));

    // A very short slice keeps most of its level.
    const auto tiny = audio_slicer::renderSlice (flat, rate, 0.0, 0.002);
    CHECK (tiny.getSample (0, tiny.getNumSamples() / 2) == Approx (0.5f));

    audio_slicer::SliceSet slices (1.0);
    slices.setCuts ({ 0.25, 0.75 });
    const auto all = audio_slicer::renderSlices (flat, rate, slices);
    REQUIRE (all.size() == 3);
    CHECK (all[0].getNumSamples() + all[1].getNumSamples() + all[2].getNumSamples() == (int) rate);
}

// ── Saving ────────────────────────────────────────────────────────────────────

TEST_CASE ("Slices save as numbered WAV files in the chosen folder", "[slices][save]")
{
    CHECK (slice_export::baseName ("  Amen break  ") == "Amen break");
    CHECK (slice_export::baseName ("a/b:c") == juce::File::createLegalFileName ("a/b:c"));
    CHECK (slice_export::baseName ("..") == "Slices");
    CHECK (slice_export::baseName ("") == "Slices");
    CHECK (slice_export::sliceName ("Loop", 0, 8) == "Loop 01");
    CHECK (slice_export::sliceName ("Loop", 9, 16) == "Loop 10");
    CHECK (slice_export::sliceName ("Loop", 4, 128) == "Loop 005");
    CHECK (slice_export::defaultFolder (juce::File ("/music"), "Loop") == juce::File ("/music/Slices/Loop"));

    juce::TemporaryFile scratch;
    const auto folder = scratch.getFile().getChildFile ("Kit");
    constexpr double rate = 44100.0;
    std::vector<juce::AudioBuffer<float>> slices { constant (2, 441, 0.25f), constant (2, 882, -0.5f),
                                                   constant (2, 100, 0.75f) };

    const auto result = slice_export::write (folder, "Loop", slices, rate);
    REQUIRE (result.ok());
    REQUIRE (result.written.size() == 3);
    CHECK (result.written[0] == folder.getChildFile ("Loop 01.wav"));
    CHECK (result.written[2] == folder.getChildFile ("Loop 03.wav"));
    CHECK (folder.findChildFiles (juce::File::findFiles, false).size() == 3);   // no temporaries left

    double readRate = 0.0;
    int bits = 0;
    const auto second = readWav (result.written[1], &readRate, &bits);
    REQUIRE (second != nullptr);
    CHECK (readRate == rate);
    CHECK (bits == 24);
    CHECK (second->getNumChannels() == 2);
    CHECK (second->getNumSamples() == 882);
    CHECK (second->getSample (1, 400) == Approx (-0.5f).margin (1.0e-5));

    // Saving again replaces the files.
    std::vector<juce::AudioBuffer<float>> replacement { constant (1, 50, 0.1f), constant (1, 60, 0.2f),
                                                        constant (1, 70, 0.3f) };
    CHECK (slice_export::existingFiles (slice_export::targetFiles (folder, "Loop", 3)).size() == 3);
    REQUIRE (slice_export::write (folder, "Loop", replacement, rate).ok());
    CHECK (readWav (folder.getChildFile ("Loop 02.wav"))->getNumSamples() == 60);

    // Past full scale it saves 32-bit float, so nothing heard is clipped.
    std::vector<juce::AudioBuffer<float>> hot { constant (1, 100, 1.5f) };
    REQUIRE (slice_export::write (folder, "Hot", hot, rate).ok());
    const auto hotRead = readWav (folder.getChildFile ("Hot 01.wav"), nullptr, &bits);
    CHECK (bits == 32);
    CHECK (hotRead->getSample (0, 50) == Approx (1.5f));
}

TEST_CASE ("A cancelled save writes no files and keeps the old ones", "[slices][save]")
{
    juce::TemporaryFile scratch;
    const auto folder = scratch.getFile();
    constexpr double rate = 48000.0;
    std::vector<juce::AudioBuffer<float>> first { constant (1, 100, 0.1f), constant (1, 100, 0.1f) };
    REQUIRE (slice_export::write (folder, "Loop", first, rate).ok());

    std::vector<juce::AudioBuffer<float>> second { constant (1, 300, 0.2f), constant (1, 300, 0.2f),
                                                   constant (1, 300, 0.2f) };
    int calls = 0;
    const auto cancelled = slice_export::write (folder, "Loop", second, rate,
                                                [&calls] (double) { return ++calls < 3; });
    CHECK_FALSE (cancelled.ok());
    CHECK (cancelled.written.isEmpty());
    CHECK (folder.findChildFiles (juce::File::findFiles, false).size() == 2);
    CHECK (readWav (folder.getChildFile ("Loop 01.wav"))->getNumSamples() == 100);
    CHECK_FALSE (folder.getChildFile ("Loop 3.wav").exists());

    CHECK_FALSE (slice_export::write (folder, "Loop", {}, rate).ok());
}

// ── Filling DrumMachine ───────────────────────────────────────────────────────

TEST_CASE ("A new kit puts one slice on each pad from C1", "[slices][drumkit]")
{
    const auto a = constant (1, 100, 0.1f), b = constant (1, 200, 0.2f);
    const auto kit = drum_kit::newKit ({ { "Loop 01", &a, 44100.0 }, { "Loop 02", &b, 44100.0 } });
    REQUIRE (kit->hasTagName (drum_kit::rootTag));
    REQUIRE (drum_kit::padElements (*kit).size() == 16);
    CHECK (drum_kit::countPadsWithSamples (*kit) == 2);
    const auto notes = drum_kit::padNotes (*kit);
    CHECK (notes[0] == 36);
    CHECK (notes[15] == 51);
    CHECK (pad (*kit, 0)->getStringAttribute ("name") == "Loop 01");
    CHECK (pad (*kit, 1)->getBoolAttribute ("hold"));
    CHECK (pad (*kit, 2)->getStringAttribute ("name") == "-");
    CHECK (pad (*kit, 4)->getIntAttribute ("choke") == 0);   // no hi-hat choke between slices

    auto* layer = pad (*kit, 1)->getChildByName ("Layer");
    REQUIRE (layer != nullptr);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto decoded = decodeAudioBase64 (formats, layer->getAllSubText());
    REQUIRE (decoded.buffer != nullptr);
    CHECK (decoded.sampleRate == 44100.0);
    CHECK (decoded.buffer->getNumSamples() == 200);
}

TEST_CASE ("Filling an existing kit replaces only the slice pads' samples", "[slices][drumkit]")
{
    juce::XmlElement kit (drum_kit::rootTag);
    for (int i = 0; i < 16; ++i)
    {
        auto* p = kit.createNewChildElement ("Pad");
        p->setAttribute ("note", 60 + i);
        p->setAttribute ("name", "Old " + juce::String (i));
        p->setAttribute ("choke", i == 1 ? 2 : 0);
        p->setAttribute ("gain", -3.0);
        p->setAttribute ("start", 0.3);
        p->setAttribute ("reverse", true);
        p->createNewChildElement ("Layer")->addTextElement ("old-audio");
        p->createNewChildElement ("Layer")->addTextElement ("old-audio-2");
    }
    pad (kit, 3)->deleteAllChildElements();
    pad (kit, 3)->addTextElement ("legacy-one-sample-pad");

    const auto a = constant (1, 100, 0.1f);
    std::vector<drum_kit::Slice> slices;
    for (int i = 0; i < 4; ++i)
        slices.push_back ({ "S " + juce::String (i + 1), &a, 48000.0 });

    juce::XmlElement kept (kit);
    CHECK (drum_kit::fillPads (kept, slices, false) == 4);
    for (int i = 0; i < 4; ++i)
    {
        auto* p = pad (kept, i);
        INFO ("pad " << i);
        CHECK (p->getStringAttribute ("name") == "S " + juce::String (i + 1));
        CHECK (p->getNumChildElements() == 1);
        CHECK (p->getIntAttribute ("note") == 60 + i);        // the pad's own settings stay
        CHECK (p->getDoubleAttribute ("gain") == -3.0);
        CHECK (p->getDoubleAttribute ("start") == 0.0);       // the old sample's trim does not
        CHECK_FALSE (p->getBoolAttribute ("reverse"));
        CHECK (p->getBoolAttribute ("hold"));
    }
    CHECK (pad (kept, 1)->getIntAttribute ("choke") == 2);
    CHECK_FALSE (pad (kept, 3)->getAllSubText().contains ("legacy"));
    CHECK (pad (kept, 4)->getStringAttribute ("name") == "Old 4");
    CHECK (pad (kept, 4)->getNumChildElements() == 2);
    CHECK (pad (kept, 15)->getNumChildElements() == 2);
    CHECK (drum_kit::padNotes (kept)[2] == 62);

    juce::XmlElement emptied (kit);
    CHECK (drum_kit::fillPads (emptied, slices, true) == 4);
    CHECK (drum_kit::countPadsWithSamples (emptied) == 4);
    CHECK (pad (emptied, 4)->getStringAttribute ("name") == "-");
    CHECK (pad (emptied, 4)->getIntAttribute ("note") == 64);

    // Seventeen slices fill sixteen pads.
    std::vector<drum_kit::Slice> many (17, drum_kit::Slice { "x", &a, 48000.0 });
    juce::XmlElement full (kit);
    CHECK (drum_kit::fillPads (full, many, false) == 16);

    juce::XmlElement other ("DishSoapSampler");
    CHECK (drum_kit::fillPads (other, slices, false) == -1);
}

TEST_CASE ("The real DrumMachine VST3 plays slices sent through the host envelope",
           "[slices][drumkit][hosted]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    constexpr double rate = 48000.0;
    const auto first = sine (rate, 0.3, 200.0), second = sine (rate, 0.3, 300.0), third = sine (rate, 0.3, 400.0);

    SECTION ("a new DrumMachine track's kit")
    {
        juce::PluginDescription description;
        auto drums = loadBundled (DISHSOAP_DRUMS_VST3_PATH, &description);
        CHECK (drum_kit::isDrumMachine (description.name));
        const auto kit = drum_kit::newKit ({ { "Loop 01", &first, rate }, { "Loop 02", &second, rate },
                                             { "Loop 03", &third, rate } });
        const auto state = hosted_state::hostedStateFor (description, hosted_state::binaryFromXml (*kit));
        drums->setStateInformation (state.getData(), (int) state.getSize());

        const auto loaded = kitOf (*drums);
        REQUIRE (loaded != nullptr);
        CHECK (drum_kit::countPadsWithSamples (*loaded) == 3);
        CHECK (pad (*loaded, 2)->getStringAttribute ("name") == "Loop 03");
        CHECK (pad (*loaded, 2)->getBoolAttribute ("hold"));
        CHECK (renderNotePeak (*drums, 39) == 0.0f);   // pad 4 is empty
        CHECK (renderNotePeak (*drums, 36) > 0.1f);
        CHECK (renderNotePeak (*drums, 38) > 0.1f);
    }

    SECTION ("filling an existing DrumMachine keeps its other pads")
    {
        juce::PluginDescription description;
        auto drums = loadBundled (DISHSOAP_DRUMS_VST3_PATH, &description);
        // Start from a kit with samples on pads 1-3.
        const auto oldKit = drum_kit::newKit ({ { "Kick", &third, rate }, { "Snare", &third, rate },
                                                { "Clap", &third, rate } });
        auto oldState = hosted_state::hostedStateFor (description, hosted_state::binaryFromXml (*oldKit));
        drums->setStateInformation (oldState.getData(), (int) oldState.getSize());

        juce::MemoryBlock before;
        drums->getStateInformation (before);
        REQUIRE (hosted_state::isVst3Envelope (before));
        auto kit = hosted_state::pluginXml (before);
        REQUIRE (kit != nullptr);
        REQUIRE (drum_kit::fillPads (*kit, { { "Loop 01", &first, rate }, { "Loop 02", &second, rate } }, false) == 2);
        const auto after = hosted_state::withPluginState (before, hosted_state::binaryFromXml (*kit));
        drums->setStateInformation (after.getData(), (int) after.getSize());

        const auto filled = kitOf (*drums);
        REQUIRE (filled != nullptr);
        CHECK (pad (*filled, 0)->getStringAttribute ("name") == "Loop 01");
        CHECK (pad (*filled, 1)->getStringAttribute ("name") == "Loop 02");
        CHECK (pad (*filled, 2)->getStringAttribute ("name") == "Clap");
        CHECK (drum_kit::countPadsWithSamples (*filled) == 3);
        CHECK (renderNotePeak (*drums, 37) > 0.1f);   // the Clap is still there

        // Undo hands the old state back.
        drums->setStateInformation (before.getData(), (int) before.getSize());
        CHECK (pad (*kitOf (*drums), 0)->getStringAttribute ("name") == "Kick");
    }
}

TEST_CASE ("Filling a DrumMachine is one undo step that puts the old kit back", "[slices][undo]")
{
    const juce::MemoryBlock oldKit ("old", 3), newKit ("new", 3);
    std::map<juce::String, juce::MemoryBlock> plugins { { "drums", oldKit } };
    auto applier = std::make_shared<PluginStateChange::Applier> (
        [&plugins] (const juce::String& nodeId, const juce::MemoryBlock& state)
        {
            if (plugins.count (nodeId) == 0)
                return false;
            plugins[nodeId] = state;
            return true;
        });

    juce::UndoManager undo;
    undo.beginNewTransaction ("Send slices to DrumMachine");
    REQUIRE (undo.perform (new PluginStateChange (applier, "drums", oldKit, newKit)));
    CHECK (plugins["drums"] == newKit);
    REQUIRE (undo.undo());
    CHECK (plugins["drums"] == oldKit);
    REQUIRE (undo.redo());
    CHECK (plugins["drums"] == newKit);

    // A plug-in that is gone takes no undo step.
    undo.beginNewTransaction ("Send slices to DrumMachine");
    CHECK_FALSE (undo.perform (new PluginStateChange (applier, "missing", oldKit, newKit)));
    CHECK (undo.getUndoDescription() == "Send slices to DrumMachine");
    REQUIRE (undo.undo());
    CHECK (plugins["drums"] == oldKit);

    // Once the host has gone, a leftover step does nothing.
    undo.redo();
    *applier = nullptr;
    CHECK (undo.undo());
    CHECK (plugins["drums"] == newKit);
}
