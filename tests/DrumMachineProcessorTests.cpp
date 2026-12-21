#include <catch2/catch_test_macros.hpp>

#include "instruments/drummachine/DrumMachine.h"
#include <cmath>

using namespace dishsoap;

namespace
{
    std::shared_ptr<const juce::AudioBuffer<float>> constantSample (float value)
    {
        auto sample = std::make_shared<juce::AudioBuffer<float>> (1, 4096);
        sample->clear();
        for (int i = 0; i < sample->getNumSamples(); ++i)
            sample->setSample (0, i, value);
        return sample;
    }

    float renderHit (DrumMachineProcessor& processor, float velocity)
    {
        juce::AudioBuffer<float> output (
            juce::jmax (2, processor.getTotalNumOutputChannels()), 256);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, processor.pad (0).note, velocity), 0);
        processor.processBlock (output, midi);
        float mean = 0.0f;
        for (int sample = 32; sample < output.getNumSamples(); ++sample)
            mean += output.getSample (0, sample);
        return mean / (float) (output.getNumSamples() - 32);
    }
}

TEST_CASE ("Drum Machine layer selection covers velocity and round robin modes")
{
    DrumPad pad;
    pad.layers = {
        { {}, 48000.0, "Soft A", 1, 63 },
        { {}, 48000.0, "Soft B", 1, 63 },
        { {}, 48000.0, "Hard", 64, 127 }
    };

    pad.layerMode = 1;
    CHECK (pad.pickLayer (0.2f) == 0);
    CHECK (pad.pickLayer (0.8f) == 2);

    pad.layerMode = 2;
    pad.rrIndex = 0;
    CHECK (pad.pickLayer (0.5f) == 0);
    CHECK (pad.pickLayer (0.5f) == 1);
    CHECK (pad.pickLayer (0.5f) == 2);
    CHECK (pad.pickLayer (0.5f) == 0);

    pad.layerMode = 3;
    pad.rrIndex = 0;
    CHECK (pad.pickLayer (0.2f) == 0);
    CHECK (pad.pickLayer (0.2f) == 1);
    CHECK (pad.pickLayer (0.2f) == 0);
    CHECK (pad.pickLayer (0.9f) == 2);

    // A gapped or hand-edited map still resolves to its nearest range.
    pad.layers[0].velocityHigh = 20;
    pad.layers[1].velocityLow = 40;
    pad.layers[1].velocityHigh = 60;
    pad.layers[2].velocityLow = 100;
    pad.layerMode = 1;
    CHECK (pad.pickLayer (30.0f / 127.0f) == 0);
    CHECK (pad.pickLayer (80.0f / 127.0f) == 1);
}

TEST_CASE ("Drum Machine renders velocity layers and round robins through the real processor")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    DrumMachineProcessor processor;
    auto& pad = processor.pad (0);
    pad.layers = {
        { constantSample (0.10f), 48000.0, "Soft", 1, 63 },
        { constantSample (0.80f), 48000.0, "Hard", 64, 127 }
    };
    pad.layerMode = 1;
    pad.velSens = 0.0f;
    pad.attack = 0.0f;
    pad.decay = 4.0f;
    processor.prepareToPlay (48000.0, 256);

    const float soft = renderHit (processor, 0.25f);
    processor.prepareToPlay (48000.0, 256);
    const float hard = renderHit (processor, 0.90f);
    CHECK (soft > 0.04f);
    CHECK (hard > soft * 5.0f);

    pad.layers[0].sample = constantSample (0.35f);
    pad.layers[1].sample = constantSample (-0.35f);
    pad.layerMode = 2;
    pad.rrIndex = 0;
    processor.prepareToPlay (48000.0, 256);
    const float first = renderHit (processor, 0.8f);
    processor.prepareToPlay (48000.0, 256);
    const float second = renderHit (processor, 0.8f);
    CHECK (first > 0.1f);
    CHECK (second < -0.1f);
}

TEST_CASE ("Drum Machine per-pad drive changes the real rendered signal")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    DrumMachineProcessor processor;
    auto& pad = processor.pad (0);
    pad.layers = { { constantSample (0.1f), 48000.0, "Drive source", 1, 127 } };
    pad.velSens = 0.0f;
    pad.attack = 0.0f;
    pad.decay = 4.0f;
    processor.prepareToPlay (48000.0, 256);
    const float dry = renderHit (processor, 0.8f);

    pad.drive = 1.0f;
    processor.prepareToPlay (48000.0, 256);
    const float driven = renderHit (processor, 0.8f);
    CHECK (dry > 0.04f);
    CHECK (driven > dry * 2.0f);
    CHECK (std::isfinite (driven));
    CHECK (driven < 1.05f);
}

