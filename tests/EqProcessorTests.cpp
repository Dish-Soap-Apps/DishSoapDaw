#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/eq/Eq.h"

#include <algorithm>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;

    void setValue (EqProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.state().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct Stats { bool finite = true; float peak = 0; double energy = 0, dc = 0; };

    Stats render (EqProcessor& processor, int totalSamples, int blockSize,
                  double frequency = 997.0, float amplitude = .08f)
    {
        Stats stats; juce::MidiBuffer midi;
        for (int position = 0; position < totalSamples; position += blockSize)
        {
            const int count = std::min (blockSize, totalSamples - position);
            juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                const int absolute = position + sample;
                const float value = amplitude * (float) std::sin (
                    juce::MathConstants<double>::twoPi * frequency * absolute / sampleRate)
                    + amplitude * .36f * (float) std::sin (
                        juce::MathConstants<double>::twoPi * frequency * 3.71 * absolute / sampleRate);
                audio.setSample (0, sample, value); audio.setSample (1, sample, value * .82f);
            }
            processor.processBlock (audio, midi);
            for (int channel = 0; channel < 2; ++channel)
                for (int sample = 0; sample < count; ++sample)
                {
                    const float value = audio.getSample (channel, sample);
                    stats.finite &= std::isfinite (value); stats.peak = std::max (stats.peak, std::abs (value));
                    stats.energy += (double) value * value; stats.dc += value;
                }
        }
        stats.dc /= (double) totalSamples * 2.0; return stats;
    }

    std::vector<float> renderProgram (int program, int blockSize)
    {
        EqProcessor processor; processor.setCurrentProgram (program); processor.prepareToPlay (sampleRate, blockSize);
        std::vector<float> output ((size_t) sampleRate * 2); juce::MidiBuffer midi;
        for (int position = 0; position < (int) output.size(); position += blockSize)
        {
            const int count = std::min (blockSize, (int) output.size() - position); juce::AudioBuffer<float> audio (2, count);
            for (int sample = 0; sample < count; ++sample)
            {
                const int absolute = position + sample;
                const float value = .09f * (float) std::sin (juce::MathConstants<double>::twoPi * 230.0 * absolute / sampleRate)
                    + .06f * (float) std::sin (juce::MathConstants<double>::twoPi * 1100.0 * absolute / sampleRate)
                    + .035f * (float) std::sin (juce::MathConstants<double>::twoPi * 6200.0 * absolute / sampleRate);
                audio.setSample (0, sample, value); audio.setSample (1, sample, value * .75f);
            }
            processor.processBlock (audio, midi);
            std::copy (audio.getReadPointer (0), audio.getReadPointer (0) + count, output.begin() + position);
        }
        return output;
    }

}

TEST_CASE ("Dynamic EQ supports mono stereo and optional sidechain layouts")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; EqProcessor processor;
    juce::AudioProcessor::BusesLayout mono, stereo, sidechain, mismatch;
    mono.inputBuses.add (juce::AudioChannelSet::mono()); mono.inputBuses.add (juce::AudioChannelSet::disabled());
    mono.outputBuses.add (juce::AudioChannelSet::mono());
    stereo.inputBuses.add (juce::AudioChannelSet::stereo()); stereo.inputBuses.add (juce::AudioChannelSet::disabled());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    sidechain.inputBuses.add (juce::AudioChannelSet::stereo()); sidechain.inputBuses.add (juce::AudioChannelSet::stereo());
    sidechain.outputBuses.add (juce::AudioChannelSet::stereo());
    mismatch.inputBuses.add (juce::AudioChannelSet::mono()); mismatch.inputBuses.add (juce::AudioChannelSet::disabled());
    mismatch.outputBuses.add (juce::AudioChannelSet::stereo());
    CHECK (processor.isBusesLayoutSupported (mono)); CHECK (processor.isBusesLayoutSupported (stereo));
    CHECK (processor.isBusesLayoutSupported (sidechain)); CHECK_FALSE (processor.isBusesLayoutSupported (mismatch));
}

