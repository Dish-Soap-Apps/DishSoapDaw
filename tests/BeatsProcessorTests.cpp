#include <catch2/catch_test_macros.hpp>

#include "instruments/beats/Beats.h"

using namespace dishsoap;

namespace
{
    void setParameter (BeatsProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }
}

TEST_CASE ("Beats pattern lengths and pad polymeters round trip independently")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    BeatsProcessor original;
    original.setPatternLength (0, 16);
    original.setPadCycleLength (0, 4, 15);
    original.selectPattern (1);
    original.setPatternLength (1, 12);
    original.setPadCycleLength (1, 3, 5);
    auto& authored = original.step (3, 4);
    authored.on = true;
    authored.vel = 87;
    authored.nudge = -13;

    CHECK (original.patternLength (0) == 16);
    CHECK (original.padCycleLength (0, 4) == 15);
    CHECK (original.patternLength (1) == 12);
    CHECK (original.padCycleLength (1, 3) == 5);
    CHECK ((int) original.apvts.getRawParameterValue ("length")->load() == 12);

    juce::MemoryBlock state;
    original.getStateInformation (state);
    REQUIRE (state.getSize() > 0);
    BeatsProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());

    CHECK (restored.editPattern() == 1);
    CHECK (restored.patternLength (0) == 16);
    CHECK (restored.storedPadCycleLength (0, 4) == 15);
    CHECK (restored.patternLength (1) == 12);
    CHECK (restored.storedPadCycleLength (1, 3) == 5);
    CHECK (restored.padCycleLength (1, 3) == 5);
    CHECK (restored.step (3, 4).on);
    CHECK ((int) restored.step (3, 4).vel == 87);
    CHECK ((int) restored.step (3, 4).nudge == -13);
    CHECK ((int) restored.apvts.getRawParameterValue ("length")->load() == 12);

    restored.selectPattern (0);
    CHECK ((int) restored.apvts.getRawParameterValue ("length")->load() == 16);

    // V3 projects had one APVTS length and no Pattern length/cycle attributes.
    auto legacyXml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    REQUIRE (legacyXml != nullptr);
    legacyXml->setAttribute ("patternVersion", 3);
    for (auto* pattern : legacyXml->getChildWithTagNameIterator ("Pattern"))
    {
        pattern->removeAttribute ("length");
        for (int pad = 0; pad < kBeatsPads; ++pad)
            pattern->removeAttribute ("cycle" + juce::String (pad));
    }
    juce::MemoryBlock legacyState;
    juce::AudioProcessor::copyXmlToBinary (*legacyXml, legacyState);
    BeatsProcessor migrated;
    migrated.setStateInformation (legacyState.getData(), (int) legacyState.getSize());
    for (int pattern = 0; pattern < kBeatsPatterns; ++pattern)
    {
        CHECK (migrated.patternLength (pattern) == 12);
        CHECK (migrated.storedPadCycleLength (pattern, 3) == 0);
    }
}

TEST_CASE ("Beats live pad recording writes velocity and record quantize")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    BeatsProcessor processor;
    processor.prepareToPlay (1000.0, 125);
    processor.setPadCycleLength (0, 0, 5);
    setParameter (processor, "record", 1.0f);
    setParameter (processor, "recquant", 2.0f);
    setParameter (processor, "play", 1.0f);

    juce::AudioBuffer<float> output (
        juce::jmax (2, processor.getTotalNumOutputChannels()), 125);
    juce::MidiBuffer noMidi;
    processor.processBlock (output, noMidi); // publishes PPQ 0.25: grid step 1
    processor.triggerPad (0, 0.73f);

    CHECK (processor.step (0, 1).on);
    CHECK ((int) processor.step (0, 1).vel == 93);
    CHECK ((int) processor.step (0, 1).nudge == 0);
    CHECK (processor.consumeRecordedHits() == 1);

    // MIDI-controller pad hits use the audio-thread queue, then land in the
    // same pattern without allocating or messaging from processBlock.
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, processor.pad (1).note, 0.61f), 63);
    processor.processBlock (output, midi);
    processor.flushRecordedHits();
    CHECK (processor.step (1, 2).on);
    CHECK ((int) processor.step (1, 2).vel == 77);
    CHECK ((int) processor.step (1, 2).nudge == 0);
}

TEST_CASE ("Beats pad playheads phase against the pattern master")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    BeatsProcessor processor;
    processor.setPatternLength (0, 16);
    processor.setPadCycleLength (0, 0, 5);
    processor.prepareToPlay (1000.0, 125);
    setParameter (processor, "play", 1.0f);
    juce::AudioBuffer<float> output (
        juce::jmax (2, processor.getTotalNumOutputChannels()), 125);

    for (int expected : { 1, 2, 3, 4, 0, 1 })
    {
        juce::MidiBuffer midi;
        processor.processBlock (output, midi);
        CHECK (processor.uiPadStepNow (0) == expected);
    }
}

