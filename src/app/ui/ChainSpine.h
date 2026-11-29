#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <vector>

// The Devices panel's signal-flow spine is a thin vertical line down the
// middle of the chain, behind its cards. Section headings are transparent, so
// a heading long enough to reach the middle ("Instrument · one per track") had
// the line drawn through its text, and it showed through a disabled, see-through
// "+ Instrument" button too. These helpers break the line around such areas.
namespace dishsoap::chain_spine
{
    // Where a label draws its text, in its parent's coordinates: the label's
    // own font, border and justification, as LookAndFeel_V2::drawLabel uses.
    inline juce::Rectangle<float> labelTextBounds (juce::Label& label)
    {
        auto& lookAndFeel = label.getLookAndFeel();
        const auto font = lookAndFeel.getLabelFont (label);
        const auto area = lookAndFeel.getLabelBorderSize (label)
                              .subtractedFrom (label.getBounds()).toFloat();
        const float width = std::min (area.getWidth(),
                                      juce::GlyphArrangement::getStringWidth (font, label.getText()));
        const float height = std::min (area.getHeight(), font.getHeight());

        const auto justification = label.getJustificationType();
        float x = area.getX(), y = area.getY();
        if (justification.testFlags (juce::Justification::horizontallyCentred))
            x += (area.getWidth() - width) * 0.5f;
        else if (justification.testFlags (juce::Justification::right))
            x = area.getRight() - width;
        if (justification.testFlags (juce::Justification::verticallyCentred))
            y += (area.getHeight() - height) * 0.5f;
        else if (justification.testFlags (juce::Justification::bottom))
            y = area.getBottom() - height;
        return { x, y, width, height };
    }

    // The pieces of a vertical line at x (halfWidth either side) running down
    // `span`, broken wherever it would cross one of the `keepClear` areas.
    inline std::vector<juce::Range<float>> segments (juce::Range<float> span, float x, float halfWidth,
                                                     std::vector<juce::Rectangle<float>> keepClear)
    {
        std::sort (keepClear.begin(), keepClear.end(),
                   [] (const auto& a, const auto& b) { return a.getY() < b.getY(); });

        std::vector<juce::Range<float>> pieces;
        float top = span.getStart();
        for (const auto& clear : keepClear)
        {
            if (clear.isEmpty() || clear.getRight() <= x - halfWidth || clear.getX() >= x + halfWidth)
                continue;   // the area ends short of the line
            if (clear.getY() > top)
                pieces.push_back ({ top, std::min (clear.getY(), span.getEnd()) });
            top = std::max (top, clear.getBottom());
        }
        if (top < span.getEnd())
            pieces.push_back ({ top, span.getEnd() });
        return pieces;
    }
}
