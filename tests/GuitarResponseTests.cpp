#include <catch2/catch_test_macros.hpp>
#include "instruments/guitar/Guitar.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <vector>

namespace
{
    using namespace dishsoap;
    struct ResponseFixture { juce::ScopedJuceInitialiser_GUI initialise; };
    void set (GuitarProcessor& processor, const char* id, float value)
    {
        auto* parameter = processor.apvts.getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }
    std::vector<float> held (const char* change = nullptr, float value = 0, int blockSize = 128)
    {
        GuitarProcessor processor;
        set (processor, "body", 0); set (processor, "coupling", 0);
        set (processor, "width", 1); set (processor, "brightness", 0.95f);
        set (processor, "decay", 8);
        processor.prepareToPlay (48000, blockSize);
        std::vector<float> result (48000);
        for (int position = 0; position < 24000;)
        {
            if (position == 4096 && change != nullptr) set (processor, change, value);
            int count = std::min (blockSize, 24000 - position);
            if (position < 4096) count = std::min (count, 4096 - position);
            juce::AudioBuffer<float> block (2, count); juce::MidiBuffer midi;
            if (position == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 110), 0);
            processor.processBlock (block, midi);
            for (int i = 0; i < count; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    result[(size_t) (position + i) * 2u + (size_t) ch] = block.getSample (ch, i);
            position += count;
        }
        return result;
    }
    double difference (const std::vector<float>& a, const std::vector<float>& b, int start = 0)
    {
        double maximum = 0;
        for (size_t i = (size_t) start * 2u; i < a.size(); ++i)
            maximum = std::max (maximum, std::abs ((double) a[i] - b[i]));
        return maximum;
    }
}

TEST_CASE_METHOD (ResponseFixture, "Guitar brightness follows live edits without a MIDI controller", "[guitar-response]")
{
    const auto original = held(), dark = held ("brightness", 0.1f);
    INFO ("maximum change " << difference (original, dark, 4096));
    CHECK (difference (original, dark, 4096) > 0.005);
    CHECK (difference (dark, held ("brightness", 0.1f, 511)) < 1.0e-6);
}

TEST_CASE_METHOD (ResponseFixture, "Guitar output and width automation ramp on ringing notes", "[guitar-response]")
{
    const auto original = held();
    for (const char* id : { "level", "width", "double" })
    {
        const float target = juce::String (id) == "level" ? -24.0f : juce::String (id) == "width" ? 0.0f : 1.0f;
        const auto changed = held (id, target);
        CHECK (difference (changed, held (id, target, 511)) < 1.0e-6);
        const double first = std::abs ((double) changed[8192] - original[8192]);
        const double later = difference (original, changed, 4200);
        INFO (id << ": first " << first << ", later " << later);
        CHECK (later > 0.001);
        CHECK (first < later * 0.03);
    }
}

TEST_CASE_METHOD (ResponseFixture, "Guitar single take has string spread without a fixed left bank offset", "[guitar-response]")
{
    const auto audio = held();
    double left = 0, right = 0;
    for (size_t i = 0; i < audio.size(); i += 2)
    { left += audio[i] * audio[i]; right += audio[i+1] * audio[i+1]; }
    const double ratio = std::sqrt (right / left);
    const double expected = std::tan ((1.0 - 2.5 * 0.045) * juce::MathConstants<double>::pi * 0.25);
    INFO ("right/left " << ratio << ", expected " << expected);
    CHECK (std::abs (ratio - expected) < 1.0e-5);
}

TEST_CASE ("Guitar repeated picks hand over without a hard output step", "[guitar-response]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (auto articulation : { dishsoap::dsp::GuitarArticulation::sustain,
                                  dishsoap::dsp::GuitarArticulation::palmMute })
        {
            dishsoap::dsp::ModeledGuitarString string;
            string.prepare (rate, 10);
            dishsoap::dsp::GuitarExcitation excitation;
            excitation.articulation = articulation;
            string.trigger (130.8128f, excitation);
            float last = 0;
            for (int i = 0; i < (int) (rate * 0.02); ++i) last = string.render();
            excitation.seed = 9173;
            string.trigger (130.8128f, excitation);
            const float jump = std::abs (string.render() - last);
            INFO (rate << ", articulation " << (int) articulation << ", jump " << jump);
            CHECK (jump < 1.0e-6f);
            bool finite = true;
            for (int i = 0; i < 10000; ++i) finite &= std::isfinite (string.render());
            CHECK (finite);
        }
}

TEST_CASE ("Guitar very low release begins before a full delay circulation", "[guitar-response]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        dishsoap::dsp::ModeledGuitarString heldString, released;
        heldString.prepare (rate, 10); released.prepare (rate, 10);
        dishsoap::dsp::GuitarExcitation excitation;
        excitation.brightness = 0.95f; excitation.decaySeconds = 8;
        excitation.pickupAmount = 0;
        heldString.trigger (13.75f, excitation); released.trigger (13.75f, excitation);
        for (int i = 0; i < (int) (rate * 0.1); ++i) { heldString.render(); released.render(); }
        released.release (0.025f);
        double heldEnergy = 0, releaseEnergy = 0;
        for (int i = 0; i < (int) (rate * 0.035); ++i)
        {
            const double a = heldString.render(), b = released.render();
            if (i > (int) (rate * 0.025)) { heldEnergy += a*a; releaseEnergy += b*b; }
        }
        INFO (rate << ", release/held RMS " << std::sqrt (releaseEnergy / heldEnergy));
        CHECK (releaseEnergy < heldEnergy * 0.001);
    }
}

TEST_CASE_METHOD (ResponseFixture, "Guitar repeatable local CPU diagnostic", "[.guitar-response-benchmark]")
{
    // Debug-build diagnostic, not a hardware deadline gate. Time only the real processBlock;
    // all input construction and allocation happen outside the measured interval.
    for (int blockSize : { 64, 512 })
        for (bool palm : { false, true })
        {
            std::array<double, 3> measurements {};
            for (auto& seconds : measurements)
            {
                GuitarProcessor processor;
                processor.setCurrentProgram (palm ? 21 : 33);
                set (processor, "body", 0.4f); set (processor, "coupling", 0.4f);
                processor.prepareToPlay (48000, blockSize);
                juce::AudioBuffer<float> block (2, blockSize);
                juce::MidiBuffer midi;
                const int total = 96000;
                for (int position = 0; position < total; position += blockSize)
                {
                    midi.clear();
                    if (position % 4096 == 0)
                        for (int note : { 40, 45, 50, 55, 59, 64 })
                            midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), 0);
                    const auto begin = std::chrono::steady_clock::now();
                    processor.processBlock (block, midi);
                    seconds += std::chrono::duration<double> (std::chrono::steady_clock::now() - begin).count();
                }
            }
            std::sort (measurements.begin(), measurements.end());
            std::cout << "block=" << blockSize << " palm=" << palm
                      << " median callback seconds per 2s audio=" << measurements[1] << '\n';
        }
}
