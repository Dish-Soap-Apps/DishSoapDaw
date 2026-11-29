#pragma once

#include <cmath>
#include <algorithm>

namespace dishsoap::dsp
{
    // Pan law: how much a centred signal is attenuated on each side.
    //
    // Which one is "right" depends on how the material will be heard. Constant
    // power (-3 dB) keeps a centred source at a steady LOUDNESS as it sweeps,
    // which is what you want when the two sides stay separate (headphones, a
    // wide stereo field). Linear (-6 dB) keeps the SUM steady instead, which is
    // what you want if the mix may be folded to mono. -4.5 dB is the usual
    // compromise, and 0 dB applies no centre attenuation at all (a centred
    // source is +6 dB louder in the sum, so it is only for material that was
    // already gain-staged for it).
    enum class PanLaw { zeroDb = 0, minus3 = 1, minus45 = 2, minus6 = 3 };

    // `pan` is -1 (hard left) .. 0 (centre) .. +1 (hard right).
    // Writes the per-side gains. Every law is symmetric and reaches 1.0 at its
    // own hard side, so only the centre attenuation differs.
    inline void panGains (float pan, PanLaw law, float& leftOut, float& rightOut) noexcept
    {
        const float p = std::clamp ((pan + 1.0f) * 0.5f, 0.0f, 1.0f);   // 0..1
        constexpr float halfPi = 1.57079632679489661923f;

        const float linL = 1.0f - p, linR = p;                 // -6 dB centre
        const float powL = std::cos (p * halfPi);              // -3 dB centre
        const float powR = std::sin (p * halfPi);

        switch (law)
        {
            case PanLaw::zeroDb:
                // No centre dip: both sides stay at unity until you pass centre.
                leftOut  = std::min (1.0f, 2.0f * linL);
                rightOut = std::min (1.0f, 2.0f * linR);
                break;

            case PanLaw::minus6:
                leftOut  = linL;
                rightOut = linR;
                break;

            case PanLaw::minus45:
                // Geometric mean of the two - the standard way to land halfway
                // between them (centre = sqrt(0.5 * 0.7071) ~= 0.595 ~= -4.5 dB).
                leftOut  = std::sqrt (linL * powL);
                rightOut = std::sqrt (linR * powR);
                break;

            case PanLaw::minus3:
            default:
                leftOut  = powL;
                rightOut = powR;
                break;
        }
    }
}
