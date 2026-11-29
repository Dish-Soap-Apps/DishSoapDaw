#pragma once

namespace dishsoap
{
    struct ShellDensity
    {
        int mixerStripWidth;
        float timelineScale;
        int automationLaneHeight;
        int takeLaneHeight;
    };

    // One workspace, one density. These are the comfortable values the shell
    // has always used by default: legible targets that a beginner can hit and a
    // professional does not have to fight. Density is a matter of taste and of
    // window size, not a gate on which features exist, so anyone who wants more
    // on screen resizes panels and track heights rather than switching modes.
    inline constexpr ShellDensity shellDensity() noexcept
    {
        return ShellDensity { 116, 1.0f, 52, 36 };
    }
}