TEST_CASE ("Flat Dynamic EQ is a sample exact zero latency wire")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; EqProcessor processor; processor.prepareToPlay (sampleRate, 257);
    CHECK (processor.getLatencySamples() == 0); juce::AudioBuffer<float> audio (2, 997), original (2, 997);
    for (int channel = 0; channel < 2; ++channel) for (int sample = 0; sample < 997; ++sample)
        audio.setSample (channel, sample, .4f * (float) std::sin (
            juce::MathConstants<double>::twoPi * (173 + channel * 41) * sample / sampleRate));
    original.makeCopyOf (audio); juce::MidiBuffer midi; processor.processBlock (audio, midi);
    for (int channel = 0; channel < 2; ++channel) for (int sample = 0; sample < 997; ++sample)
        CHECK (audio.getSample (channel, sample) == Approx (original.getSample (channel, sample)).margin (0));
}

TEST_CASE ("Every Dynamic EQ factory program remains finite audible and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; EqProcessor names; REQUIRE (names.getNumPrograms() == 25);
    CHECK (names.getProgramName (0) == "Flat"); CHECK (names.getProgramName (18) == "Resonance Tamer");
    CHECK (names.getProgramName (24) == "Mid Presence");
    for (int program = 0; program < names.getNumPrograms(); ++program)
    {
        EqProcessor processor; processor.setCurrentProgram (program); processor.prepareToPlay (sampleRate, 257);
        const auto stats = render (processor, 72000, 257); INFO (program << ": " << names.getProgramName (program));
        CHECK (stats.finite); CHECK (stats.energy > .001); CHECK (stats.peak < 1.0f); CHECK (std::abs (stats.dc) < .01);
    }
}

TEST_CASE ("Dynamic bands compress and expand above threshold")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto processRange = [] (float range)
    {
        EqProcessor processor; setValue (processor, "b2_freq", 1000); setValue (processor, "b2_q", 3);
        setValue (processor, "b2_dyn", range); setValue (processor, "b2_threshold", -42);
        setValue (processor, "b2_attack", .5f); setValue (processor, "b2_release", 20);
        processor.prepareToPlay (sampleRate, 128); return render (processor, 96000, 128, 1000, .18f).energy;
    };
    const double staticEnergy = processRange (0), compressed = processRange (-12), expanded = processRange (12);
    CHECK (compressed < staticEnergy * .72); CHECK (expanded > staticEnergy * 1.35);
}

TEST_CASE ("External sidechain drives Dynamic EQ independently of program audio")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto keyedEnergy = [] (float keyLevel)
    {
        EqProcessor processor; juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (juce::AudioChannelSet::stereo()); layout.inputBuses.add (juce::AudioChannelSet::stereo());
        layout.outputBuses.add (juce::AudioChannelSet::stereo()); REQUIRE (processor.setBusesLayout (layout));
        setValue (processor, "b2_freq", 1000); setValue (processor, "b2_q", 3); setValue (processor, "b2_dyn", -12);
        setValue (processor, "b2_threshold", -38); setValue (processor, "b2_attack", 1);
        processor.prepareToPlay (sampleRate, 128); juce::MidiBuffer midi; double result = 0;
        for (int block = 0; block < 500; ++block)
        {
            juce::AudioBuffer<float> audio (4, 128);
            for (int sample = 0; sample < 128; ++sample)
            {
                const int absolute = block * 128 + sample;
                const float main = .08f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000 * absolute / sampleRate);
                const float key = keyLevel * (float) std::sin (juce::MathConstants<double>::twoPi * 1000 * absolute / sampleRate);
                audio.setSample (0, sample, main); audio.setSample (1, sample, main);
                audio.setSample (2, sample, key); audio.setSample (3, sample, key);
            }
            processor.processBlock (audio, midi); if (block > 100) for (int sample = 0; sample < 128; ++sample)
                result += (double) audio.getSample (0, sample) * audio.getSample (0, sample);
        }
        CHECK (processor.uiExternalSidechain.load()); return result;
    };
    CHECK (keyedEnergy (.3f) < keyedEnergy (0) * .65);
}

