#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/flanger/Flanger.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;

    void setValue (FlangerProcessor& processor, const juce::String& id, float value)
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

    Stats render (FlangerProcessor& processor, int totalSamples, int blockSize, bool signal = true)
    {
        Stats stats;
        juce::MidiBuffer midi;
        std::uint32_t random = 0x464c4745u;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count);
            audio.clear();
            if (signal)
                for (int sample = 0; sample < count; ++sample)
                {
                    random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                    const float noise = ((float) (random & 0xffffu) / 32768.0f - 1.0f) * 0.018f;
                    const int absolute = position + sample;
                    const double time = absolute / sampleRate;
                    const float value = 0.12f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * 147.0 * time)
                        + 0.07f * (float) std::sin (
                            juce::MathConstants<double>::twoPi * 1177.0 * time) + noise;
                    audio.setSample (0, sample, value);
                    audio.setSample (1, sample, value * 0.78f);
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

    std::vector<float> renderModel (int model, int blockSize = 128)
    {
        FlangerProcessor processor;
        setValue (processor, "model", (float) model);
        setValue (processor, "rate", 0.31f);
        setValue (processor, "depth", 0.82f);
        setValue (processor, "manual", 0.5f);
        setValue (processor, "feedback", 0.54f);
        setValue (processor, "drive", 0.3f);
        setValue (processor, "mix", 0.5f);
        setValue (processor, "output", -4.0f);
        processor.prepareToPlay (sampleRate, blockSize);
        std::vector<float> result (48000);
        juce::MidiBuffer midi;
        std::uint32_t random = 0x13572468u;
        for (int position = 0; position < (int) result.size(); position += blockSize)
        {
            const int count = std::min (blockSize, (int) result.size() - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                const float noise = ((float) (random & 0xffffu) / 32768.0f - 1.0f) * 0.02f;
                const int absolute = position + sample;
                const float value = 0.11f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 311.0 * absolute / sampleRate) + noise;
                audio.setSample (0, sample, value);
                audio.setSample (1, sample, value * 0.8f);
            }
            processor.processBlock (audio, midi);
            std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + count,
                       result.begin() + position);
        }
        return result;
    }
}

TEST_CASE ("Flanger accepts matching mono and stereo layouts")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    FlangerProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo, mismatch;
    mono.inputBuses.add (juce::AudioChannelSet::mono()); mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo()); stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    mismatch.inputBuses.add (juce::AudioChannelSet::mono()); mismatch.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono));
    CHECK (processor.isBusesLayoutSupported (stereo));
    CHECK_FALSE (processor.isBusesLayoutSupported (mismatch));
}

TEST_CASE ("Flanger reports and exactly aligns its dry reference latency")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    FlangerProcessor processor;
    setValue (processor, "mix", 0.0f); setValue (processor, "output", 0.0f);
    processor.prepareToPlay (sampleRate, 257);
    const int latency = processor.getLatencySamples();
    CHECK (latency == (int) std::ceil (sampleRate * 0.0045));
    juce::AudioBuffer<float> audio (2, latency + 32); audio.clear();
    audio.setSample (0, 0, 0.5f); audio.setSample (1, 0, -0.4f);
    juce::MidiBuffer midi; processor.processBlock (audio, midi);
    CHECK (audio.getSample (0, latency) == Approx (0.5f).margin (1.0e-7f));
    CHECK (audio.getSample (1, latency) == Approx (-0.4f).margin (1.0e-7f));
}

TEST_CASE ("Every Flanger factory program is finite audible and speaker safe")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    FlangerProcessor names;
    REQUIRE (names.getNumPrograms() == 24);
    CHECK (names.getProgramName (0) == "Init");
    CHECK (names.getProgramName (18) == "Zero Crossing");
    CHECK (names.getProgramName (23) == "Runaway Aircraft");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        FlangerProcessor processor; processor.setCurrentProgram (program); processor.prepareToPlay (sampleRate, 257);
        const auto stats = render (processor, 72000, 257);
        INFO (program << ": " << names.getProgramName (program));
        CHECK (stats.finite); CHECK (stats.energy > 0.001); CHECK (stats.peak <= 1.0001f);
        CHECK (std::abs (stats.dc) < 0.02);
    }
}

TEST_CASE ("BBD tape jet and through-zero models are audibly distinct")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const auto bbd = renderModel (0);
    for (int model = 1; model < 4; ++model)
    {
        const auto other = renderModel (model); double difference = 0.0;
        for (size_t sample = 1024; sample < bbd.size(); ++sample)
            difference += std::pow ((double) bbd[sample] - other[sample], 2.0);
        INFO (model); CHECK (difference > 0.01);
    }
}

