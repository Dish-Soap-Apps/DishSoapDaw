#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/looper/Looper.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <thread>

using Catch::Approx;
using namespace dishsoap;

TEST_CASE ("Looper audio survives portable state, stopped capture and rate changes", "[looper-state]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    LooperProcessor source;
    auto set = [&] (const char* id, float v)
    { auto* p = source.apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (v)); };
    set ("quantize", 0); set ("wow", 0); set ("mutation", 0); set ("drive", 0);
    source.prepareToPlay (48000, 128);
    source.requestRecord();
    juce::AudioBuffer<float> input (2, 128);
    juce::MidiBuffer midi;
    for (int block = 0; block < 100; ++block)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 128; ++i)
                input.setSample (ch, i, .25f * std::sin ((float) (block * 128 + i) * .035f + (float) ch));
        source.processBlock (input, midi);
    }
    REQUIRE (source.hasUnsavedLoopChanges());
    juce::MemoryBlock state;
    source.getStateInformation (state); // save a still-recording prefix with the host stopped
    REQUIRE (state.getSize() > 12800 * 8);
    REQUIRE_FALSE (source.hasUnsavedLoopChanges());
    for (bool prepareFirst : { false, true })
    {
        LooperProcessor restored;
        if (prepareFirst) restored.prepareToPlay (48000, 128);
        restored.setStateInformation (state.getData(), (int) state.getSize());
        if (! prepareFirst) restored.prepareToPlay (48000, 128);
        input.clear(); restored.processBlock (input, midi);
        REQUIRE (input.getMagnitude (0, 128) > .01f);
        REQUIRE (restored.uiRecordedSeconds.load() == Approx (12800.0 / 48000.0).margin (1e-6));
        restored.prepareToPlay (96000, 257);
        input.clear(); restored.processBlock (input, midi);
        REQUIRE (input.getMagnitude (0, 128) > .01f);
        REQUIRE (restored.uiRecordedSeconds.load() == Approx (12800.0 / 48000.0).margin (1e-6));
        restored.prepareToPlay (44100, 64);
        input.clear(); restored.processBlock (input, midi);
        REQUIRE (input.getMagnitude (0, 128) > .01f);
        REQUIRE (restored.uiRecordedSeconds.load() == Approx (12800.0 / 48000.0).margin (1e-6));
    }
}

TEST_CASE ("Looper exports exact float audio and preserves stopped transport", "[looper-state]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    LooperProcessor processor;
    auto* quantise = processor.apvts.getParameter ("quantize"); quantise->setValueNotifyingHost (0);
    processor.prepareToPlay (48000, 128);
    processor.requestRecord();
    juce::AudioBuffer<float> audio (2, 128); juce::MidiBuffer midi;
    for (int block = 0; block < 10; ++block)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 128; ++i) audio.setSample (ch, i, ch == 0 ? .125f : -.25f);
        processor.processBlock (audio, midi);
    }
    processor.requestRecord(); audio.clear(); processor.processBlock (audio, midi);
    processor.requestPlay(); audio.clear(); processor.processBlock (audio, midi);
    REQUIRE (processor.uiState.load() == 5);
    juce::TemporaryFile temporary (".wav");
    REQUIRE (processor.exportLoop (temporary.getFile()).wasOk());
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    const auto exported = loadAudioFile (formats, temporary.getFile());
    REQUIRE (exported.buffer != nullptr);
    REQUIRE (exported.buffer->getNumSamples() == 1280);
    REQUIRE (exported.sampleRate == 48000);
    for (int i = 0; i < 1280; ++i)
    { REQUIRE (exported.buffer->getSample (0, i) == .125f); REQUIRE (exported.buffer->getSample (1, i) == -.25f); }
    REQUIRE (processor.hasUnsavedLoopChanges()); // exporting isn't a project save
    juce::MemoryBlock state; processor.getStateInformation (state);
    LooperProcessor restored; restored.setStateInformation (state.getData(), (int) state.getSize());
    restored.prepareToPlay (48000, 128);
    audio.clear(); restored.processBlock (audio, midi);
    REQUIRE (restored.uiState.load() == 5);
    REQUIRE (audio.getMagnitude (0, 128) == 0);
    restored.requestPlay(); restored.processBlock (audio, midi);
    REQUIRE (audio.getMagnitude (0, 128) > .01f);
}

