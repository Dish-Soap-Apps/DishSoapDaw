#pragma once

#include <juce_graphics/juce_graphics.h>

namespace dishsoap
{
    inline juce::Rectangle<int> fitFloatingPanel (juce::Rectangle<int> current,
                                                  juce::Point<int> preferredSize,
                                                  juce::Rectangle<int> host)
    {
        const int margin = juce::jmin (24, host.getWidth() / 4, host.getHeight() / 4);
        const auto available = host.reduced (margin);
        return current.withSize (juce::jmin (preferredSize.x, available.getWidth()),
                                 juce::jmin (preferredSize.y, available.getHeight()))
                      .constrainedWithin (available);
    }

    // Where a floating panel opens: centred in `area`, at its preferred size
    // or as much of it as fits inside the area's margin. MainComponent passes
    // the workspace below the transport and the shell row, as it does for
    // plug-in windows, so a panel never covers those bars or cuts through
    // their controls.
    inline juce::Rectangle<int> placeFloatingPanel (juce::Point<int> preferredSize,
                                                    juce::Rectangle<int> area)
    {
        return fitFloatingPanel (area, preferredSize, area).withCentre (area.getCentre());
    }
}
