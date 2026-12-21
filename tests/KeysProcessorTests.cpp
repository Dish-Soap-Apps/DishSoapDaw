#include <catch2/catch_test_macros.hpp>

#include "instruments/keys/Keys.h"
#include "KeysAudition.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;

    struct Stats
    {
        bool finite = true;
        float peak = 0.0f;
        double energy = 0.0, sideEnergy = 0.0;
    };

    Stats renderProgram (int program, int samples = 12000)
    {
        KeysProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 128);
        Stats stats;
        for (int position = 0; position < samples; position += 128)
        {
            const int count = std::min (128, samples - position);
            juce::AudioBuffer<float> block (2, count);
            juce::MidiBuffer midi;
            if (position == 0)
                for (int note : { 48, 55, 60, 64 })
                    midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 105), 0);
            processor.processBlock (block, midi);
            for (int sample = 0; sample < count; ++sample)
            {
                const float left = block.getSample (0, sample), right = block.getSample (1, sample);
                stats.finite = stats.finite && std::isfinite (left) && std::isfinite (right);
                stats.peak = std::max ({ stats.peak, std::abs (left), std::abs (right) });
                stats.energy += (double) left * left + (double) right * right;
                const double side = (double) left - right;
                stats.sideEnergy += side * side;
            }
        }
        return stats;
    }

    std::vector<float> renderPitch (int wheel, bool mpeRange = false)
    {
        KeysProcessor processor;
        processor.setCurrentProgram (0);
        processor.prepareToPlay (sampleRate, 12000);
        juce::AudioBuffer<float> block (2, 12000);
        juce::MidiBuffer midi;
        if (mpeRange)
        {
            midi.addEvent (juce::MidiMessage::controllerEvent (2, 101, 0), 0);
            midi.addEvent (juce::MidiMessage::controllerEvent (2, 100, 0), 0);
            midi.addEvent (juce::MidiMessage::controllerEvent (2, 6, 12), 0);
        }
        midi.addEvent (juce::MidiMessage::pitchWheel (2, wheel), 0);
        midi.addEvent (juce::MidiMessage::noteOn (2, 57, (juce::uint8) 110), 1);
        processor.processBlock (block, midi);
        return { block.getReadPointer (0), block.getReadPointer (0) + block.getNumSamples() };
    }

    int crossings (const std::vector<float>& audio)
    {
        int result = 0;
        for (int i = 2001; i < 10000; ++i)
            if (audio[(size_t) i - 1] <= 0.0f && audio[(size_t) i] > 0.0f) ++result;
        return result;
    }
}

TEST_CASE ("Keys factory bank is complete finite and bounded")
{
    KeysProcessor processor;
    REQUIRE (processor.getNumPrograms() == 24);
    CHECK (processor.getProgramName (0) == "Init");
    CHECK (processor.getProgramName (1) == "EP: Classic Tines");
    CHECK (processor.getProgramName (12) == "Organ: Jazz 808");
    CHECK (processor.getProgramName (19) == "Organ: Fast Leslie Lead");
    CHECK (processor.getProgramName (20) == "EP: Lush Suitcase");
    CHECK (processor.getProgramName (23) == "Organ: Studio Room");
    for (int program = 0; program < processor.getNumPrograms(); ++program)
    {
        INFO (processor.getProgramName (program));
        const auto stats = renderProgram (program);
        CHECK (stats.finite);
        CHECK (stats.peak > 0.001f);
        CHECK (stats.peak <= 1.0f);
        CHECK (stats.energy > 0.01);
    }
}

TEST_CASE ("Keys factory programs play at the bank's calibrated level")
{
    // Like the other calibrated banks, every program plays its audition
    // phrase at Init's level, and Init sits on the shared instrument
    // reference. The programs used to play 4 to 15 dB above Init: in a song
    // test "EP: Soft Suitcase" soloed about 10 dB above any other instrument.
    juce::ScopedJuceInitialiser_GUI initialise;
    constexpr float targetDb = -22.9f;
    KeysProcessor names;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        const float level = keysaudition::rmsDb (keysaudition::renderProgram (program, sampleRate));
        INFO (names.getProgramName (program) << ": " << level << " dBFS RMS");
        CHECK (std::abs (level - targetDb) <= 1.0f);
    }
}

TEST_CASE ("Keys honors conventional and MPE pitch-bend ranges")
{
    const auto centre = renderPitch (8192);
    const auto conventional = renderPitch (16383);
    const auto mpe = renderPitch (12288, true);
    const float ordinaryRatio = (float) crossings (conventional) / (float) crossings (centre);
    const float mpeRatio = (float) crossings (mpe) / (float) crossings (centre);
    CHECK (ordinaryRatio > 1.08f);
    CHECK (ordinaryRatio < 1.16f);
    CHECK (mpeRatio > 1.36f);
    CHECK (mpeRatio < 1.47f);
}

TEST_CASE ("Keys sustain pedal holds and releases its envelope")
{
    KeysProcessor processor;
    processor.setCurrentProgram (0);
    processor.prepareToPlay (sampleRate, 24000);
    juce::AudioBuffer<float> block (2, 24000);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 112), 0);
    midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 100);
    midi.addEvent (juce::MidiMessage::noteOff (1, 60), 1800);
    midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), 7000);
    processor.processBlock (block, midi);
    auto energy = [&] (int begin, int end)
    {
        double result = 0.0;
        for (int sample = begin; sample < end; ++sample)
        {
            const double value = block.getSample (0, sample);
            result += value * value;
        }
        return result / (end - begin);
    };
    const double held = energy (3500, 6000), released = energy (20000, 23500);
    CHECK (held > 1.0e-5);
    CHECK (released < held * 0.3);
}

TEST_CASE ("Keys tonewheel rotary creates stereo motion and reaches fast speed")
{
    const auto slow = renderProgram (12, 96000);
    const auto fast = renderProgram (14, 96000);
    CHECK (slow.sideEnergy > slow.energy * 0.001);
    CHECK (fast.sideEnergy > fast.energy * 0.001);
    CHECK (std::abs (fast.sideEnergy - slow.sideEnergy) > 1.0e-6);

    KeysProcessor processor;
    processor.setCurrentProgram (14);
    processor.prepareToPlay (sampleRate, 128);
    for (int position = 0; position < 144000; position += 128)
    {
        juce::AudioBuffer<float> block (2, 128);
        juce::MidiBuffer midi;
        if (position == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
        processor.processBlock (block, midi);
    }
    CHECK (processor.uiHornHz.load() > 6.0f);
    CHECK (processor.uiDrumHz.load() > 4.8f);
}

#include "PluginPanicChecks.h"
TEST_CASE ("Keys hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    KeysProcessor processor;
    checkHardMidiPanic (processor);
}
