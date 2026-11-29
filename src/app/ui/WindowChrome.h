#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"

namespace dishsoap
{
    // A flat title-bar close button — a crisp drawn "×" glyph instead of the
    // default rounded TextButton, so in-app windows read clean and minimal. Dim
    // by default; lifts to the danger colour on hover. Shared by every floating
    // window (FloatingWindow, PluginWindow, …).
    class CloseGlyphButton : public juce::Button
    {
    public:
        CloseGlyphButton() : juce::Button ("Close")
        {
            setTitle ("Close window");
            setTooltip ("Close this window");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            namespace c = theme::colour;
            const bool enabled = isEnabled();
            highlighted = highlighted && enabled;
            down = down && enabled;
            if (! enabled)
                g.beginTransparencyLayer (0.38f);

            auto b = getLocalBounds().toFloat();

            if (highlighted || down)
            {
                g.setColour (c::rec.withAlpha (down ? 0.30f : 0.18f));
                g.fillRoundedRectangle (b.reduced (3.0f), 4.0f);
            }

            const float m = juce::jmin (b.getWidth(), b.getHeight()) * 0.30f;
            auto x = b.reduced (m);
            g.setColour (highlighted || down ? c::rec : c::dim);
            const float t = 1.6f;
            g.drawLine (x.getX(), x.getY(), x.getRight(), x.getBottom(), t);
            g.drawLine (x.getX(), x.getBottom(), x.getRight(), x.getY(), t);
            if (! enabled)
                g.endTransparencyLayer();

            if (enabled && hasKeyboardFocus (true))
            {
                g.setColour (c::focusRing);
                g.drawRoundedRectangle (b.reduced (2.0f), 4.0f, 2.0f);
            }
        }
    };

    // A flat title-bar "pop out / pop in" toggle — a small window outline with a
    // diagonal arrow. Lets a plugin editor detach into a real OS window (drag to a
    // second monitor) and re-dock back into the app frame.
    class PopOutGlyphButton : public juce::Button
    {
    public:
        PopOutGlyphButton() : juce::Button ("Detach")
        {
            setTitle ("Detach window");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            namespace c = theme::colour;
            const bool enabled = isEnabled();
            highlighted = highlighted && enabled;
            down = down && enabled;
            if (! enabled)
                g.beginTransparencyLayer (0.38f);

            auto b = getLocalBounds().toFloat();
            if (highlighted || down)
            {
                g.setColour (c::accent.withAlpha (down ? 0.30f : 0.18f));
                g.fillRoundedRectangle (b.reduced (3.0f), 4.0f);
            }

            const auto col = highlighted || down ? c::accent : c::dim;
            auto x = b.reduced (juce::jmin (b.getWidth(), b.getHeight()) * 0.30f);

            // Small window outline.
            g.setColour (col);
            g.drawRoundedRectangle (x.translated (1.0f, 1.0f).withWidth (x.getWidth() - 1.0f)
                                                             .withHeight (x.getHeight() - 1.0f), 1.5f, 1.3f);
            // Diagonal "out" arrow from the centre to the top-right.
            const float ax0 = x.getCentreX(), ay0 = x.getCentreY();
            const float ax1 = x.getRight() + 1.0f, ay1 = x.getY() - 1.0f;
            g.drawLine (ax0, ay0, ax1, ay1, 1.4f);
            juce::Path head;
            head.addTriangle (ax1, ay1, ax1 - 4.0f, ay1, ax1, ay1 + 4.0f);
            g.fillPath (head);
            if (! enabled)
                g.endTransparencyLayer();

            if (enabled && hasKeyboardFocus (true))
            {
                g.setColour (c::focusRing);
                g.drawRoundedRectangle (b.reduced (2.0f), 4.0f, 2.0f);
            }
        }
    };
}
