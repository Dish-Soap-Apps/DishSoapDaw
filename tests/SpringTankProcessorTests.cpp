#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/springtank/SpringTank.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;

    void setValue (SpringTankProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct Stats { bool finite = true; float peak = 0; double energy = 0, dc = 0; };

    Stats render (SpringTankProcessor& processor, int totalSamples, int blockSize,
                  bool signal = true, bool impulses = true)
    {
        Stats stats; juce::MidiBuffer midi;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count); audio.clear();
            if (signal)
                for (int sample = 0; sample < count; ++sample)
                {
                    const int absolute = position + sample;
                    const double time = absolute / sampleRate;
                    float value = .08f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * 147.0 * time)
                        + .035f * (float) std::sin (
                            juce::MathConstants<double>::twoPi * 1176.0 * time);
                    if (impulses && absolute % 12000 < 48)
                        value += .22f * (1.0f - (float) (absolute % 12000) / 48.0f);
                    audio.setSample (0, sample, value);
                    audio.setSample (1, sample, value * .82f);
                }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < 2; ++channel)
                for (int sample = 0; sample < count; ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    stats.finite = stats.finite && std::isfinite (value);
                    stats.peak = std::max (stats.peak, std::abs (value));
                    stats.energy += (double) value * value; stats.dc += value;
                }
        }
        stats.dc /= (double) totalSamples * 2.0; return stats;
    }

    std::vector<float> renderModel (int model, int blockSize = 128)
    {
        SpringTankProcessor processor;
        setValue (processor, "model", (float) model); setValue (processor, "size", 1.1f);
        setValue (processor, "decay", 2.2f); setValue (processor, "drip", .5f);
        setValue (processor, "mix", 1.0f); setValue (processor, "output", -8.0f);
        processor.prepareToPlay (sampleRate, blockSize);
        std::vector<float> result ((size_t) sampleRate * 2); juce::MidiBuffer midi;
        for (int position = 0; position < (int) result.size(); position += blockSize)
        {
            const int count = std::min (blockSize, (int) result.size() - position);
            juce::AudioBuffer<float> audio (2, count); audio.clear();
            for (int sample = 0; sample < count; ++sample)
            {
                const int absolute = position + sample;
                const float value = absolute == 0 ? .5f : .06f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 311.0 * absolute / sampleRate);
                audio.setSample (0, sample, value); audio.setSample (1, sample, value);
            }
            processor.processBlock (audio, midi);
            std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + count,
                       result.begin() + position);
        }
        return result;
    }

    double difference (const std::vector<float>& a, const std::vector<float>& b)
    {
        double result = 0;
        for (size_t sample = 4096; sample < a.size(); ++sample)
            result += std::pow ((double) a[sample] - b[sample], 2.0);
        return result;
    }
}

TEST_CASE ("Spring Tank accepts matching mono and stereo layouts")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; SpringTankProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo, mismatch;
    mono.inputBuses.add (juce::AudioChannelSet::mono()); mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo()); stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    mismatch.inputBuses.add (juce::AudioChannelSet::mono()); mismatch.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono)); CHECK (processor.isBusesLayoutSupported (stereo));
    CHECK_FALSE (processor.isBusesLayoutSupported (mismatch));
}

TEST_CASE ("Spring Tank zero mix is an exact zero-latency wire")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; SpringTankProcessor processor;
    setValue (processor, "mix", 0); setValue (processor, "output", 0);
    processor.prepareToPlay (sampleRate, 257); CHECK (processor.getLatencySamples() == 0);
    juce::AudioBuffer<float> audio (2, 997), original (2, 997);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            audio.setSample (channel, sample, .4f * (float) std::sin (
                juce::MathConstants<double>::twoPi * (173 + channel * 41) * sample / sampleRate));
    original.makeCopyOf (audio); juce::MidiBuffer midi; processor.processBlock (audio, midi);
    for (int channel = 0; channel < 2; ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            CHECK (audio.getSample (channel, sample)
                   == Approx (original.getSample (channel, sample)).margin (0.0f));
}

