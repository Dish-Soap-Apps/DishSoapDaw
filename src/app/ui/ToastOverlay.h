#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "StatusBanner.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    // A short-lived message over the workspace: what just happened, or why
    // something could not. It takes the place of a permanent status bar, so the
    // window does not spend a row on a line that is empty most of the time.
    //
    // It never takes a click: whatever is underneath stays usable while it
    // shows. A new message replaces the one on screen and restarts the clock.
    class ToastOverlay : public juce::Component,
                         private juce::Timer
    {
    public:
        // Called when the toast appears or its text changes, so its owner can
        // give it bounds for the new width.
        std::function<void()> onNeedsLayout;

        ToastOverlay()
        {
            addAndMakeVisible (banner);
            setInterceptsMouseClicks (false, false);
            setVisible (false);
        }

        void show (const juce::String& text)
        {
            const auto trimmed = text.trim();
            if (trimmed.isEmpty())
            {
                dismiss();
                return;
            }

            // Not brought to the front: it belongs above the work surfaces but
            // under anything opened over them (popovers, floating panels).
            banner.setStatus (trimmed);
            setVisible (true);
            if (onNeedsLayout != nullptr)
                onNeedsLayout();
            repaint();

            // Long enough to read: a base, plus time for each extra character.
            const int extra = juce::jmax (0, trimmed.length() - 40);
            startTimer (juce::jlimit (minimumMs, maximumMs, minimumMs + extra * 45));
        }

        void dismiss()
        {
            stopTimer();
            setVisible (false);
        }

        bool isShowing() const noexcept     { return isVisible(); }
        juce::String text() const           { return banner.text(); }

        // The width that shows the whole message on one line.
        int preferredWidth() const
        {
            const auto width = juce::GlyphArrangement::getStringWidth (theme::type::caption(), banner.text());
            return (int) std::ceil (width) + textInsetLeft + textInsetRight;
        }

        static constexpr int height = theme::metrics::control;

        void paint (juce::Graphics& g) override
        {
            // The banner's own fill is translucent; over a busy mixer that
            // makes the text hard to read, so give it a solid ground.
            namespace c = theme::colour;
            const auto area = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (c::shadowMd.withMultipliedAlpha (0.6f));
            g.fillRoundedRectangle (area.translated (0.0f, 2.0f), theme::radius::md);
            g.setColour (c::surface2);
            g.fillRoundedRectangle (area, theme::radius::md);
        }

        void resized() override
        {
            banner.setBounds (getLocalBounds());
        }

    private:
        void timerCallback() override   { dismiss(); }

        static constexpr int minimumMs = 4000, maximumMs = 9000;
        // StatusBanner indents its text past the tone icon; the label adds its own border.
        static constexpr int textInsetLeft = 34, textInsetRight = 18;

        StatusBanner banner;
    };
}