TEST_CASE ("Mid and side modes affect only their selected stereo component")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    auto processMode = [] (int mode)
    {
        EqProcessor processor; setValue (processor, "b2_freq", 1000); setValue (processor, "b2_gain", 12);
        setValue (processor, "b2_q", 2); setValue (processor, "b2_mode", (float) mode);
        processor.prepareToPlay (sampleRate, 128); juce::MidiBuffer midi; double result = 0;
        for (int block = 0; block < 300; ++block)
        {
            juce::AudioBuffer<float> audio (2, 128);
            for (int sample = 0; sample < 128; ++sample)
            {
                const int absolute = block * 128 + sample;
                const float value = .08f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000 * absolute / sampleRate);
                audio.setSample (0, sample, value); audio.setSample (1, sample, -value);
            }
            processor.processBlock (audio, midi); if (block > 50) for (int sample = 0; sample < 128; ++sample)
                result += (double) audio.getSample (0, sample) * audio.getSample (0, sample);
        }
        return result;
    };
    const double midOnly = processMode (1), sideOnly = processMode (2);
    CHECK (sideOnly > midOnly * 5.0);
}

TEST_CASE ("Dynamic EQ arbitrary callback sizes render identically")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; const auto small = renderProgram (20, 64), odd = renderProgram (20, 511);
    float maximumDifference = 0; for (size_t sample = 0; sample < small.size(); ++sample)
        maximumDifference = std::max (maximumDifference, std::abs (small[sample] - odd[sample]));
    CHECK (maximumDifference < 1.0e-6f);
}

TEST_CASE ("Dynamic EQ recalls its complete parameter tree")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce; EqProcessor source;
    const auto& parameters = source.getParameters(); REQUIRE (parameters.size() == 50);
    for (int index = 0; index < parameters.size(); ++index)
        parameters[index]->setValueNotifyingHost (.13f + .72f * (float) (index % 11) / 10.0f);
    juce::MemoryBlock state; source.getStateInformation (state); EqProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    const auto& recalled = restored.getParameters(); REQUIRE (recalled.size() == parameters.size());
    for (int index = 0; index < parameters.size(); ++index)
        CHECK (recalled[index]->getValue() == Approx (parameters[index]->getValue()).margin (1.0e-6f));
}

TEST_CASE ("Dynamic EQ extreme filters remain finite at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        EqProcessor processor;
        for (int band = 0; band < eq::kNumBands; ++band)
        {
            const juce::String id = eq::kBands[band].id; setValue (processor, id + "_gain", 18);
            setValue (processor, id + "_q", 10); setValue (processor, id + "_dyn", 18);
            setValue (processor, id + "_threshold", -60);
        }
        setValue (processor, "output", -18); processor.prepareToPlay (rate, 257);
        const auto stats = render (processor, (int) rate, 257, 997, .01f);
        INFO (rate); CHECK (stats.finite); CHECK (stats.energy > .001); CHECK (stats.peak < 10.0f);
    }
}

TEST_CASE ("EQ flat identity path does not leave stale smoothed gain to spike later")
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;
    EqProcessor processor;
    const juce::String midId = eq::kBands[2].id;
    setValue (processor, midId + "_gain", 12.0f);
    processor.prepareToPlay (48000.0, 256);

    // Settle the +12 dB boost.
    const auto boosted = render (processor, 4096, 256, 1000.0f, 0.25f);
    CHECK (boosted.peak > 0.7f);

    // Return the band to 0 dB and let smoothers settle into exactIdentity.
    setValue (processor, midId + "_gain", 0.0f);
    (void) render (processor, 8192, 256, 1000.0f, 0.25f);

    // Nudge output slightly to exit exactIdentity; there must be no delayed +12 dB spike.
    setValue (processor, "output", 0.1f);
    const auto afterNudge = render (processor, 2048, 256, 1000.0f, 0.25f);
    CHECK (afterNudge.finite);
    CHECK (afterNudge.peak < 0.35f);
}
