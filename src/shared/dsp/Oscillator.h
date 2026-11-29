#pragma once

#include <cmath>

namespace dishsoap::dsp
{
    // A band-limited oscillator. Saw and square use PolyBLEP to round off the
    // discontinuities that would otherwise alias; triangle and sine are naive
    // (their spectra fall off fast enough not to need it). One per synth voice.
    //
    // Low and middle notes use the two-point correction the synths were
    // voiced with. It leaves aliases about 45 dB down in the top two octaves,
    // so from about 500 Hz the oscillator moves over to a four-point
    // (cubic B-spline) correction, complete by about 1.4 kHz, which puts them
    // 20 dB or more lower at the cost of slightly softer top harmonics on
    // those high notes only.
    class Oscillator
    {
    public:
        enum class Wave { saw = 0, square = 1, triangle = 2, sine = 3 };

        void setSampleRate (double sr) noexcept { sampleRate = sr; }
        void setFrequency (float hz) noexcept   { inc = hz / (float) sampleRate; }
        void reset() noexcept                   { phase = 0.0f; }

        float next (Wave wave) noexcept
        {
            const float t = phase;
            float value = 0.0f;

            switch (wave)
            {
                case Wave::sine:
                    value = std::sin (t * 6.28318530718f);
                    break;

                case Wave::saw:
                    value = 2.0f * t - 1.0f;
                    value -= polyBlep (t);
                    break;

                case Wave::square:
                    value = t < 0.5f ? 1.0f : -1.0f;
                    value += polyBlep (t);
                    value -= polyBlep (std::fmod (t + 0.5f, 1.0f));
                    break;

                case Wave::triangle:
                    value = 4.0f * std::abs (t - 0.5f) - 1.0f;
                    break;
            }

            phase += inc;
            if (phase >= 1.0f) phase -= 1.0f;
            return value;
        }

    private:
        // The correction for a step of 2 at the wrap point: zero away from it.
        float polyBlep (float t) const noexcept
        {
            constexpr float blendFrom = 0.010f, blendTo = 0.030f, fourPointLimit = 0.24f;
            if (inc <= blendFrom || inc >= fourPointLimit)
                return polyBlep2 (t);
            const float four = polyBlep4 (t);
            if (inc >= blendTo)
                return four;
            const float two = polyBlep2 (t);
            return two + (inc - blendFrom) / (blendTo - blendFrom) * (four - two);
        }

        // Two-point: one sample either side of the wrap.
        float polyBlep2 (float t) const noexcept
        {
            const float dt = inc;
            if (t < dt)        { const float x = t / dt;       return x + x - x * x - 1.0f; }
            if (t > 1.0f - dt) { const float x = (t - 1.0f) / dt; return x * x + x + x + 1.0f; }
            return 0.0f;
        }

        // Four-point: two samples either side. The residual of the integrated
        // cubic B-spline against an ideal step, doubled for a step of 2.
        float polyBlep4 (float t) const noexcept
        {
            const float dt = inc;
            float tau;                                   // samples from the wrap, -2 to 2
            if (t < 2.0f * dt)             tau = t / dt;
            else if (t > 1.0f - 2.0f * dt) tau = (t - 1.0f) / dt;
            else                           return 0.0f;

            float residual;
            if (tau < -1.0f)      { const float d = tau + 2.0f; residual = d * d * d * d / 24.0f; }
            else if (tau < 0.0f)  { const float d = tau + 1.0f; residual = 1.0f / 24.0f + d / 6.0f + d * d / 4.0f + d * d * d / 6.0f - d * d * d * d / 8.0f; }
            else if (tau < 1.0f)  { const float d = tau;        residual = -0.5f + 2.0f * d / 3.0f - d * d * d / 3.0f + d * d * d * d / 8.0f; }
            else                  { const float d = tau - 1.0f; residual = -1.0f / 24.0f + d / 6.0f - d * d / 4.0f + d * d * d / 6.0f - d * d * d * d / 24.0f; }
            return 2.0f * residual;
        }

        double sampleRate = 44100.0;
        float phase = 0.0f, inc = 0.0f;
    };
}
