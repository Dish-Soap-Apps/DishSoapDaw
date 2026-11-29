#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/tapemachine/TapeMachine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;

    void setRealValue (TapeMachineProcessor& processor, const char* id, float value)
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
        double dc = 0.0;
    };

    Stats renderSignal (TapeMachineProcessor& processor, int totalSamples, int blockSize,
                        double frequency = 233.0)
    {
        Stats result;
        juce::MidiBuffer midi;
        std::uint32_t random = 0x5349474eu;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                const float noise = (float) (random & 0x00ffffffu) / 8388608.0f - 1.0f;
                const int absolute = position + sample;
                const double time = (double) absolute / sampleRate;
                const float transient = absolute % 4093 < 18
                    ? 0.11f * (1.0f - (float) (absolute % 4093) / 18.0f) : 0.0f;
                const float value = 0.16f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * frequency * time)
                    + 0.055f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * frequency * 2.713 * time)
                    + noise * 0.018f + transient;
                audio.setSample (0, sample, value);
                audio.setSample (1, sample, value * 0.83f);
            }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                for (int sample = 0; sample < count; ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    result.finite = result.finite && std::isfinite (value);
                    result.peak = std::max (result.peak, std::abs (value));
                    result.energy += (double) value * value;
                    result.dc += value;
                }
        }
        result.dc /= (double) totalSamples * 2.0;
        return result;
    }

    std::vector<float> renderDeterministic (int blockSize)
    {
        TapeMachineProcessor processor;
        processor.setCurrentProgram (21); // Broken Walkman exercises all stochastic paths.
        processor.prepareToPlay (sampleRate, blockSize);
        juce::MidiBuffer midi;
        std::vector<float> output (36000);
        for (int position = 0; position < (int) output.size(); position += blockSize)
        {
            const int count = std::min (blockSize, (int) output.size() - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                const int absolute = position + sample;
                const float value = 0.17f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 317.0 * absolute / sampleRate);
                audio.setSample (0, sample, value);
                audio.setSample (1, sample, value * 0.74f);
            }
            processor.processBlock (audio, midi);
            for (int sample = 0; sample < count; ++sample)
                output[(size_t) position + (size_t) sample] = audio.getSample (0, sample);
        }
        return output;
    }

    double renderSineEnergy (int speed, float wear, double frequency)
    {
        TapeMachineProcessor processor;
        setRealValue (processor, "speed", (float) speed);
        setRealValue (processor, "tapeType", 0.0f);
        setRealValue (processor, "input", 0.0f);
        setRealValue (processor, "drive", 0.0f);
        setRealValue (processor, "compression", 0.0f);
        setRealValue (processor, "headBump", 0.0f);
        setRealValue (processor, "wear", wear);
        setRealValue (processor, "wow", 0.0f);
        setRealValue (processor, "flutter", 0.0f);
        setRealValue (processor, "hiss", 0.0f);
        setRealValue (processor, "dropout", 0.0f);
        setRealValue (processor, "splice", 0.0f);
        setRealValue (processor, "mix", 1.0f);
        setRealValue (processor, "output", 0.0f);
        processor.prepareToPlay (sampleRate, 128);
        return renderSignal (processor, 48000, 128, frequency).energy;
    }
}

TEST_CASE ("Tape Machine accepts matching mono and stereo layouts")
{
    TapeMachineProcessor processor;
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

TEST_CASE ("Tape Machine reports its stable six millisecond transport latency")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        TapeMachineProcessor processor;
        processor.prepareToPlay (rate, 257);
        INFO (rate);
        CHECK (processor.getLatencySamples() == (int) std::round (rate * 0.006));
    }
}

TEST_CASE ("Tape Machine dry path is sample-exact after reported transport latency")
{
    TapeMachineProcessor processor;
    setRealValue (processor, "mix", 0.0f);
    setRealValue (processor, "output", 0.0f);
    processor.prepareToPlay (sampleRate, 128);
    const int latency = processor.getLatencySamples();
    REQUIRE (latency > 0);

    juce::AudioBuffer<float> audio (2, latency + 64);
    audio.clear();
    audio.setSample (0, 0, 0.25f);
    audio.setSample (1, 0, -0.125f);
    juce::MidiBuffer midi;
    processor.processBlock (audio, midi);

    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
    {
        const float expectedLeft = sample == latency ? 0.25f : 0.0f;
        const float expectedRight = sample == latency ? -0.125f : 0.0f;
        CHECK (audio.getSample (0, sample) == Approx (expectedLeft).margin (1.0e-7f));
        CHECK (audio.getSample (1, sample) == Approx (expectedRight).margin (1.0e-7f));
    }
}

TEST_CASE ("Every Tape Machine factory program is finite audible and bounded")
{
    TapeMachineProcessor names;
    REQUIRE (names.getNumPrograms() == 24);
    CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (12) == "Hot Print");
    CHECK (names.getProgramName (23) == "Museum Emergency");

    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        TapeMachineProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 257);
        const auto stats = renderSignal (processor, 72000, 257);
        INFO (program << ": " << names.getProgramName (program));
        CHECK (stats.finite);
        CHECK (stats.energy > 0.01);
        CHECK (stats.peak <= 1.0001f);
        CHECK (std::abs (stats.dc) < 0.02);
    }
}

TEST_CASE ("Tape Machine speed and wear produce meaningful bandwidth differences")
{
    const double slowWorn = renderSineEnergy (0, 0.70f, 12000.0);
    const double fastFresh = renderSineEnergy (2, 0.0f, 12000.0);
    CHECK (fastFresh > slowWorn * 8.0);
}