TEST_CASE ("Through-zero path travels to both sides of the delayed dry reference")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    FlangerProcessor processor;
    setValue (processor, "model", 3.0f); setValue (processor, "rate", 2.0f);
    setValue (processor, "depth", 1.0f); setValue (processor, "manual", 0.5f);
    processor.prepareToPlay (sampleRate, 128);
    float minimum = 100.0f, maximum = -100.0f;
    for (int block = 0; block < 240; ++block)
    {
        render (processor, 128, 128);
        const float delay = processor.uiDelayLeftMs.load();
        minimum = std::min (minimum, delay); maximum = std::max (maximum, delay);
    }
    CHECK (minimum < -1.0f); CHECK (maximum > 1.0f);
}

TEST_CASE ("Flanger feedback rings after the source stops without running away")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    FlangerProcessor processor; processor.setCurrentProgram (15); processor.prepareToPlay (sampleRate, 128);
    render (processor, 12000, 128, true); const auto tail = render (processor, 12000, 128, false);
    CHECK (tail.finite); CHECK (tail.energy > 0.001); CHECK (tail.peak <= 1.0001f);
}

TEST_CASE ("Every Flanger program is silent without input and dies away after it")
{
    // Path Drive gains quiet signals inside the feedback loop, so fifteen
    // programs had a loop gain above 1 and rang on at full level forever (the
    // BBD ones started from their own noise), and the BBD hiss never stopped.
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    FlangerProcessor names;
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        INFO (program << ": " << names.getProgramName (program));
        FlangerProcessor processor; processor.setCurrentProgram (program); processor.prepareToPlay (sampleRate, 256);
        CHECK (render (processor, (int) sampleRate, 256, false).peak < 1.0e-7f);
        render (processor, 2 * (int) sampleRate, 256, true);
        render (processor, 3 * (int) sampleRate, 256, false);
        CHECK (render (processor, (int) sampleRate, 256, false).peak < 1.0e-5f);
    }
}

TEST_CASE ("Path Drive cannot push the Flanger's feedback loop past unity")
{
    // Feedback alone tops out at 0.94; with drive, the loop is held just under
    // unity instead of growing to a constant howl from a single impulse.
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (float feedback : { 0.94f, -0.94f })
    {
        INFO (feedback);
        FlangerProcessor processor;
        setValue (processor, "model", 2.0f); setValue (processor, "depth", 0.0f); setValue (processor, "manual", 0.5f);
        setValue (processor, "feedback", feedback); setValue (processor, "drive", 1.0f);
        setValue (processor, "mix", 1.0f); setValue (processor, "output", 0.0f);
        processor.prepareToPlay (sampleRate, 128);
        juce::AudioBuffer<float> impulse (2, 128); impulse.clear();
        impulse.setSample (0, 0, 0.5f); impulse.setSample (1, 0, 0.5f);
        juce::MidiBuffer midi; processor.processBlock (impulse, midi);
        const auto early = render (processor, 4800, 128, false);
        render (processor, 43200, 128, false);
        const auto late = render (processor, 4800, 128, false);
        CHECK (early.peak > 0.01f);
        CHECK (late.peak < early.peak * 0.01f);
    }
}

TEST_CASE ("Positive and negative comb polarity produce different cancellation")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto renderPolarity = [] (float polarity)
    {
        FlangerProcessor processor; setValue (processor, "model", 2); setValue (processor, "polarity", polarity);
        setValue (processor, "depth", 0); setValue (processor, "manual", .45f); setValue (processor, "mix", .5f);
        processor.prepareToPlay (sampleRate, 128); return render (processor, 48000, 128).energy;
    };
    const double positive = renderPolarity (0), negative = renderPolarity (1);
    CHECK (std::abs (positive - negative) > 0.1);
}

TEST_CASE ("Flanger modulation is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    const auto small = renderModel (1, 64), large = renderModel (1, 511);
    float maximumDifference = 0.0f;
    for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - large[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Flanger recalls all twelve controls")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    FlangerProcessor source;
    const std::array<std::pair<juce::String, float>, 12> values {{
        { "model", 3 }, { "shape", 2 }, { "polarity", 1 }, { "rate", 3.4f },
        { "depth", .87f }, { "manual", .26f }, { "feedback", -.71f }, { "tone", 8432 },
        { "drive", .66f }, { "stereo", .91f }, { "mix", .58f }, { "output", -4.3f }
    }};
    for (const auto& value : values) setValue (source, value.first, value.second);
    juce::MemoryBlock state; source.getStateInformation (state);
    FlangerProcessor restored; restored.setStateInformation (state.getData(), (int) state.getSize());
    for (const auto& expected : values)
        CHECK (restored.getState().getRawParameterValue (expected.first)->load()
               == Approx (expected.second).margin (.011f));
}

TEST_CASE ("Extreme Flanger settings remain finite at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        FlangerProcessor processor; processor.setCurrentProgram (23); processor.prepareToPlay (rate, 257);
        const auto stats = render (processor, (int) rate, 257);
        INFO (rate); CHECK (stats.finite); CHECK (stats.energy > .001); CHECK (stats.peak <= 1.0001f);
    }
}
