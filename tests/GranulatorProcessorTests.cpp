#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "effects/granulator/Granulator.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    constexpr double sampleRate = 48000.0;

    void setRealValue (GranulatorProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct Stats
    {
        bool finite = true;
        float peak = 0.0f;
        double energy = 0.0;
    };

    Stats renderBlocks (GranulatorProcessor& processor, int totalSamples, int blockSize,
                        bool feedSignal, int sampleOffset = 0)
    {
        Stats stats;
        juce::MidiBuffer midi;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count);
            audio.clear();
            if (feedSignal)
                for (int sample = 0; sample < count; ++sample)
                {
                    const double time = (double) (sampleOffset + position + sample) / sampleRate;
                    const float value = 0.14f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * 223.0 * time)
                        + 0.06f * (float) std::sin (
                            juce::MathConstants<double>::twoPi * 337.0 * time);
                    audio.setSample (0, sample, value);
                    audio.setSample (1, sample, value * 0.87f);
                }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < 2; ++channel)
                for (int sample = 0; sample < count; ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    stats.finite = stats.finite && std::isfinite (value);
                    stats.peak = std::max (stats.peak, std::abs (value));
                    stats.energy += (double) value * value;
                }
        }
        return stats;
    }

    std::vector<float> renderDeterministic (int blockSize)
    {
        GranulatorProcessor processor;
        processor.setCurrentProgram (11); // Memory Swarm
        processor.prepareToPlay (sampleRate, blockSize);
        std::vector<float> output (24000);
        juce::MidiBuffer midi;
        for (int position = 0; position < (int) output.size(); position += blockSize)
        {
            const int count = std::min (blockSize, (int) output.size() - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                const int absolute = position + sample;
                const float impulse = absolute % 1800 == 0 ? 0.5f : 0.0f;
                const float tone = 0.08f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 173.0 * absolute / sampleRate);
                audio.setSample (0, sample, tone + impulse);
                audio.setSample (1, sample, tone - impulse * 0.4f);
            }
            processor.processBlock (audio, midi);
            std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + count,
                       output.begin() + position);
        }
        return output;
    }
}

TEST_CASE ("Granulator accepts matching mono and stereo layouts")
{
    GranulatorProcessor processor;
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

TEST_CASE ("Granulator dry path is exact at unity output")
{
    GranulatorProcessor processor;
    setRealValue (processor, "mix", 0.0f);
    setRealValue (processor, "output", 0.0f);
    processor.prepareToPlay (sampleRate, 256);
    juce::AudioBuffer<float> audio (2, 256);
    std::vector<float> expected (512);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < 256; ++sample)
        {
            const float value = 0.25f * (float) std::sin ((sample + channel * 19) * 0.071);
            audio.setSample (channel, sample, value);
            expected[(size_t) channel * 256 + (size_t) sample] = value;
        }
    juce::MidiBuffer midi;
    processor.processBlock (audio, midi);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < 256; ++sample)
            CHECK (audio.getSample (channel, sample)
                   == Approx (expected[(size_t) channel * 256 + (size_t) sample]).margin (1.0e-7));
}

TEST_CASE ("Every Granulator factory program is finite audible and speaker safe")
{
    GranulatorProcessor names;
    REQUIRE (names.getNumPrograms() == 24);
    CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (4) == "Frozen Choir");
    CHECK (names.getProgramName (23) == "Disintegrate");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        GranulatorProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 128);
        const auto stats = renderBlocks (processor, 36000, 128, true);
        INFO (program << ": " << names.getProgramName (program));
        CHECK (stats.finite);
        CHECK (stats.energy > 0.01);
        CHECK (stats.peak <= 1.0001f);
    }
}

TEST_CASE ("Granulator freeze sustains captured memory after input stops")
{
    GranulatorProcessor processor;
    setRealValue (processor, "grainSize", 180.0f);
    setRealValue (processor, "density", 36.0f);
    setRealValue (processor, "position", 0.04f);
    setRealValue (processor, "spray", 0.18f);
    setRealValue (processor, "feedback", 0.25f);
    setRealValue (processor, "mix", 1.0f);
    setRealValue (processor, "output", -3.0f);
    processor.prepareToPlay (sampleRate, 128);
    const auto capture = renderBlocks (processor, 48000, 128, true);
    setRealValue (processor, "freeze", 1.0f);
    const auto frozen = renderBlocks (processor, 24000, 128, false, 48000);
    CHECK (capture.finite);
    CHECK (frozen.finite);
    CHECK (frozen.energy > 0.05);
    CHECK (processor.uiFrozen.load());
    CHECK (processor.uiMemoryFill.load() > 0.10f);
}

TEST_CASE ("Granulator render is callback-size invariant")
{
    const auto small = renderDeterministic (64);
    const auto large = renderDeterministic (511);
    REQUIRE (small.size() == large.size());
    float maximumDifference = 0.0f;
    for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - large[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Granulator stores its complete creative state")
{
    GranulatorProcessor source;
    const std::array<std::pair<const char*, float>, 14> values {{
        { "freeze", 1.0f }, { "grainSize", 287.4f }, { "density", 41.2f },
        { "position", 0.72f }, { "spray", 0.63f }, { "pitch", -7.25f },
        { "pitchJitter", 0.38f }, { "reverse", 0.77f }, { "spread", 0.91f },
        { "feedback", 0.54f }, { "smooth", 0.68f }, { "window", 2.0f },
        { "mix", 0.84f }, { "output", -4.2f }
    }};
    for (const auto& value : values) setRealValue (source, value.first, value.second);
    juce::MemoryBlock state;
    source.getStateInformation (state);
    REQUIRE (state.getSize() > 0);

    GranulatorProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& expected : values)
    {
        const auto* value = restored.getState().getRawParameterValue (expected.first);
        REQUIRE (value != nullptr);
        CHECK (value->load() == Approx (expected.second).margin (0.0011f));
    }
}

TEST_CASE ("Granulator extreme feedback remains finite at production sample rates")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        GranulatorProcessor processor;
        setRealValue (processor, "grainSize", 500.0f);
        setRealValue (processor, "density", 80.0f);
        setRealValue (processor, "position", 0.95f);
        setRealValue (processor, "spray", 1.0f);
        setRealValue (processor, "pitch", 24.0f);
        setRealValue (processor, "pitchJitter", 1.0f);
        setRealValue (processor, "reverse", 0.85f);
        setRealValue (processor, "spread", 1.0f);
        setRealValue (processor, "feedback", 0.92f);
        setRealValue (processor, "mix", 1.0f);
        setRealValue (processor, "output", 6.0f);
        processor.prepareToPlay (rate, 257);

        juce::MidiBuffer midi;
        float peak = 0.0f;
        double energy = 0.0;
        const int total = (int) rate;
        for (int position = 0; position < total; position += 257)
        {
            const int count = std::min (257, total - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                const int absolute = position + sample;
                const float excitation = absolute < (int) (rate * 0.2)
                    ? 0.20f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * 181.0 * absolute / rate)
                    : 0.0f;
                audio.setSample (0, sample, excitation);
                audio.setSample (1, sample, -excitation);
            }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < 2; ++channel)
                for (int sample = 0; sample < count; ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    REQUIRE (std::isfinite (value));
                    peak = std::max (peak, std::abs (value));
                    energy += (double) value * value;
                }
        }
        INFO ("sample rate " << rate);
        CHECK (peak <= 1.0001f);
        CHECK (energy > 0.001);
        CHECK (processor.getTailLengthSeconds() >= 8.0);
    }
}
