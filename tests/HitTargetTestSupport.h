#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

#include "ui/theme/Metrics.h"

// Finds the controls a person presses or drags that are smaller than the
// minimum target size (theme::metrics::control, 36 px at 100% scale).
//
// It walks real child components only. Views that paint their own controls and
// hit-test with rectangle arithmetic (the timeline, piano roll, drum grid and
// Dumpster grid) are covered by tests on their layout helpers instead.
namespace hit_target_test
{
    struct SmallTarget
    {
        juce::String what;      // title, name or button text: whichever identifies it
        int width = 0, height = 0;
    };

    inline bool isPressable (const juce::Component& component)
    {
        return dynamic_cast<const juce::Button*> (&component) != nullptr
            || dynamic_cast<const juce::Slider*> (&component) != nullptr
            || dynamic_cast<const juce::ComboBox*> (&component) != nullptr;
    }

    inline juce::String describe (const juce::Component& component)
    {
        if (component.getTitle().isNotEmpty())  return component.getTitle();
        if (component.getName().isNotEmpty())   return component.getName();
        if (auto* button = dynamic_cast<const juce::Button*> (&component))
            if (button->getButtonText().isNotEmpty())
                return button->getButtonText();
        return "(unnamed)";
    }

    // Every showing pressable control under `root` whose width or height is
    // below `minimum`. A control inside another pressable control (a combo
    // box's own arrow button, say) is not counted separately.
    inline void collectSmallTargets (const juce::Component& root, std::vector<SmallTarget>& found,
                                     int minimum = dishsoap::theme::metrics::control)
    {
        for (auto* child : root.getChildren())
        {
            if (! child->isVisible() || child->getBounds().isEmpty())
                continue;

            if (isPressable (*child))
            {
                if (child->getWidth() < minimum || child->getHeight() < minimum)
                    found.push_back ({ describe (*child), child->getWidth(), child->getHeight() });
                continue;
            }

            collectSmallTargets (*child, found, minimum);
        }
    }

    inline juce::String summarise (const std::vector<SmallTarget>& found)
    {
        juce::StringArray lines;
        for (const auto& target : found)
            lines.add (target.what + " " + juce::String (target.width) + "x" + juce::String (target.height));
        return lines.joinIntoString (", ");
    }
}