TEST_CASE ("Drum Machine v2 state preserves layer maps effects and factory audio")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    DrumMachineProcessor original;
    auto& pad = original.pad (0);
    pad.layers = {
        { constantSample (0.2f), 44100.0, "Ghost", 1, 48 },
        { constantSample (0.7f), 48000.0, "Accent", 49, 127 }
    };
    pad.name = "Layered Kick";
    pad.layerMode = 3;
    pad.drive = 0.42f;
    pad.revSend = 0.23f;
    pad.delSend = 0.31f;
    if (auto* parameter = original.apvts.getParameter ("delaytime"))
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (420.0f));

    juce::MemoryBlock state;
    original.getStateInformation (state);
    REQUIRE (state.getSize() > 0);

    DrumMachineProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    const auto& restoredPad = restored.pad (0);
    REQUIRE (restoredPad.layers.size() == 2);
    CHECK (restoredPad.name == "Layered Kick");
    CHECK (restoredPad.layerMode == 3);
    CHECK (restoredPad.layers[0].name == "Ghost");
    CHECK (restoredPad.layers[0].velocityLow == 1);
    CHECK (restoredPad.layers[0].velocityHigh == 48);
    CHECK (restoredPad.layers[1].name == "Accent");
    CHECK (restoredPad.layers[1].velocityLow == 49);
    CHECK (restoredPad.layers[1].velocityHigh == 127);
    CHECK (std::abs (restoredPad.drive - 0.42f) < 1.0e-6f);
    CHECK (std::abs (restoredPad.revSend - 0.23f) < 1.0e-6f);
    CHECK (std::abs (restoredPad.delSend - 0.31f) < 1.0e-6f);
    CHECK (std::abs (restored.apvts.getRawParameterValue ("delaytime")->load() - 420.0f) < 1.0e-3f);
    REQUIRE (restoredPad.layers[0].sample != nullptr);
    CHECK (std::abs (restoredPad.layers[0].sample->getSample (0, 100) - 0.2f) < 1.0e-4f);

    // Sample-independent voicing programs may reshape effects, but never replace
    // a user's loaded layer stack or reorder the stable four-program bank.
    CHECK (restored.getNumPrograms() == 4);
    restored.setCurrentProgram (1);
    CHECK (restored.getProgramName (1) == "Tight & Punchy");
    REQUIRE (restored.pad (0).layers.size() == 2);
    CHECK (restored.pad (0).layers[0].name == "Ghost");
    CHECK (restored.pad (0).layers[1].name == "Accent");

    // Original states stored one base64 sample directly under each Pad. They
    // migrate to layer one with a full velocity range.
    juce::XmlElement legacy ("DishSoapDrumMachine");
    auto* legacyPad = legacy.createNewChildElement ("Pad");
    legacyPad->setAttribute ("name", "Legacy Snare");
    legacyPad->setAttribute ("rate", 32000.0);
    const auto legacySample = constantSample (-0.15f);
    legacyPad->addTextElement (encodeAudioBase64 (*legacySample, 32000.0));
    juce::MemoryBlock legacyState;
    juce::AudioProcessor::copyXmlToBinary (legacy, legacyState);
    DrumMachineProcessor migrated;
    migrated.setStateInformation (legacyState.getData(), (int) legacyState.getSize());
    REQUIRE (migrated.pad (0).layers.size() == 1);
    CHECK (migrated.pad (0).layers[0].name == "Legacy Snare");
    CHECK (migrated.pad (0).layers[0].velocityLow == 1);
    CHECK (migrated.pad (0).layers[0].velocityHigh == 127);
    CHECK (std::abs (migrated.pad (0).layers[0].sampleRate - 32000.0) < 0.1);
}
#include "PluginPanicChecks.h"
TEST_CASE ("DrumMachine starter pads and sends respond to hard panic", "[starter][panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DrumMachineProcessor processor;
    for (int pad = 0; pad < 16; ++pad) REQUIRE (processor.pad (pad).hasSample());
    processor.pad (0).drive = .4f;
    processor.pad (0).revSend = .4f;
    processor.pad (0).delSend = .4f;
    checkHardMidiPanic (processor, 36);
}

