#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include "theme/DishSoapLookAndFeel.h"

namespace dishsoap::text_fit
{
    // The width a text button needs: at least designWidth, and more when its
    // label - or the widest label it will show - needs it at the button's own
    // look-and-feel font and side insets. Fixed widths had the look-and-feel
    // squeeze labels sideways or cut them to "...".
    inline int buttonWidth (juce::TextButton& button, int height, int designWidth = 0,
                            const juce::String& widestLabel = {})
    {
        auto& lookAndFeel = button.getLookAndFeel();
        int width = lookAndFeel.getTextButtonWidthToFitText (button, height);
        if (widestLabel.isNotEmpty())
        {
            const auto font = lookAndFeel.getTextButtonFont (button, height);
            width += juce::jmax (0, (int) std::ceil (
                juce::GlyphArrangement::getStringWidth (font, widestLabel)
                - juce::GlyphArrangement::getStringWidth (font, button.getButtonText())));
        }
        return juce::jmax (designWidth, width);
    }

    // Whichever label is widest at the button's font: the widestLabel to pass
    // buttonWidth for a button whose text changes.
    inline juce::String widestLabel (juce::TextButton& button, int height,
                                     std::initializer_list<juce::String> labels)
    {
        const auto font = button.getLookAndFeel().getTextButtonFont (button, height);
        juce::String widest;
        for (const auto& label : labels)
            if (juce::GlyphArrangement::getStringWidth (font, label)
                > juce::GlyphArrangement::getStringWidth (font, widest))
                widest = label;
        return widest;
    }

    // The width a combo box needs to show any of its items (and its
    // nothing-selected text) whole, at least designWidth.
    inline int comboBoxWidth (const juce::ComboBox& box, int height, int designWidth = 0)
    {
        int width = designWidth;
        auto consider = [&] (const juce::String& text)
        {
            if (text.isNotEmpty())
                width = juce::jmax (width, DishSoapLookAndFeel::comboBoxWidthToFitText (text, height));
        };
        consider (box.getTextWhenNothingSelected());
        for (int i = 0; i < box.getNumItems(); ++i)
            consider (box.getItemText (i));
        return width;
    }
}
