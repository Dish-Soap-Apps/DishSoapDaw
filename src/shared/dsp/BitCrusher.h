#pragma once

#include <cmath>
#include <algorithm>

namespace dishsoap::dsp
{
    // Two classic lo-fi degradations in one: bit-depth reduction (quantise the
    // amplitude to 2^bits levels) and sample-rate reduction (sample-and-hold
    // every `downsample` input samples). Per-channel state; audio-thread safe.
    struct BitCrusher
    {
        float bits       = 16.0f;   // 1..16 — fewer = grittier
        float downsample = 1.0f;    // 1 = none, N = hold for N samples

        void reset() noexcept { counter = 0; held = 0.0f; }

        float process (float x) noexcept
        {
            if (counter <= 0)
            {
                counter = std::max (1, (int) std::round (downsample));
                const float levels = std::pow (2.0f, std::clamp (bits, 1.0f, 24.0f));
                held = std::round (x * levels) / levels;   // quantise
            }
            --counter;
            return held;
        }

    private:
        int   counter = 0;
        float held    = 0.0f;
    };
}
