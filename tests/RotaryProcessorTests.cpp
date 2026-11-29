#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/rotary/Rotary.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;

    void setValue (RotaryProcessor& processor, const juce::String& id, float value)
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

    Stats render (RotaryProcessor& processor, int totalSamples, int blockSize,
                  bool signal = true, bool monoSource = false)
    {
        Stats stats;
        juce::MidiBuffer midi;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count);
            audio.clear();
            if (signal)
                for (int sample = 0; sample < count; ++sample)
                {
                    const auto absolute = position + sample;
                    const auto time = (double) absolute / sampleRate;
                    const float envelope = 0.58f + 0.42f * (float) std::exp (-std::fmod (time, 0.25) * 18.0);
                    const float value = envelope * (0.10f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * 110.0 * time)
                        + 0.055f * (float) std::sin (
                            juce::MathConstants<double>::twoPi * 440.0 * time)
                        + 0.028f * (float) std::sin (
                            juce::MathConstants<double>::twoPi * 1320.0 * time));
                    audio.setSample (0, sample, value);
                    audio.setSample (1, sample, monoSource ? value : value * 0.83f);
                }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < 2; ++channel)
                for (int sample = 0; sample < count; ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    stats.finite = stats.finite && std::isfinite (value);
                    stats.peak = std::max (stats.peak, std::abs (value));
                    stats.energy += (double) value * value;
                    stats.dc += value;
                }
        }
        stats.dc /= (double) totalSamples * 2.0;
        return stats;
    }

    std::vector<float> renderSettings (int mode, float doppler, float stereo,
                                       float angle, int blockSize = 128)
    {
        RotaryProcessor processor;
        setValue (processor, "mode", (float) mode);
        setValue (processor, "inertia", 0.12f);
        setValue (processor, "doppler", doppler);
        setValue (processor, "stereo", stereo);
        setValue (processor, "angle", angle);
        setValue (processor, "room", 0.0f);
        setValue (processor, "mix", 1.0f);
        setValue (processor, "output", -6.0f);
        processor.prepareToPlay (sampleRate, blockSize);
        std::vector<float> result ((size_t) sampleRate * 2);
        juce::MidiBuffer midi;
        for (int position = 0; position < (int) result.size(); position += blockSize)
        {
            const int count = std::min (blockSize, (int) result.size() - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                const int absolute = position + sample;
                const float value = 0.12f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 311.0 * absolute / sampleRate)
                    + 0.05f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * 933.0 * absolute / sampleRate);
                audio.setSample (0, sample, value);
                audio.setSample (1, sample, value);
            }
            processor.processBlock (audio, midi);
            std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + count,
                       result.begin() + position);
        }
        return result;
    }

    double difference (const std::vector<float>& a, const std::vector<float>& b)
    {
        double result = 0.0;
        for (size_t sample = 1024; sample < a.size(); ++sample)
            result += std::pow ((double) a[sample] - b[sample], 2.0);
        return result;
    }
}

TEST_CASE ("Rotary accepts matching mono and stereo layouts")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    RotaryProcessor processor;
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

TEST_CASE ("Rotary reports and aligns its dry cabinet reference latency")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    RotaryProcessor processor;
    setValue (processor, "mix", 0.0f);
    setValue (processor, "output", 0.0f);
    processor.prepareToPlay (sampleRate, 257);
    const int latency = processor.getLatencySamples();
    CHECK (latency == (int) std::ceil (sampleRate * 0.003));
    juce::AudioBuffer<float> audio (2, latency + 32);
    audio.clear();
    audio.setSample (0, 0, 0.5f);
    audio.setSample (1, 0, -0.4f);
    juce::MidiBuffer midi;
    processor.processBlock (audio, midi);
    CHECK (audio.getSample (0, latency) == Approx (0.5f).margin (1.0e-7f));
    CHECK (audio.getSample (1, latency) == Approx (-0.4f).margin (1.0e-7f));
}

TEST_CASE ("Every Rotary factory program is finite audible and speaker safe")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    RotaryProcessor names;
    REQUIRE (names.getNumPrograms() == 24);
    CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (12) == "Brake Slowdown");
    CHECK (names.getProgramName (23) == "Rotor Storm");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        RotaryProcessor processor;
        processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 257);
        const auto stats = render (processor, 96000, 257);
        INFO (program << ": " << names.getProgramName (program));
        CHECK (stats.finite);
        CHECK (stats.energy > 0.001);
        CHECK (stats.peak <= 1.0001f);
        CHECK (std::abs (stats.dc) < 0.02);
    }
}

