#pragma once

#include <cmath>
#include <algorithm>

namespace dishsoap::dsp
{
    // Stateless waveshaping curves for distortion / saturation. Each maps an
    // input sample to [-1, 1]-ish; drive is applied by the caller BEFORE
    // shaping (more drive → harder into the curve → more harmonics).
    enum class ShaperType { soft = 0, hard = 1, fold = 2, sine = 3 };

    inline float shape (float x, ShaperType type) noexcept
    {
        switch (type)
        {
            case ShaperType::soft:                  // smooth tube-ish clip
                return std::tanh (x);

            case ShaperType::hard:                  // brittle digital clip
                return std::clamp (x, -1.0f, 1.0f);

            case ShaperType::fold:                  // wavefolder
            {
                float y = x;
                for (int i = 0; i < 8 && (y > 1.0f || y < -1.0f); ++i)
                {
                    if (y > 1.0f)  y =  2.0f - y;
                    if (y < -1.0f) y = -2.0f - y;
                }
                return y;
            }

            case ShaperType::sine:                  // sine-fold (smooth, rich)
                return std::sin (x * 1.5707963f);   // x in ~[-1,1] → quarter wave
        }
        return x;
    }

    // Transparent output protection: unity below the knee (~ -0.5 dBFS), tanh
    // rounding above. Opt-in at plugin outputs that can overshoot hard
    // (resonant synth voices, high-feedback paths) — stops digital overs
    // without colouring normal levels.
    inline float softLimit (float x) noexcept
    {
        constexpr float knee = 0.94f;   // ~ -0.5 dBFS
        const float a = std::abs (x);
        if (a <= knee)
            return x;
        const float over = (a - knee) / (1.0f - knee);
        const float lim  = knee + (1.0f - knee) * std::tanh (over);
        return x > 0.0f ? lim : -lim;
    }
}
