#pragma once

#include <juce_core/juce_core.h>

namespace dishsoap
{
    inline juce::String waveEditorAccessibilityText (bool hasSample,
                                                      double cursor01,
                                                      double start01,
                                                      double end01,
                                                      bool hasSelection,
                                                      double selectionStart01,
                                                      double selectionEnd01,
                                                      int warpMarkerCount)
    {
        if (! hasSample)
            return "No sample loaded";

        const auto percent = [] (double value)
        {
            const auto clamped = juce::jlimit (0.0, 1.0, value);
            return juce::String ((int) (clamped * 100.0 + 0.5)) + " percent";
        };

        juce::String text = "Cursor " + percent (cursor01)
                          + ", start " + percent (start01)
                          + ", end " + percent (end01);

        if (hasSelection)
            text << ", selection " << percent (selectionStart01)
                 << " to " << percent (selectionEnd01);
        else
            text << ", no selection";

        if (warpMarkerCount > 0)
            text << ", " << warpMarkerCount << " warp "
                 << (warpMarkerCount == 1 ? "marker" : "markers");

        return text;
    }
}