namespace
{
    // Mean output level in the 256-sample window starting `seconds` after one
    // hit on pad 0 (constant-level sample, so any fall is the envelope's).
    float levelAfterHit (DrumMachineProcessor& processor, double seconds)
    {
        constexpr int block = 256;
        const int target = (int) (seconds * 48000.0);
        juce::AudioBuffer<float> output (juce::jmax (2, processor.getTotalNumOutputChannels()), block);
        for (int done = 0; done <= target; done += block)
        {
            juce::MidiBuffer midi;
            if (done == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, processor.pad (0).note, 1.0f), 0);
            output.clear();
            processor.processBlock (output, midi);
        }
        float mean = 0.0f;
        for (int sample = 0; sample < block; ++sample)
            mean += std::abs (output.getSample (0, sample));
        return mean / (float) block;
    }

    std::shared_ptr<const juce::AudioBuffer<float>> constantSeconds (float value, double seconds)
    {
        auto sample = std::make_shared<juce::AudioBuffer<float>> (1, (int) (seconds * 48000.0));
        for (int i = 0; i < sample->getNumSamples(); ++i)
            sample->setSample (0, i, value);
        return sample;
    }
}

TEST_CASE ("Drum Machine Hold plays a long slice at full level to its end", "[hold]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    DrumMachineProcessor processor;
    processor.setPlayConfigDetails (0, 2, 48000.0, 256);
    for (int i = 1; i < kNumPads; ++i)
        processor.pad (i).layers.clear();
    auto& pad = processor.pad (0);
    pad.layers = { { constantSeconds (0.3f, 3.0), 48000.0, "Slice", 1, 127 } };
    pad.velSens = 0.0f;
    pad.attack = 0.0f;
    pad.decay = 4.0f;

    // Without Hold the pad fades linearly over Decay: half way down at 2 s.
    processor.prepareToPlay (48000.0, 256);
    const float early = levelAfterHit (processor, 0.1);
    processor.prepareToPlay (48000.0, 256);
    const float fading = levelAfterHit (processor, 2.0);
    CHECK (early > 0.05f);
    CHECK (fading < early * 0.6f);

    pad.hold = true;
    processor.prepareToPlay (48000.0, 256);
    const float held = levelAfterHit (processor, 2.8);
    CHECK (held > early * 0.97f);
    processor.prepareToPlay (48000.0, 256);
    CHECK (levelAfterHit (processor, 3.1) < 1.0e-4f);   // still ends with the sample

    // Hold also holds past the 4 s Decay limit.
    pad.layers = { { constantSeconds (0.3f, 5.0), 48000.0, "Long", 1, 127 } };
    processor.prepareToPlay (48000.0, 256);
    CHECK (levelAfterHit (processor, 4.6) > early * 0.97f);
}

TEST_CASE ("Drum Machine Hold is saved per pad and older state loads without it", "[hold]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    DrumMachineProcessor original;
    original.pad (3).hold = true;
    juce::MemoryBlock state;
    original.getStateInformation (state);

    DrumMachineProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    CHECK (restored.pad (3).hold);
    CHECK_FALSE (restored.pad (2).hold);

    // A project saved before Hold existed: no attribute, no Hold.
    auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    REQUIRE (xml != nullptr);
    for (auto* pad : xml->getChildWithTagNameIterator ("Pad"))
        pad->removeAttribute ("hold");
    juce::MemoryBlock legacy;
    juce::AudioProcessor::copyXmlToBinary (*xml, legacy);
    restored.setStateInformation (legacy.getData(), (int) legacy.getSize());
    CHECK_FALSE (restored.pad (3).hold);

    // Sample-preserving voicings (the factory programs) leave Hold alone.
    restored.pad (5).hold = true;
    restored.setCurrentProgram (1);
    CHECK (restored.pad (5).hold);
}

TEST_CASE ("Drum Machine handles blocks larger than maxBlock and queued UI pad triggers safely",
           "[safety][regression]")
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    DrumMachineProcessor processor;
    processor.pad (0).layers = { { constantSample (0.5f), 48000.0, "Pulse", 1, 127 } };
    processor.pad (0).note = 36;
    processor.pad (0).drive = 0.25f;
    processor.pad (0).revSend = 0.2f;
    processor.pad (0).delSend = 0.2f;

    // Prepare for small 64-sample blocks, then process a 512-sample block with
    // a MIDI trigger past the prepared block size.
    processor.prepareToPlay (48000.0, 64);
    juce::AudioBuffer<float> bigBlock (2, 512);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 36, 0.9f), 300);
    processor.processBlock (bigBlock, midi);

    CHECK (bigBlock.getMagnitude (0, 0, 299) == 0.0f);
    CHECK (bigBlock.getMagnitude (0, 300, 212) > 0.05f);

    // Editor audition triggers queue safely for the audio thread without touching
    // voice state from the message thread.
    processor.prepareToPlay (48000.0, 128);
    processor.triggerPad (0, 0.85f);
    juce::AudioBuffer<float> auditionBlock (2, 128);
    juce::MidiBuffer emptyMidi;
    processor.processBlock (auditionBlock, emptyMidi);
    CHECK (auditionBlock.getMagnitude (0, 0, 128) > 0.05f);
}