TEST_CASE ("Beats factory grooves set only the selected pattern length")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    BeatsProcessor processor;
    processor.setPatternLength (0, 7);
    processor.selectPattern (2);
    processor.setPatternLength (2, 11);
    processor.setCurrentProgram (13); // Trap Hats: 32 steps at 1/32
    CHECK (processor.getProgramName (13) == "Trap Hats");
    CHECK (processor.patternLength (2) == 32);
    CHECK (processor.patternLength (0) == 7);
    CHECK (processor.storedPadCycleLength (2, 0) == 0);
}
#include "PluginPanicChecks.h"
TEST_CASE ("Beats starter pads and sends respond to hard panic", "[starter][panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::BeatsProcessor processor;
    for (int pad = 0; pad < 16; ++pad) REQUIRE (! processor.pad (pad).layers.empty());
    processor.pad (0).drive = .4f;
    processor.pad (0).revSend = .4f;
    processor.pad (0).delSend = .4f;
    checkHardMidiPanic (processor, 36);
}

namespace
{
    juce::File writeTestSample (const juce::File& folder, const juce::String& name, float frequency)
    {
        auto file = folder.getChildFile (name + ".wav");
        juce::AudioBuffer<float> audio (1, 4800);
        for (int i = 0; i < audio.getNumSamples(); ++i)
            audio.setSample (0, i, 0.5f * std::sin (juce::MathConstants<float>::twoPi * frequency * (float) i / 48000.0f));
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        REQUIRE (stream != nullptr);
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.release(), 48000.0, 1, 16, {}, 0));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        return file;
    }
}

TEST_CASE ("Loading a sample onto a starter pad replaces the starter sound", "[starter][samples]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::TemporaryFile folderName;
    const auto folder = folderName.getFile();
    REQUIRE (folder.createDirectory());
    const auto first = writeTestSample (folder, "My Kick", 60.0f);
    const auto second = writeTestSample (folder, "My Kick Soft", 55.0f);

    BeatsProcessor processor;
    REQUIRE (processor.pad (0).layers.size() == 1);
    processor.loadPadSample (0, first);
    REQUIRE (processor.pad (0).layers.size() == 1);
    CHECK (processor.pad (0).layers[0].name == "My Kick");
    CHECK (processor.pad (0).name == "My Kick");

    // Further samples on a pad that holds the user's own are layers.
    processor.loadPadSample (0, second);
    CHECK (processor.pad (0).layers.size() == 2);

    SECTION ("a saved project still knows which pads hold the starter")
    {
        juce::MemoryBlock state;
        BeatsProcessor fresh;
        fresh.getStateInformation (state);
        BeatsProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());
        REQUIRE (restored.pad (3).layers.size() == 1);
        restored.loadPadSample (3, first);
        REQUIRE (restored.pad (3).layers.size() == 1);
        CHECK (restored.pad (3).layers[0].name == "My Kick");
    }
    folder.deleteRecursively();
}

TEST_CASE ("Beats handles blocks larger than maxBlock and queued UI pad triggers safely",
           "[safety][regression]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    BeatsProcessor processor;
    processor.pad (0).note = 36;
    processor.pad (0).drive = 0.2f;
    processor.pad (0).revSend = 0.2f;
    processor.pad (0).delSend = 0.2f;

    // Prepare for 64-sample blocks, then process a 512-sample block with a MIDI
    // hit past the prepared maxBlock.
    processor.prepareToPlay (48000.0, 64);
    juce::AudioBuffer<float> bigBlock (
        juce::jmax (2, processor.getTotalNumOutputChannels()), 512);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 36, 0.9f), 300);
    processor.processBlock (bigBlock, midi);

    CHECK (bigBlock.getMagnitude (0, 0, 299) == 0.0f);
    CHECK (bigBlock.getMagnitude (0, 300, 212) > 0.01f);

    // Editor pad audition queues safely for the audio thread.
    processor.prepareToPlay (48000.0, 128);
    processor.triggerPad (0, 0.85f);
    juce::AudioBuffer<float> auditionBlock (
        juce::jmax (2, processor.getTotalNumOutputChannels()), 128);
    juce::MidiBuffer emptyMidi;
    processor.processBlock (auditionBlock, emptyMidi);
    CHECK (auditionBlock.getMagnitude (0, 0, 128) > 0.01f);
}
