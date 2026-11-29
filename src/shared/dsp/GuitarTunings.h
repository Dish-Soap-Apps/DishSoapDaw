#pragma once

#include <algorithm>
#include <array>

namespace dishsoap::dsp
{
    // The first four choices retain their original host parameter and normalized mapping.
    // Low tunings live in an appended override parameter; the editor presents one menu.
    inline constexpr std::array<std::array<int, 6>, 8> guitarTunings {{
        { 40, 45, 50, 55, 59, 64 }, // Standard
        { 38, 45, 50, 55, 59, 64 }, // Drop D
        { 39, 44, 49, 54, 58, 63 }, // Half step down
        { 38, 43, 48, 53, 57, 62 }, // D standard
        { 36, 43, 48, 53, 57, 62 }, // Drop C
        { 35, 42, 47, 52, 56, 61 }, // Drop B
        { 35, 40, 45, 50, 54, 59 }, // Baritone B standard
        { 33, 40, 45, 50, 54, 59 }  // Baritone Drop A
    }};

    inline constexpr std::array<const char*, 8> guitarTuningNames {{
        "Standard", "Drop D", "Half Step Down", "D Standard",
        "Drop C", "Drop B", "Baritone B", "Drop A"
    }};

    inline int guitarTuningIndex (int original, int lowOverride) noexcept
    {
        return lowOverride > 0 ? 3 + std::clamp (lowOverride, 1, 4)
                               : std::clamp (original, 0, 3);
    }
}
