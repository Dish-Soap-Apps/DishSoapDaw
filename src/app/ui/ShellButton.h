#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "theme/Tokens.h"

namespace dishsoap
{
    // The plain button of the rebuilt shell: a quiet outlined control at
    // theme::metrics::control tall, with a 13 px label, an optional outline
    // icon, or both. It is a juce::TextButton underneath, so text, toggle state
    // and click handling work as everywhere else; only the drawing is its own,
    // which keeps its label the same size as the controls beside it whatever
    // height the look-and-feel would derive a font from.
    class ShellTextButton : public juce::TextButton
    {
    public:
        using juce::TextButton::TextButton;

        // normal: quiet and outlined. prominent: the one main action in a
        // group, filled with the accent. danger: something that removes work.
        enum class Style { normal, prominent, danger };
        void setStyle (Style newStyle)
        {
            style = newStyle;
            repaint();
        }

        // A 24 x 24 outline icon, drawn before the label (or alone).
        void setIcon (juce::Path newIcon)
        {
            icon = std::move (newIcon);
            repaint();
        }

        // Wide enough for the icon and the label with comfortable padding,
        // and never narrower than it is tall.
        int preferredWidth (int height = theme::metrics::control) const
        {
            return widthFor (getButtonText(), ! icon.isEmpty(), height);
        }

        // The same, for a label the button is not showing right now: a button
        // whose text changes in place is sized for its longest one.
        static int widthFor (const juce::String& text, bool withIcon = false,
                             int height = theme::metrics::control)
        {
            float width = 2.0f * padding;
            if (withIcon)
                width += iconSize;
            if (text.isNotEmpty())
                width += juce::GlyphArrangement::getStringWidth (font(), text)
                         + (withIcon ? iconGap : 0.0f);
            return juce::jmax (height, (int) std::ceil (width));
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            namespace c = theme::colour;
            const bool on = getToggleState();
            const float alpha = isEnabled() ? 1.0f : 0.4f;
            const auto area = getLocalBounds().toFloat().reduced (0.5f);

            const bool prominent = style == Style::prominent;
            g.setColour ((prominent ? ((over || down) && isEnabled() ? c::accent.brighter (0.10f) : c::accent)
                          : on ? c::accent.withAlpha (0.18f)
                          : (over || down) && isEnabled() ? c::surface3 : c::surface2)
                             .withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (area, theme::radius::md);
            if (! prominent)
            {
                g.setColour ((on ? c::accent.withAlpha (0.6f) : c::line).withMultipliedAlpha (alpha));
                g.drawRoundedRectangle (area, theme::radius::md, 1.0f);
            }

            if (hasKeyboardFocus (true))
            {
                g.setColour (c::focusRing);
                g.drawRoundedRectangle (area.reduced (1.0f), theme::radius::md, 2.0f);
            }

            const auto ink = (prominent ? c::accentInk
                              : style == Style::danger ? c::rec
                              : (on || over) ? c::text : c::dim).withMultipliedAlpha (alpha);
            const auto text = getButtonText();
            const float textWidth = text.isEmpty() ? 0.0f
                                  : juce::GlyphArrangement::getStringWidth (font(), text);
            const float contentWidth = (icon.isEmpty() ? 0.0f : iconSize)
                                     + ((icon.isEmpty() || text.isEmpty()) ? 0.0f : iconGap) + textWidth;
            float x = area.getCentreX() - contentWidth * 0.5f;

            if (! icon.isEmpty())
            {
                auto shape = icon;
                shape.applyTransform (juce::AffineTransform::scale (iconSize / 24.0f)
                                          .translated (x, area.getCentreY() - iconSize * 0.5f));
                g.setColour (on && style == Style::normal ? c::accent2.withMultipliedAlpha (alpha) : ink);
                g.strokePath (shape, juce::PathStrokeType (1.75f, juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
                x += iconSize + iconGap;
            }

            if (text.isNotEmpty())
            {
                g.setColour (ink);
                g.setFont (font());
                g.drawText (text, juce::Rectangle<float> (x, area.getY(), textWidth + 2.0f, area.getHeight()),
                            juce::Justification::centredLeft, false);
            }
        }

    private:
        static juce::Font font()   { return theme::type::ui (13.0f); }

        static constexpr float padding = 12.0f, iconSize = 18.0f, iconGap = 6.0f;
        juce::Path icon;
        Style style = Style::normal;
    };
}