TEST_CASE ("Looper accepts legacy parameter-only states and rejects damaged media", "[looper-state]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    LooperProcessor processor;
    auto xml = processor.apvts.copyState().createXml();
    juce::MemoryBlock legacy; juce::AudioProcessor::copyXmlToBinary (*xml, legacy);
    processor.prepareToPlay (48000, 128);
    processor.setStateInformation (legacy.getData(), (int) legacy.getSize());
    juce::AudioBuffer<float> audio (2, 128); audio.clear(); juce::MidiBuffer midi;
    processor.processBlock (audio, midi);
    REQUIRE (processor.uiState.load() == 0);
    auto* media = xml->createNewChildElement ("LooperAudio");
    media->setAttribute ("version", 1); media->setAttribute ("wav", "invalid audio");
    juce::MemoryBlock bad; juce::AudioProcessor::copyXmlToBinary (*xml, bad);
    processor.setStateInformation (bad.getData(), (int) bad.getSize());
    processor.processBlock (audio, midi);
    REQUIRE (processor.uiState.load() == 0);
}

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int oneBarSamples = 96000;

    void setValue (LooperProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    float sourceSample (int sample, int channel, double rate = sampleRate)
    {
        const double time = static_cast<double> (sample) / rate;
        const double beat = std::fmod (time, .5);
        const float envelope = .55f + .45f * static_cast<float> (std::exp (-beat * 8.0));
        const float fundamental = .13f * static_cast<float> (std::sin (
            juce::MathConstants<double>::twoPi * (channel == 0 ? 147.0 : 196.0) * time));
        const float overtone = .055f * static_cast<float> (std::sin (
            juce::MathConstants<double>::twoPi * (channel == 0 ? 441.0 : 392.0) * time));
        return (fundamental + overtone) * envelope;
    }

    void configureClean (LooperProcessor& processor)
    {
        setValue (processor, "bars", 0);
        setValue (processor, "quantize", 1);
        setValue (processor, "followTempo", 1);
        setValue (processor, "reverse", 0);
        setValue (processor, "halfSpeed", 0);
        setValue (processor, "input", 0);
        setValue (processor, "overdub", 1);
        setValue (processor, "decay", 1);
        setValue (processor, "mutation", 0);
        setValue (processor, "wow", 0);
        setValue (processor, "tone", 16000);
        setValue (processor, "drive", 0);
        setValue (processor, "mix", 1);
        setValue (processor, "output", 0);
    }

    void processSignal (LooperProcessor& processor, int totalSamples, int blockSize,
                        bool signal, int sourceOffset = 0, double rate = sampleRate)
    {
        juce::MidiBuffer midi;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count); audio.clear();
            if (signal)
                for (int channel = 0; channel < 2; ++channel)
                    for (int sample = 0; sample < count; ++sample)
                        audio.setSample (channel, sample,
                            sourceSample (sourceOffset + position + sample, channel, rate));
            processor.processBlock (audio, midi);
        }
    }

    std::vector<float> renderPlayback (LooperProcessor& processor, int totalSamples,
                                       int blockSize, bool input = false,
                                       int sourceOffset = 0, double rate = sampleRate)
    {
        std::vector<float> result (static_cast<size_t> (totalSamples));
        juce::MidiBuffer midi;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count); audio.clear();
            if (input)
                for (int channel = 0; channel < 2; ++channel)
                    for (int sample = 0; sample < count; ++sample)
                        audio.setSample (channel, sample,
                            sourceSample (sourceOffset + position + sample, channel, rate));
            processor.processBlock (audio, midi);
            std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + count,
                       result.begin() + position);
        }
        return result;
    }

    std::vector<float> recordAndRender (int blockSize, bool reverse = false,
                                        bool halfSpeed = false, float mutation = 0)
    {
        LooperProcessor processor; configureClean (processor);
        setValue (processor, "reverse", reverse ? 1.0f : 0.0f);
        setValue (processor, "halfSpeed", halfSpeed ? 1.0f : 0.0f);
        setValue (processor, "mutation", mutation);
        processor.prepareToPlay (sampleRate, blockSize); processor.requestRecord();
        processSignal (processor, oneBarSamples, blockSize, true);
        return renderPlayback (processor, oneBarSamples, blockSize);
    }

    double difference (const std::vector<float>& a, const std::vector<float>& b,
                       size_t start = 0)
    {
        double result = 0;
        for (size_t sample = start; sample < std::min (a.size(), b.size()); ++sample)
        {
            const double delta = static_cast<double> (a[sample]) - b[sample];
            result += delta * delta;
        }
        return result;
    }

    double correlation (const std::vector<float>& a, const std::vector<float>& b,
                        size_t start)
    {
        double ab = 0, aa = 0, bb = 0;
        for (size_t sample = start; sample < std::min (a.size(), b.size()); ++sample)
        {
            ab += static_cast<double> (a[sample]) * b[sample];
            aa += static_cast<double> (a[sample]) * a[sample];
            bb += static_cast<double> (b[sample]) * b[sample];
        }
        return ab / std::sqrt (std::max (1.0e-24, aa * bb));
    }
}

