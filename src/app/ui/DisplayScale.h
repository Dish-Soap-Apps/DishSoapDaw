#pragma once

#include <juce_core/juce_core.h>
#include <cmath>

namespace dishsoap
{
    inline double nativeBackingScale (double combinedDisplayScale,
                                      double interfaceScale) noexcept
    {
        const auto ui = interfaceScale > 0.0 ? interfaceScale : 1.0;
        return juce::jlimit (0.5, 8.0, combinedDisplayScale / ui);
    }

    inline juce::String displayScaleSummary (double backingScale,
                                              int physicalWidth,
                                              int physicalHeight)
    {
        const auto rounded = std::round (backingScale * 10.0) / 10.0;
        const auto kind = rounded >= 1.5 ? juce::String ("HiDPI")
                                         : juce::String ("Standard DPI");
        return "Automatic - " + kind + " " + juce::String (rounded, 1) + "x - "
             + juce::String (juce::jmax (0, physicalWidth)) + " x "
             + juce::String (juce::jmax (0, physicalHeight)) + " physical px";
    }
}
