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
        std::uint32_t rng = 0x52454544u;
        dsp::Biquad breathBp;
        breathBp.makeBandpass (rate, 2600.0f, 1.4f);
        for (int i = 0; i < length; ++i)
        {
            const double t = i / rate;
            const double phL = juce::MathConstants<double>::twoPi * fundamental * t;
            const double phR = juce::MathConstants<double>::twoPi * (fundamental * 1.0018) * t;
            const float fade = (float) std::min ({ 1.0, t / .008, (length - 1 - i) / (rate * .014) });
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            const float breath = breathBp.process ((float) (rng & 0xffffu) / 32767.5f - 1.0f)
                * 0.06f * (float) std::exp (-t * 26.0);
            auto renderCh = [t] (double phase, double detuneOffset)
            {
                const float body = .24f * (float) std::sin (phase)
                    + .095f * (float) std::sin (phase * 2.0 + detuneOffset)
                    + .065f * (float) std::sin (phase * 3.0 - detuneOffset * 0.7)
                    + .045f * (float) (std::sin (phase * 5.0) * std::exp (-t * 1.6))
                    + .028f * (float) (std::sin (phase * 7.0) * std::exp (-t * 2.8));
                return std::tanh (body * 1.15f) * 0.9f;
            };
            const float env = fade * (.82f + .18f * (float) std::exp (-t * 2.2));
            audio->setSample (0, i, (renderCh (phL, 0.0) + breath) * env);
            audio->setSample (1, i, (renderCh (phR, 0.35) - breath * 0.6f) * env);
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
        dsp::Biquad highpass, bandpass, lowpass;
        highpass.makeHighpass (rate, (role >= 4 && role <= 7) ? 6200.0f : (role >= 12 && role <= 14 ? 4200.0f : 900.0f), .707f);
        bandpass.makeBandpass (rate, role == 3 ? 1350.0f : (role == 1 ? 2600.0f : 1850.0f), role == 3 ? 1.5f : 1.1f);
        lowpass.makeLowpass (rate, role == 0 ? 9500.0f : 15500.0f, .707f);
        std::uint32_t random = 0x44534b54u ^ (std::uint32_t) role * 0x9e3779b9u;
        double phase = 0, phase2 = 0;
        float peak = 0;
        for (int i = 0; i < length; ++i)
        {
            const double t = i / rate;
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            const float rawNoise = (float) (random & 0xffffu) / 32767.5f - 1.0f;
            const float noise = highpass.process (rawNoise);
            const float bpNoise = bandpass.process (rawNoise);
            double value = 0;
            if (role == 0)
            {
                // Punchy studio kick: fast pitch drop + warm sub body + beater knock transient.
                const double freq = 46.0 + 165.0 * std::exp (-t * 78.0) + 32.0 * std::exp (-t * 18.0);
                phase += juce::MathConstants<double>::twoPi * freq / rate;
                phase2 += juce::MathConstants<double>::twoPi * 1650.0 / rate;
                const double body = std::tanh (1.55 * std::sin (phase)) * std::exp (-t * 7.2);
                const double click = (std::sin (phase2) * 0.24 + bpNoise * 0.22) * std::exp (-t * 280.0);
                value = body + click;
            }
            else if (role == 1)
            {
                // Layered snare: pitch-dropping shell + crisp rim crack + sculpted wire rattle.
                const double shellHz = 176.0 + 62.0 * std::exp (-t * 95.0);
                phase += juce::MathConstants<double>::twoPi * shellHz / rate;
                const double shell = (0.62 * std::sin (phase) + 0.24 * std::sin (phase * 1.72)) * std::exp (-t * 24.0);
                const double crack = bpNoise * 0.75 * std::exp (-t * 130.0);
                const double wires = (noise * 0.95 + bpNoise * 0.75) * std::exp (-t * 14.5);
                value = std::tanh ((shell + crack + wires) * 1.25);
            }
            else if (role == 2 || role == 15)
            {
                const double hz = role == 2 ? 780.0 : 670.0;
                const double wood = (std::sin (t * 2 * juce::MathConstants<double>::pi * hz)
                    + .58 * std::sin (t * 2 * juce::MathConstants<double>::pi * hz * 2.41)
                    + .30 * std::sin (t * 2 * juce::MathConstants<double>::pi * hz * 4.17))
                    * std::exp (-t * (role == 2 ? 68.0 : 7.5));
                value = std::tanh (wood * 1.35) + (role == 2 ? bpNoise * 0.28 * std::exp (-t * 190.0) : 0.0);
            }
            else if (role == 3)
            {
                // Multi-hand staggered flam clap through resonant 1.35 kHz bandpass + tail.
                double burst = 0.0;
                for (double start : { 0.0, 0.009, 0.019, 0.029 })
                    if (t >= start)
                        burst += 0.85 * std::exp (-(t - start) * 165.0);
                const double tail = t >= 0.025 ? 0.52 * std::exp (-(t - 0.025) * 16.0) : 0.0;
                value = std::tanh ((bpNoise * 1.4 + noise * 0.35) * (burst + tail) * 1.3);
            }
            else if (role >= 8 && role <= 11)
            {
                const double baseHz = 86.0 * std::pow (1.28, role - 8);
                phase += juce::MathConstants<double>::twoPi * baseHz * (1.0 + 0.52 * std::exp (-t * 42.0)) / rate;
                const double shell = (std::sin (phase) + 0.24 * std::sin (phase * 1.59) + 0.10 * std::sin (phase * 2.13))
                    * std::exp (-t * (8.5 + (role - 8) * 1.2));
                const double stick = bpNoise * 0.26 * std::exp (-t * 140.0);
                value = std::tanh ((shell + stick) * 1.25);
            }
            else
            {
                // Classic 6-oscillator inharmonic metallic cymbal/hat cluster + airy highpassed noise.
                const double damping = (role == 4 || role == 6) ? 48.0 : role < 8 ? 11.5 : (role == 14 ? 7.5 : 3.8);
                const double baseHz = role == 13 ? 720.0 : (role == 12 ? 940.0 : 1240.0);
                double metal = 0.0;
                for (double ratio : { 1.0, 1.342, 1.618, 2.093, 2.667, 3.412 })
                    metal += std::tanh (2.2 * std::sin (t * juce::MathConstants<double>::twoPi * baseHz * ratio)) / 6.0;
                const double shimmer = (noise * 0.92 + metal * 0.58) * std::exp (-t * damping);
                const double ping = (role == 13 ? 0.35 * std::sin (t * juce::MathConstants<double>::twoPi * 3120.0) * std::exp (-t * 18.0) : 0.0);
                value = shimmer + ping;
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
