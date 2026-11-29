#pragma once

#include <cmath>
#include <algorithm>

namespace dishsoap::dsp
{
    // A topology-preserving (TPT) state-variable filter — Zavalishin's design.
    // Stable when the cutoff is modulated fast (synth filter envelopes), and
    // gives a resonant lowpass that approaches self-oscillation. setParams()
    // per sample is cheap enough for per-sample cutoff modulation.
    class StateVariableFilter
    {
    public:
        void setSampleRate (double sr) noexcept { sampleRate = sr; }
        void reset() noexcept { ic1 = ic2 = 0.0f; }

        // cutoff in Hz; resonance 0..1 (→ damping; near 1 self-oscillates).
        void setParams (float cutoffHz, float resonance) noexcept
        {
            cutoffHz = std::clamp (cutoffHz, 20.0f, (float) (sampleRate * 0.49));
            const float g = std::tan (3.14159265359f * cutoffHz / (float) sampleRate);
            k = 2.0f - 1.98f * std::clamp (resonance, 0.0f, 1.0f);   // 2 → 0.02
            a1 = 1.0f / (1.0f + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
        }

        float processLowpass (float x) noexcept
        {
            const float v3 = x - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            return v2;   // lowpass output
        }

        // Multimode: type 0 = lowpass, 1 = highpass, 2 = bandpass.
        float process (float x, int type) noexcept
        {
            const float v3 = x - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            return type == 1 ? (x - k * v1 - v2)   // highpass
                 : type == 2 ? v1                  // bandpass
                             : v2;                 // lowpass
        }

    private:
        double sampleRate = 44100.0;
        float a1 = 0, a2 = 0, a3 = 0, k = 1.0f;
        float ic1 = 0, ic2 = 0;
    };
}
