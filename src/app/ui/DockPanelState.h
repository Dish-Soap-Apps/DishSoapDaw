#pragma once

#include <array>

namespace dishsoap
{
    // Mixer, MIDI editor and Dumpster. Every panel is available to everyone —
    // there is no workspace mode gating which of them exist.
    inline bool dockPanelIsAvailable (int index)
    {
        return index >= 0 && index < 3;
    }

    // Prefer the requested panel, then pick the first available panel still in
    // the dock. -1 means every available panel is detached.
    inline int chooseDockedPanel (const std::array<bool, 3>& detached, int preferred)
    {
        if (dockPanelIsAvailable (preferred) && ! detached[(size_t) preferred])
            return preferred;

        for (int i = 0; i < 3; ++i)
            if (dockPanelIsAvailable (i) && ! detached[(size_t) i])
                return i;
        return -1;
    }
}
