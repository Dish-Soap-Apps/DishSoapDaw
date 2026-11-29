#pragma once

#include <algorithm>

namespace dishsoap
{
    // Pure layout policy for the shared Arrange/Mix sidebar. Keeping these
    // decisions outside MainComponent makes saved-workspace startup behavior
    // testable without constructing an audio device or a desktop window.
    struct SidebarLayout
    {
        static bool belongsToView (int viewIndex)
        {
            return viewIndex == 0 || viewIndex == 1; // Arrange or Mix
        }

        static bool inspectorVisible (int viewIndex, bool open, bool distractionFree)
        {
            return belongsToView (viewIndex) && open && ! distractionFree;
        }

        static bool soundsVisible (int viewIndex, bool devicesOpen, bool distractionFree)
        {
            return belongsToView (viewIndex) && ! devicesOpen && ! distractionFree;
        }

        static int preferredColumnWidth (int browserWidth, bool inspectorOpen,
                                         int inspectorWidth)
        {
            if (browserWidth > 0)
                return browserWidth;

            // A collapsed Sounds browser must not collapse an explicitly-open
            // Devices inspector with it. The inspector's saved width is the
            // restore fallback for this otherwise contradictory legacy state.
            return inspectorOpen ? std::max (180, inspectorWidth) : 0;
        }

        static int responsiveColumnWidth (int availableWidth, int browserWidth,
                                          bool inspectorOpen, int inspectorWidth)
        {
            const int preferred = preferredColumnWidth (browserWidth, inspectorOpen,
                                                        inspectorWidth);
            if (preferred <= 0)
                return 0;

            const int maximum = std::max (160, availableWidth - 340);
            return std::clamp (preferred, 160, maximum);
        }

        static bool canAnimateFirstShow (int width, int height)
        {
            return width > 0 && height > 0;
        }
    };
}