TEST_CASE ("Horn and drum accelerate and brake with independent inertia")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    RotaryProcessor processor;
    setValue (processor, "mode", 2.0f);
    setValue (processor, "inertia", 0.78f);
    processor.prepareToPlay (sampleRate, 128);
    render (processor, 2 * (int) sampleRate, 128);
    const float fastHorn = processor.uiHornSpeed.load();
    const float fastDrum = processor.uiDrumSpeed.load();
    CHECK (fastHorn > 2.0f);
    CHECK (fastDrum > 1.0f);
    CHECK (fastHorn > fastDrum);

    setValue (processor, "mode", 0.0f);
    render (processor, (int) (sampleRate * 0.75), 128);
    const float brakingHorn = processor.uiHornSpeed.load();
    const float brakingDrum = processor.uiDrumSpeed.load();
    CHECK (brakingHorn < fastHorn);
    CHECK (brakingDrum < fastDrum);
    CHECK (brakingDrum / fastDrum > brakingHorn / fastHorn);
}

TEST_CASE ("Chorale and tremolo motors settle toward distinct speeds")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    RotaryProcessor slow, fast;
    setValue (slow, "mode", 1.0f); setValue (slow, "inertia", 0.1f);
    setValue (fast, "mode", 2.0f); setValue (fast, "inertia", 0.1f);
    slow.prepareToPlay (sampleRate, 128); fast.prepareToPlay (sampleRate, 128);
    render (slow, 3 * (int) sampleRate, 128);
    render (fast, 3 * (int) sampleRate, 128);
    CHECK (slow.uiHornSpeed.load() == Approx (0.72f).margin (0.03f));
    CHECK (slow.uiDrumSpeed.load() == Approx (0.48f).margin (0.05f));
    CHECK (fast.uiHornSpeed.load() > 6.0f);
    CHECK (fast.uiDrumSpeed.load() > 4.6f);
}

TEST_CASE ("Doppler and microphone geometry create distinct cabinet motion")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const auto staticCabinet = renderSettings (2, 0.0f, 0.0f, 90.0f);
    const auto movingCabinet = renderSettings (2, 1.0f, 1.0f, 180.0f);
    CHECK (difference (staticCabinet, movingCabinet) > 0.05);
}

TEST_CASE ("Rotary stereo microphone angle separates left and right")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    RotaryProcessor processor;
    setValue (processor, "mode", 2.0f);
    setValue (processor, "inertia", 0.1f);
    setValue (processor, "stereo", 1.0f);
    setValue (processor, "angle", 180.0f);
    setValue (processor, "room", 0.0f);
    setValue (processor, "mix", 1.0f);
    processor.prepareToPlay (sampleRate, 128);
    juce::MidiBuffer midi;
    double differenceEnergy = 0.0;
    for (int block = 0; block < 750; ++block)
    {
        juce::AudioBuffer<float> audio (2, 128);
        for (int sample = 0; sample < 128; ++sample)
        {
            const int absolute = block * 128 + sample;
            const float value = 0.12f * (float) std::sin (
                juce::MathConstants<double>::twoPi * 330.0 * absolute / sampleRate);
            audio.setSample (0, sample, value); audio.setSample (1, sample, value);
        }
        processor.processBlock (audio, midi);
        if (block > 20)
            for (int sample = 0; sample < 128; ++sample)
                differenceEnergy += std::pow ((double) audio.getSample (0, sample)
                                              - audio.getSample (1, sample), 2.0);
    }
    CHECK (differenceEnergy > 0.01);
}

TEST_CASE ("Rotary motion is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const auto small = renderSettings (2, 0.8f, 0.7f, 120.0f, 64);
    const auto large = renderSettings (2, 0.8f, 0.7f, 120.0f, 511);
    float maximumDifference = 0.0f;
    for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - large[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Rotary recalls all fourteen controls")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    RotaryProcessor source;
    const std::array<std::pair<juce::String, float>, 14> values {{
        { "mode", 2 }, { "speed", 1.37f }, { "inertia", .81f }, { "crossover", 1111 },
        { "hornLevel", 3.2f }, { "drumLevel", -4.6f }, { "drive", .73f },
        { "doppler", .91f }, { "distance", 2.22f }, { "angle", 157 },
        { "stereo", .67f }, { "room", .54f }, { "mix", .78f }, { "output", -5.4f }
    }};
    for (const auto& value : values) setValue (source, value.first, value.second);
    juce::MemoryBlock state;
    source.getStateInformation (state);
    RotaryProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& expected : values)
        CHECK (restored.getState().getRawParameterValue (expected.first)->load()
               == Approx (expected.second).margin (.011f));
}

TEST_CASE ("Extreme Rotary cabinet settings remain finite at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        RotaryProcessor processor;
        processor.setCurrentProgram (23);
        processor.prepareToPlay (rate, 257);
        const auto stats = render (processor, (int) rate, 257);
        INFO (rate);
        CHECK (stats.finite);
        CHECK (stats.energy > .001);
        CHECK (stats.peak <= 1.0001f);
    }
}
