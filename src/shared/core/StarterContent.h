#pragma once

#include "SampleIO.h"
#include "dsp/Biquad.h"
#include "dsp/FdnReverb.h"

namespace dishsoap::starter
{
    // Original procedural content, generated off the audio thread. These are
    // synthesized sounds, not recordings of performers, products or real rooms.
    inline LoadedAudio glassReed()
    {
        constexpr double rate = 48000;
        constexpr int length = 96000;
        auto audio = std::make_shared<juce::AudioBuffer<float>> (2, length);
        const double fundamental = juce::MidiMessage::getMidiNoteInHertz (60);
        for (int i = 0; i < length; ++i)
        {
            const double t = i / rate, phase = juce::MathConstants<double>::twoPi * fundamental * t;
            const float fade = (float) std::min ({ 1.0, t / .006, (length - 1 - i) / (rate * .012) });
            const float body = .25f * (float) std::sin (phase)
                + .09f * (float) std::sin (phase * 2) + .065f * (float) std::sin (phase * 3)
                + .045f * (float) (std::sin (phase * 5) * std::exp (-t * 1.7))
                + .025f * (float) (std::sin (phase * 7) * std::exp (-t * 3.0));
            audio->setSample (0, i, body * fade * (.85f + .15f * (float) std::exp (-t * 2)));
            audio->setSample (1, i, audio->getSample (0, i));
        }
        return { std::move (audio), rate, "Starter Glass Reed - C4 (synthesized)" };
    }

    inline LoadedAudio drum (int role)
    {
        role = juce::jlimit (0, 15, role);
        constexpr double rate = 48000;
        static constexpr std::array<const char*, 16> names {{
            "Kick", "Snare", "Rim", "Clap", "Closed Hat", "Open Hat", "Pedal Hat", "Tambourine",
            "Low Tom", "Mid Tom", "High Tom", "Piccolo Tom", "Crash", "Ride", "Splash", "Bell" }};
        static constexpr std::array<double, 16> durations {{
            .9, .55, .16, .45, .15, .65, .20, .55, .7, .6, .5, .4, 1.8, 1.4, .9, 1.2 }};
        static constexpr std::array<float, 16> peaks {{
            .45f,.28f,.22f,.28f,.11f,.14f,.10f,.16f,.30f,.28f,.26f,.24f,.23f,.22f,.20f,.20f }};
        const int length = (int) (durations[(size_t) role] * rate);
        auto audio = std::make_shared<juce::AudioBuffer<float>> (1, length);
        dsp::Biquad highpass, lowpass;
        highpass.makeHighpass (rate, role >= 4 && role <= 7 ? 4800.0f : 800.0f, .707f);
        lowpass.makeLowpass (rate, 15000, .707f);
        std::uint32_t random = 0x44534b54u ^ (std::uint32_t) role * 0x9e3779b9u;
        double phase = 0;
        float peak = 0;
        for (int i = 0; i < length; ++i)
        {
            const double t = i / rate;
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            const float noise = highpass.process ((float) (random & 0xffffu) / 32767.5f - 1);
            double value = 0;
            if (role == 0)
            {
                phase += juce::MathConstants<double>::twoPi * (49 + 130 * std::exp (-t * 62)) / rate;
                value = std::sin (phase) * std::exp (-t * 8) + noise * .1 * std::exp (-t * 350);
            }
            else if (role == 1)
                value = (.55 * std::sin (t * 2 * juce::MathConstants<double>::pi * 185)
                    + .22 * std::sin (t * 2 * juce::MathConstants<double>::pi * 310)) * std::exp (-t * 27)
                    + noise * 1.4 * std::exp (-t * 16);
            else if (role == 2 || role == 15)
            {
                const double hz = role == 2 ? 720 : 670;
                value = (std::sin (t * 2 * juce::MathConstants<double>::pi * hz)
                    + .6 * std::sin (t * 2 * juce::MathConstants<double>::pi * hz * 2.71))
                    * std::exp (-t * (role == 2 ? 80 : 8));
            }
            else if (role == 3)
            {
                double burst = std::exp (-t * 28);
                for (double start : { .011, .021, .031 })
                    if (t >= start) burst += .7 * std::exp (-(t - start) * 150);
                value = noise * burst;
            }
            else if (role >= 8 && role <= 11)
            {
                const double hz = 92 * std::pow (1.27, role - 8);
                phase += juce::MathConstants<double>::twoPi * hz * (1 + .3 * std::exp (-t * 30)) / rate;
                value = (std::sin (phase) + .22 * std::sin (phase * 1.61)) * std::exp (-t * (9 + role - 8))
                    + noise * .15 * std::exp (-t * 90);
            }
            else
            {
                const double damping = (role == 4 || role == 6) ? 55 : role < 8 ? 14 : 5;
                double metal = 0;
                for (double ratio : { 1.0, 1.342, 1.781, 2.331, 3.113, 4.071 })
                    metal += std::sin (t * juce::MathConstants<double>::twoPi * (role == 13 ? 740 : 1180) * ratio) / 6;
                value = (noise * .85 + metal * .65) * std::exp (-t * damping);
            }
            const float fade = (float) std::min ({ 1.0, t / .0004, (length - 1 - i) / (rate * .008) });
            const float output = lowpass.process ((float) value) * fade;
            audio->setSample (0, i, output);
            peak = std::max (peak, std::abs (output));
        }
        if (peak > 0) audio->applyGain (peaks[(size_t) role] / peak);
        return { std::move (audio), rate, "Starter " + juce::String (names[(size_t) role]) + " (synthesized)" };
    }

    inline LoadedAudio response (int type)
    {
        type = juce::jlimit (0, 3, type);
        constexpr double rate = 48000;
        const double seconds = std::array<double, 4> {{ .7, 1.4, 2.4, 4.0 }}[(size_t) type];
        auto audio = std::make_shared<juce::AudioBuffer<float>> (2, (int) (rate * seconds));
        dsp::FdnReverb room;
        room.prepare (rate);
        room.setParams (.06f + .16f * (float) type, .25f + .1f * (float) type, 1, 1);
        room.setRoomSize (.18f + .24f * (float) type);
        room.setModulation (0);
        for (int i = 0; i < audio->getNumSamples(); ++i)
        {
            float left = i == 0 ? 1.0f : 0.0f, right = left;
            room.process (left, right);
            audio->setSample (0, i, left); audio->setSample (1, i, right);
        }
        for (int ch = 0; ch < 2; ++ch)
            audio->applyGainRamp (ch, audio->getNumSamples() - 2400, 2400, 1, 0);
        return { std::move (audio), rate, "Generated " + juce::String (
            std::array<const char*, 4> {{ "Small Room", "Bright Chamber", "Soft Hall", "Long Space" }}[(size_t) type]) };
    }
}