TEST_CASE ("Every Spring Tank program is finite audible and speaker safe")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; SpringTankProcessor names;
    REQUIRE (names.getNumPrograms() == 24); CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (21) == "Kick The Tank"); CHECK (names.getProgramName (23) == "Broken Laboratory");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        SpringTankProcessor processor; processor.setCurrentProgram (program);
        processor.prepareToPlay (sampleRate, 257); const auto stats = render (processor, 96000, 257);
        INFO (program << ": " << names.getProgramName (program)); CHECK (stats.finite);
        CHECK (stats.energy > .001); CHECK (stats.peak <= 1.0001f); CHECK (std::abs (stats.dc) < .02);
    }
}

TEST_CASE ("Four Spring Tank chassis models are sonically distinct")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; const auto compact = renderModel (0);
    for (int model = 1; model < 4; ++model)
    {
        const auto other = renderModel (model); INFO (model); CHECK (difference (compact, other) > .01);
    }
}

TEST_CASE ("Spring Tank produces a decaying dispersive impulse tail")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; SpringTankProcessor processor;
    setValue (processor, "mix", 1); setValue (processor, "decay", 3); setValue (processor, "output", -8);
    processor.prepareToPlay (sampleRate, 128);
    juce::AudioBuffer<float> impulse (2, 128); impulse.clear(); impulse.setSample (0, 0, .7f); impulse.setSample (1, 0, .7f);
    juce::MidiBuffer midi; processor.processBlock (impulse, midi);
    const auto early = render (processor, (int) sampleRate, 128, false);
    const auto late = render (processor, 4 * (int) sampleRate, 128, false);
    CHECK (early.energy > .001); CHECK (late.energy > .0000001); CHECK (late.peak < .5f); CHECK (late.finite);
}

TEST_CASE ("Transient drip adds a pitched spring splash")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto dripLevel = [] (float amount)
    {
        SpringTankProcessor processor; setValue (processor, "mix", 1); setValue (processor, "drip", amount);
        setValue (processor, "output", -8); processor.prepareToPlay (sampleRate, 128);
        render (processor, (int) sampleRate, 128, true, true);
        return processor.uiDripEnergy.load();
    };
    CHECK (dripLevel (0) == Approx (0).margin (1.0e-8));
    CHECK (dripLevel (1) > .0001f);
}

TEST_CASE ("Physical kick excites the tank safely without input")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; SpringTankProcessor processor;
    setValue (processor, "mix", 1); setValue (processor, "output", -6); processor.prepareToPlay (sampleRate, 128);
    const auto silent = render (processor, 4096, 128, false); processor.triggerPhysicalKick();
    const auto kicked = render (processor, (int) sampleRate, 128, false);
    CHECK (silent.energy == Approx (0).margin (1.0e-12)); CHECK (kicked.energy > .001);
    CHECK (kicked.finite); CHECK (kicked.peak <= 1.0001f);
}

TEST_CASE ("Spring Tank processing is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; const auto small = renderModel (3, 64), large = renderModel (3, 511);
    float maximumDifference = 0;
    for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - large[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Spring Tank recalls all sixteen controls")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; SpringTankProcessor source;
    const std::array<std::pair<juce::String, float>, 16> values {{
        { "model", 3 }, { "size", 1.43f }, { "decay", 6.2f }, { "tension", .17f },
        { "damping", .73f }, { "dispersion", .91f }, { "coupling", .84f }, { "drive", .67f },
        { "drip", .79f }, { "dripTone", .22f }, { "kick", 1 }, { "predelay", 47.3f },
        { "width", .61f }, { "tone", 9111 }, { "mix", .74f }, { "output", -7.2f }
    }};
    for (const auto& value : values) setValue (source, value.first, value.second);
    juce::MemoryBlock state; source.getStateInformation (state); SpringTankProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& expected : values)
        CHECK (restored.getState().getRawParameterValue (expected.first)->load()
               == Approx (expected.second).margin (.011f));
}

TEST_CASE ("Extreme Spring Tank feedback remains finite at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        SpringTankProcessor processor; processor.setCurrentProgram (23); processor.prepareToPlay (rate, 257);
        processor.triggerPhysicalKick(); const auto stats = render (processor, (int) rate, 257);
        INFO (rate); CHECK (stats.finite); CHECK (stats.energy > .001); CHECK (stats.peak <= 1.0001f);
    }
}
