#pragma once

#include <cmath>

namespace dishsoap::dsp
{
    // A second-order IIR (biquad) filter — Transposed Direct Form II — with
    // RBJ "Audio EQ Cookbook" coefficient helpers. The workhorse behind tone
    // controls, cabinet emulation and the synth filter. One instance = one
    // channel; call a make…() to set the response, then process() per sample.
    struct Biquad
    {
        void reset() noexcept { z1 = z2 = 0.0f; }

        float process (float x) noexcept
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }

        void makeLowpass  (double sr, float freq, float q) noexcept { setRBJ (sr, freq, q, 0.0f, 0); }
        void makeHighpass (double sr, float freq, float q) noexcept { setRBJ (sr, freq, q, 0.0f, 1); }
        void makeBandpass (double sr, float freq, float q) noexcept { setRBJ (sr, freq, q, 0.0f, 5); } // 0 dB peak gain
        void makeNotch    (double sr, float freq, float q) noexcept { setRBJ (sr, freq, q, 0.0f, 7); }
        void makePeak     (double sr, float freq, float q, float gainDb) noexcept { setRBJ (sr, freq, q, gainDb, 2); }
        void makeLowShelf (double sr, float freq, float gainDb) noexcept { setRBJ (sr, freq, 0.707f, gainDb, 3); }
        void makeHighShelf(double sr, float freq, float gainDb) noexcept { setRBJ (sr, freq, 0.707f, gainDb, 4); }
        // 2nd-order allpass: flat magnitude, same phase rotation as an LR4
        // crossover at freq - used to phase-align multiband recombination.
        void makeAllpass  (double sr, float freq, float q) noexcept { setRBJ (sr, freq, q, 0.0f, 6); }

        // Linear magnitude |H(e^jw)| of the CURRENT coefficients at a frequency —
        // used to draw an EQ's response curve on the message thread.
        double magnitude (double freqHz, double sr) const noexcept
        {
            const double w    = 2.0 * 3.14159265358979 * freqHz / sr;
            const double cos1 = std::cos (w),       sin1 = std::sin (w);
            const double cos2 = std::cos (2.0 * w), sin2 = std::sin (2.0 * w);

            const double numRe = (double) b0 + (double) b1 * cos1 + (double) b2 * cos2;
            const double numIm = -((double) b1 * sin1 + (double) b2 * sin2);
            const double denRe = 1.0 + (double) a1 * cos1 + (double) a2 * cos2;
            const double denIm = -((double) a1 * sin1 + (double) a2 * sin2);

            const double den = denRe * denRe + denIm * denIm;
            return den > 0.0 ? std::sqrt ((numRe * numRe + numIm * numIm) / den) : 1.0;
        }

    private:
        // kind: 0 LP, 1 HP, 2 peak, 3 low shelf, 4 high shelf,
        //       5 bandpass, 6 allpass, 7 notch
        void setRBJ (double sr, float freq, float q, float gainDb, int kind) noexcept
        {
            const float w0    = 2.0f * 3.14159265358979f * freq / (float) sr;
            const float cosw  = std::cos (w0);
            const float sinw  = std::sin (w0);
            const float alpha = sinw / (2.0f * q);
            const float A     = std::pow (10.0f, gainDb / 40.0f);

            float nb0 = 1, nb1 = 0, nb2 = 0, na0 = 1, na1 = 0, na2 = 0;

            switch (kind)
            {
                case 0: // lowpass
                    nb0 = (1 - cosw) * 0.5f; nb1 = 1 - cosw; nb2 = nb0;
                    na0 = 1 + alpha; na1 = -2 * cosw; na2 = 1 - alpha; break;
                case 1: // highpass
                    nb0 = (1 + cosw) * 0.5f; nb1 = -(1 + cosw); nb2 = nb0;
                    na0 = 1 + alpha; na1 = -2 * cosw; na2 = 1 - alpha; break;
                case 2: // peak
                    nb0 = 1 + alpha * A; nb1 = -2 * cosw; nb2 = 1 - alpha * A;
                    na0 = 1 + alpha / A; na1 = -2 * cosw; na2 = 1 - alpha / A; break;
                case 3: // low shelf
                {
                    const float s = 2.0f * std::sqrt (A) * alpha;
                    nb0 = A * ((A + 1) - (A - 1) * cosw + s);
                    nb1 = 2 * A * ((A - 1) - (A + 1) * cosw);
                    nb2 = A * ((A + 1) - (A - 1) * cosw - s);
                    na0 = (A + 1) + (A - 1) * cosw + s;
                    na1 = -2 * ((A - 1) + (A + 1) * cosw);
                    na2 = (A + 1) + (A - 1) * cosw - s; break;
                }
                case 4: // high shelf
                {
                    const float s = 2.0f * std::sqrt (A) * alpha;
                    nb0 = A * ((A + 1) + (A - 1) * cosw + s);
                    nb1 = -2 * A * ((A - 1) + (A + 1) * cosw);
                    nb2 = A * ((A + 1) + (A - 1) * cosw - s);
                    na0 = (A + 1) - (A - 1) * cosw + s;
                    na1 = 2 * ((A - 1) - (A + 1) * cosw);
                    na2 = (A + 1) - (A - 1) * cosw - s; break;
                }
                case 5: // bandpass (constant 0 dB peak gain)
                    nb0 = alpha; nb1 = 0; nb2 = -alpha;
                    na0 = 1 + alpha; na1 = -2 * cosw; na2 = 1 - alpha; break;
                case 6: // allpass (RBJ)
                    nb0 = 1 - alpha; nb1 = -2 * cosw; nb2 = 1 + alpha;
                    na0 = 1 + alpha; na1 = -2 * cosw; na2 = 1 - alpha; break;
                case 7: // notch
                    nb0 = 1; nb1 = -2 * cosw; nb2 = 1;
                    na0 = 1 + alpha; na1 = -2 * cosw; na2 = 1 - alpha; break;
            }

            b0 = nb0 / na0; b1 = nb1 / na0; b2 = nb2 / na0;
            a1 = na1 / na0; a2 = na2 / na0;
        }

        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        float z1 = 0, z2 = 0;
    };
}
