#pragma once

#include "DelayLine.h"
#include <algorithm>
#include <cmath>

namespace dishsoap::dsp
{
    // Lightweight, zero-allocation stereo BBD-style ensemble chorus for synth output stages.
    // Exact bit-identical pass-through when amount <= 1e-4 so legacy presets stay unchanged.
    class StereoChorus
    {
    public:
        void prepare (double sampleRate)
        {
            sr = std::max (8000.0, sampleRate);
            const int maxDelay = (int) std::ceil (sr * 0.04) + 8;
            lineL.prepare (maxDelay);
            lineR.prepare (maxDelay);
            lpAlpha = 1.0f - std::exp (-2.0f * 3.14159265358979323846f * 7500.0f / (float) sr);
            incA = 0.42 / sr;
            incB = 0.67 / sr;
            reset();
        }

        void reset() noexcept
        {
            lineL.reset();
            lineR.reset();
            phaseA = 0.0;
            phaseB = 0.25;
            lpL = lpR = 0.0f;
            wasActive = false;
        }

        void process (float& left, float& right, float amount) noexcept
        {
            const float amt = std::clamp (amount, 0.0f, 1.0f);
            if (amt <= 1.0e-4f)
            {
                if (wasActive)
                    reset();
                return;
            }
            wasActive = true;

            lineL.write (left);
            lineR.write (right);

            constexpr double twoPi = 6.28318530717958647692;
            const float modA = (float) std::sin (twoPi * phaseA);
            const float modB = (float) std::sin (twoPi * phaseB);
            phaseA += incA; if (phaseA >= 1.0) phaseA -= 1.0;
            phaseB += incB; if (phaseB >= 1.0) phaseB -= 1.0;

            const float ms = (float) (sr * 0.001);
            const float d1L = (10.5f + 3.0f * modA) * ms;
            const float d1R = (10.5f - 3.0f * modA) * ms;
            const float d2L = (17.2f - 3.6f * modB) * ms;
            const float d2R = (17.2f + 3.6f * modB) * ms;

            const float rawWetL = 0.5f * (lineL.readCubic (d1L) + lineR.readCubic (d2L));
            const float rawWetR = 0.5f * (lineR.readCubic (d1R) + lineL.readCubic (d2R));

            lpL += lpAlpha * (rawWetL - lpL);
            lpR += lpAlpha * (rawWetR - lpR);

            const float mix = amt * 0.58f;
            const float dry = 1.0f - mix * 0.35f;
            left  = left  * dry + lpL * mix;
            right = right * dry + lpR * mix;
        }

    private:
        DelayLine lineL, lineR;
        double sr = 48000.0;
        double phaseA = 0.0, phaseB = 0.25;
        double incA = 0.0, incB = 0.0;
        float lpAlpha = 0.5f, lpL = 0.0f, lpR = 0.0f;
        bool wasActive = false;
    };
}