TEST_CASE ("Looper accepts matching mono and stereo layouts")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; LooperProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo, mismatch;
    mono.inputBuses.add (juce::AudioChannelSet::mono());
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    mismatch.inputBuses.add (juce::AudioChannelSet::mono());
    mismatch.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
    CHECK_FALSE (processor.isBusesLayoutSupported (mismatch));
}

TEST_CASE ("An empty Looper and zero mix are exact zero-latency wires")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; LooperProcessor processor;
    setValue (processor, "output", 0); processor.prepareToPlay (sampleRate, 257);
    CHECK (processor.getLatencySamples() == 0);
    juce::AudioBuffer<float> audio (2, 997), original (2, 997);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            audio.setSample (channel, sample, sourceSample (sample, channel));
    original.makeCopyOf (audio); juce::MidiBuffer midi; processor.processBlock (audio, midi);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            CHECK (audio.getSample (channel, sample)
                   == Approx (original.getSample (channel, sample)).margin (0));

    configureClean (processor); setValue (processor, "mix", 0);
    processor.prepareToPlay (sampleRate, 257); processor.requestRecord();
    processSignal (processor, oneBarSamples, 257, true);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            audio.setSample (channel, sample, sourceSample (sample + 1200, channel));
    original.makeCopyOf (audio); processor.processBlock (audio, midi);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            CHECK (audio.getSample (channel, sample)
                   == Approx (original.getSample (channel, sample)).margin (0));
}

TEST_CASE ("Quantized one-bar recording is sample accurate at 120 BPM")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; LooperProcessor processor;
    configureClean (processor); processor.prepareToPlay (sampleRate, 511);
    processor.requestRecord(); processSignal (processor, oneBarSamples - 1, 511, true);
    CHECK (processor.uiState.load() == 2);
    processSignal (processor, 1, 1, true, oneBarSamples - 1);
    CHECK (processor.uiState.load() == 3);
    CHECK (processor.uiRecordedSeconds.load() == Approx (2.0f).margin (1.0e-6f));
}

TEST_CASE ("Every Looper program captures audible finite speaker-safe audio")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; LooperProcessor names;
    REQUIRE (names.getNumPrograms() == 24); CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (23) == "Loop Laboratory");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        LooperProcessor processor; processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 257); processor.requestRecord();
        processSignal (processor, oneBarSamples, 257, true);
        const auto output = renderPlayback (processor, oneBarSamples, 257);
        bool finite = true; float peak = 0; double energy = 0;
        for (float value : output)
        {
            finite = finite && std::isfinite (value);
            peak = std::max (peak, std::abs (value)); energy += static_cast<double> (value) * value;
        }
        INFO (program << ": " << names.getProgramName (program));
        CHECK (finite); CHECK (energy > .001); CHECK (peak <= 1.0001f);
    }
}

TEST_CASE ("Reverse half speed and mutation produce distinct loop motion")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const auto forward = recordAndRender (257);
    const auto reverse = recordAndRender (257, true);
    const auto half = recordAndRender (257, false, true);
    const auto mutated = recordAndRender (257, false, false, .82f);
    CHECK (difference (forward, reverse, 4096) > .1);
    CHECK (difference (forward, half, 4096) > .1);
    CHECK (difference (forward, mutated, 4096) > .01);
}

TEST_CASE ("Mutation is nondestructive and rerollable")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; LooperProcessor processor;
    configureClean (processor); processor.prepareToPlay (sampleRate, 128);
    processor.requestRecord(); processSignal (processor, oneBarSamples, 128, true);
    const auto reference = renderPlayback (processor, oneBarSamples, 128);
    setValue (processor, "mutation", .84f);
    const auto changed = renderPlayback (processor, oneBarSamples, 128);
    const int oldSeed = processor.uiMutationSeed.load(); processor.requestMutate();
    const auto rerolled = renderPlayback (processor, oneBarSamples, 128);
    CHECK (processor.uiMutationSeed.load() != oldSeed);
    CHECK (difference (changed, rerolled, 4096) > .01);
    setValue (processor, "mutation", 0);
    const auto restored = renderPlayback (processor, oneBarSamples, 128);
    CHECK (correlation (reference, restored, 8192) > .999);
}