TEST_CASE ("Tape Machine magnetic drive creates nonlinear colour")
{
    auto render = [] (float drive)
    {
        TapeMachineProcessor processor;
        setRealValue (processor, "drive", drive);
        setRealValue (processor, "compression", 0.0f);
        setRealValue (processor, "headBump", 0.0f);
        setRealValue (processor, "wear", 0.0f);
        setRealValue (processor, "wow", 0.0f);
        setRealValue (processor, "flutter", 0.0f);
        setRealValue (processor, "hiss", 0.0f);
        setRealValue (processor, "mix", 1.0f);
        processor.prepareToPlay (sampleRate, 128);
        juce::AudioBuffer<float> audio (2, 24000);
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        {
            const float value = 0.42f * (float) std::sin (
                juce::MathConstants<double>::twoPi * 997.0 * sample / sampleRate);
            audio.setSample (0, sample, value);
            audio.setSample (1, sample, value);
        }
        juce::MidiBuffer midi;
        processor.processBlock (audio, midi);
        std::vector<float> result ((size_t) audio.getNumSamples());
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            result[(size_t) sample] = audio.getSample (0, sample);
        return result;
    };

    const auto clean = render (0.0f);
    const auto hot = render (1.0f);
    double difference = 0.0;
    for (size_t sample = 1000; sample < clean.size(); ++sample)
    {
        const double delta = (double) clean[sample] - hot[sample];
        difference += delta * delta;
    }
    CHECK (difference > 1.0);
}

TEST_CASE ("Tape Machine stochastic transport is callback-size invariant")
{
    const auto small = renderDeterministic (64);
    const auto large = renderDeterministic (511);
    REQUIRE (small.size() == large.size());
    float maximumDifference = 0.0f;
    for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - large[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Tape Machine stores its complete medium and transport state")
{
    TapeMachineProcessor source;
    const std::array<std::pair<const char*, float>, 16> values {{
        { "tapeType", 3.0f }, { "speed", 0.0f }, { "input", 4.2f },
        { "drive", 0.82f }, { "bias", -0.31f }, { "compression", 0.64f },
        { "headBump", 0.73f }, { "wear", 0.77f }, { "wow", 0.61f },
        { "flutter", 0.48f }, { "hiss", 0.29f }, { "dropout", 0.56f },
        { "splice", 0.69f }, { "stereo", 0.88f }, { "mix", 0.79f },
        { "output", -4.3f }
    }};
    for (const auto& value : values) setRealValue (source, value.first, value.second);
    juce::MemoryBlock state;
    source.getStateInformation (state);
    REQUIRE (state.getSize() > 0);

    TapeMachineProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& expected : values)
    {
        const auto* value = restored.getState().getRawParameterValue (expected.first);
        REQUIRE (value != nullptr);
        CHECK (value->load() == Approx (expected.second).margin (0.0011f));
    }
}

TEST_CASE ("Tape Machine extreme wear stays finite at production sample rates")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        TapeMachineProcessor processor;
        setRealValue (processor, "tapeType", 3.0f);
        setRealValue (processor, "speed", 0.0f);
        setRealValue (processor, "input", 12.0f);
        setRealValue (processor, "drive", 1.0f);
        setRealValue (processor, "bias", 0.5f);
        setRealValue (processor, "compression", 1.0f);
        setRealValue (processor, "headBump", 1.0f);
        setRealValue (processor, "wear", 1.0f);
        setRealValue (processor, "wow", 1.0f);
        setRealValue (processor, "flutter", 1.0f);
        setRealValue (processor, "hiss", 1.0f);
        setRealValue (processor, "dropout", 1.0f);
        setRealValue (processor, "splice", 1.0f);
        setRealValue (processor, "stereo", 1.0f);
        setRealValue (processor, "mix", 1.0f);
        setRealValue (processor, "output", 6.0f);
        processor.prepareToPlay (rate, 257);
        const auto stats = renderSignal (processor, (int) rate, 257);
        INFO (rate);
        CHECK (stats.finite);
        CHECK (stats.energy > 0.001);
        CHECK (stats.peak <= 1.0001f);
        CHECK (std::abs (stats.dc) < 0.02);
    }
}

TEST_CASE ("Tape Machine hiss and splice clicks fall silent with the input")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    TapeMachineProcessor processor;
    setRealValue (processor, "hiss", 1.0f);
    setRealValue (processor, "splice", 1.0f);
    setRealValue (processor, "wear", 1.0f);
    processor.prepareToPlay (sampleRate, 256);

    // While music plays the tape adds its noise...
    const auto playing = renderSignal (processor, (int) sampleRate, 256);
    REQUIRE (playing.finite);

    // ...and two seconds after it stops, the output is silent.
    juce::MidiBuffer midi;
    float tailPeak = 0.0f;
    for (int position = 0; position < (int) sampleRate * 3; position += 256)
    {
        juce::AudioBuffer<float> audio (2, 256);
        audio.clear();
        processor.processBlock (audio, midi);
        if (position > (int) sampleRate * 2)
            tailPeak = std::max (tailPeak, audio.getMagnitude (0, 256));
    }
    CHECK (tailPeak < 1.0e-5f);

    // With silence from the start, nothing comes out at all.
    TapeMachineProcessor fresh;
    setRealValue (fresh, "hiss", 1.0f);
    setRealValue (fresh, "splice", 1.0f);
    fresh.prepareToPlay (sampleRate, 256);
    float silentPeak = 0.0f;
    for (int position = 0; position < (int) sampleRate * 2; position += 256)
    {
        juce::AudioBuffer<float> audio (2, 256);
        audio.clear();
        fresh.processBlock (audio, midi);
        silentPeak = std::max (silentPeak, audio.getMagnitude (0, 256));
    }
    CHECK (silentPeak < 1.0e-6f);
}
