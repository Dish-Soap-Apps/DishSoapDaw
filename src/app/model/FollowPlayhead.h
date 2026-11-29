#pragma once

#include <juce_core/juce_core.h>

namespace dishsoap::follow_playhead
{
    enum class Mode
    {
        off,
        page,
        continuous
    };

    inline juce::String name (Mode mode)
    {
        switch (mode)
        {
            case Mode::off:        return "Off";
            case Mode::page:       return "Page";
            case Mode::continuous: return "Continuous";
        }
        return {};
    }

    // Pure view transform shared by the UI and focused tests. Continuous keeps
    // the playhead at 35% of the lane width, leaving more music visible ahead;
    // Page waits for an edge before moving a whole screen with an eighth-screen
    // lead-in.
    inline double nextViewStart (Mode mode, double playheadSeconds,
                                 double currentStart, double visibleSeconds,
                                 bool temporarilySuspended = false) noexcept
    {
        currentStart = juce::jmax (0.0, currentStart);
        visibleSeconds = juce::jmax (0.001, visibleSeconds);
        if (mode == Mode::off || temporarilySuspended)
            return currentStart;

        if (mode == Mode::continuous)
            return juce::jmax (0.0, playheadSeconds - visibleSeconds * 0.35);

        const double rightGuard = currentStart + visibleSeconds * 0.95;
        if (playheadSeconds < currentStart || playheadSeconds > rightGuard)
            return juce::jmax (0.0, playheadSeconds - visibleSeconds * 0.125);
        return currentStart;
    }
}
