#pragma once

#include <algorithm>
#include <cstdint>

namespace dishsoap::dsp::stepseq
{
    // Stable across runs and platforms: a probability step should make the
    // same decision every time the same pattern cycle is rendered or bounced.
    inline std::uint32_t hash (std::uint32_t x) noexcept
    {
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        x ^= x >> 16;
        return x;
    }

    inline bool fires (int probabilityPercent, std::int64_t cycle,
                       int pattern, int lane, int step) noexcept
    {
        const int probability = std::clamp (probabilityPercent, 0, 100);
        if (probability <= 0) return false;
        if (probability >= 100) return true;

        std::uint32_t seed = (std::uint32_t) cycle;
        seed ^= (std::uint32_t) (cycle >> 32) * 0x9e3779b9u;
        seed ^= (std::uint32_t) pattern * 0x85ebca6bu;
        seed ^= (std::uint32_t) lane * 0xc2b2ae35u;
        seed ^= (std::uint32_t) step * 0x27d4eb2fu;
        return hash (seed) % 100u < (std::uint32_t) probability;
    }

    inline double eventQuarter (double nominalQuarter, double stepLength,
                                int nudgePercent, int ratchetIndex,
                                int ratchetCount) noexcept
    {
        const int count = std::clamp (ratchetCount, 1, 8);
        const int index = std::clamp (ratchetIndex, 0, count - 1);
        const double nudge = (double) std::clamp (nudgePercent, -50, 50) * 0.01;
        return nominalQuarter + nudge * stepLength
             + (double) index * stepLength / (double) count;
    }
}