TEST_CASE ("A complete overdub pass can be undone and redone")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; LooperProcessor processor;
    configureClean (processor); processor.prepareToPlay (sampleRate, 128);
    processor.requestRecord(); processSignal (processor, oneBarSamples, 128, true);
    const auto reference = renderPlayback (processor, oneBarSamples, 128);
    processor.requestOverdub();
    renderPlayback (processor, oneBarSamples, 128, true, oneBarSamples);
    CHECK (processor.uiUndoAvailable.load());
    processor.requestOverdub();
    const auto changed = renderPlayback (processor, oneBarSamples, 128);
    CHECK (difference (reference, changed, 8192) > .1);
    processor.requestUndo();
    const auto restored = renderPlayback (processor, oneBarSamples, 128);
    CHECK (correlation (reference, restored, 8192) > .999);
    processor.requestUndo();
    const auto redone = renderPlayback (processor, oneBarSamples, 128);
    CHECK (correlation (changed, redone, 8192) > .999);
}

TEST_CASE ("Looper capture and playback are callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const auto small = recordAndRender (64);
    const auto large = recordAndRender (511);
    float maximumDifference = 0;
    for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - large[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Looper recalls all twenty controls")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; LooperProcessor source;
    const std::array<std::pair<juce::String, float>, 20> values {{
        { "bars", 3 }, { "quantize", 0 }, { "followTempo", 0 }, { "reverse", 1 },
        { "halfSpeed", 1 }, { "input", -7.2f }, { "overdub", 1.23f }, { "decay", .731f },
        { "mutation", .643f }, { "wow", .819f }, { "tone", 4321 }, { "drive", .728f },
        { "mix", .619f }, { "output", -8.4f }, { "recordTrigger", 1 }, { "playTrigger", 1 },
        { "overdubTrigger", 1 }, { "clearTrigger", 1 }, { "undoTrigger", 1 }, { "mutateTrigger", 1 }
    }};
    for (const auto& value : values) setValue (source, value.first, value.second);
    juce::MemoryBlock state; source.getStateInformation (state); LooperProcessor restored;
    restored.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    for (const auto& expected : values)
        CHECK (restored.getState().getRawParameterValue (expected.first)->load()
               == Approx (expected.second).margin (.011f));
}

TEST_CASE ("Looper remains finite and bounded at production sample rates")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        LooperProcessor processor; processor.setCurrentProgram (23);
        processor.prepareToPlay (rate, 257); processor.requestRecord();
        const int captureSamples = static_cast<int> (std::round (rate * 2.0));
        processSignal (processor, captureSamples, 257, true, 0, rate);
        const auto output = renderPlayback (processor, captureSamples, 257, false, 0, rate);
        bool finite = true; float peak = 0;
        for (float value : output)
        {
            finite = finite && std::isfinite (value); peak = std::max (peak, std::abs (value));
        }
        INFO (rate); CHECK (finite); CHECK (peak <= 1.0001f);
    }
}
TEST_CASE ("Looper can snapshot while capture writes without suspending playback", "[looper-state][threading]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    LooperProcessor processor;
    processor.apvts.getParameter ("quantize")->setValueNotifyingHost (0);
    processor.prepareToPlay (48000, 128);
    processor.requestRecord();
    juce::MidiBuffer midi; juce::AudioBuffer<float> audio (2, 128);
    for (int block = 0; block < 10; ++block)
    {
        for (int ch = 0; ch < 2; ++ch) juce::FloatVectorOperations::fill (audio.getWritePointer (ch), .125f, 128);
        processor.processBlock (audio, midi);
    }
    std::atomic<bool> run { true };
    std::thread writer ([&]
    {
        juce::AudioBuffer<float> block (2, 128); juce::MidiBuffer events;
        while (run.load())
        {
            for (int ch = 0; ch < 2; ++ch) juce::FloatVectorOperations::fill (block.getWritePointer (ch), .125f, 128);
            processor.processBlock (block, events);
        }
    });
    juce::MemoryBlock state;
    for (int attempt = 0; attempt < 8; ++attempt) processor.getStateInformation (state);
    run.store (false); writer.join();
    LooperProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    restored.prepareToPlay (48000, 128);
    REQUIRE (restored.uiRecordedSeconds.load() > 0);
}

TEST_CASE ("Looper save and export editor snapshot", "[.looper-preview]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    LooperProcessor processor;
    setValue (processor, "quantize", 0);
    processor.prepareToPlay (48000, 128);
    processor.requestRecord();
    processSignal (processor, 96000, 128, true);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    const auto directory = juce::File::getCurrentWorkingDirectory().getChildFile ("build/plugin-fix-review");
    REQUIRE (directory.createDirectory().wasOk());
    auto stream = directory.getChildFile ("looper-save-export.png").createOutputStream();
    REQUIRE (stream != nullptr);
    stream->setPosition (0); stream->truncate();
    REQUIRE (juce::PNGImageFormat{}.writeImageToStream (
        editor->createComponentSnapshot (editor->getLocalBounds()), *stream));
}
