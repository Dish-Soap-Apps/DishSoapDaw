#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"

namespace dishsoap
{
    class StatusBanner : public juce::Component
    {
    public:
        enum class Tone { neutral, info, success, warning, error, busy };

        StatusBanner()
        {
            addAndMakeVisible (message);
            message.setFont (theme::type::caption());
            message.setJustificationType (juce::Justification::centredLeft);
            message.setInterceptsMouseClicks (false, false);
            setInterceptsMouseClicks (false, false);
        }

        void setStatus (const juce::String& text, Tone newTone = Tone::neutral)
        {
            tone = newTone;
            message.setText (text, juce::dontSendNotification);
            setTitle (toneName() + ": " + text);
            setDescription (text);
            applyColours();
        }

        juce::String text() const { return message.getText(); }
        Tone currentTone() const { return tone; }

        void lookAndFeelChanged() override { applyColours(); }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            auto r = getLocalBounds().toFloat().reduced (0.5f);
            const auto colour = toneColour();

            // Scale the shadow token's own alpha: withAlpha would replace it,
            // and the light fill above is too translucent to hide a dark slab.
            g.setColour (c::shadowSm.withMultipliedAlpha (0.72f));
            g.fillRoundedRectangle (r.translated (0.0f, 1.0f), theme::radius::sm);
            g.setColour ((tone == Tone::neutral ? c::surface2 : colour).withAlpha (
                tone == Tone::neutral ? 0.72f : 0.105f));
            g.fillRoundedRectangle (r, theme::radius::sm);
            g.setColour ((tone == Tone::neutral ? c::line : colour).withAlpha (0.58f));
            g.drawRoundedRectangle (r, theme::radius::sm, 1.0f);
            g.setColour (colour.withAlpha (tone == Tone::neutral ? 0.55f : 0.92f));
            g.fillRoundedRectangle (r.getX(), r.getY() + 3.0f, 2.5f,
                                    juce::jmax (0.0f, r.getHeight() - 6.0f), 1.25f);

            auto icon = juce::Rectangle<float> (12.0f, 12.0f)
                            .withCentre ({ r.getX() + 12.0f, r.getCentreY() });
            g.setColour (colour.withAlpha (0.92f));
            if (tone == Tone::success)
            {
                juce::Path check;
                check.startNewSubPath (icon.getX() + 1.5f, icon.getCentreY());
                check.lineTo (icon.getX() + 4.7f, icon.getBottom() - 2.0f);
                check.lineTo (icon.getRight() - 1.0f, icon.getY() + 2.0f);
                g.strokePath (check, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }
            else
            {
                g.drawEllipse (icon, 1.2f);
                g.setFont (theme::type::ui (8.5f, true));
                const auto glyph = tone == Tone::error || tone == Tone::warning ? "!"
                                 : tone == Tone::busy ? juce::String::fromUTF8 ("\xE2\x80\xA6") : "i";
                g.drawText (glyph, icon, juce::Justification::centred);
            }
        }

        void resized() override
        {
            message.setBounds (getLocalBounds().withTrimmedLeft (24).reduced (4, 0));
        }

    private:
        juce::Colour toneColour() const
        {
            namespace c = theme::colour;
            switch (tone)
            {
                case Tone::success: return c::good;
                case Tone::warning: return c::warning;
                case Tone::error:   return c::rec;
                case Tone::busy:    return c::accent2;
                case Tone::info:    return c::accent2;
                case Tone::neutral: return c::dim;
            }
            return c::dim;
        }

        juce::String toneName() const
        {
            switch (tone)
            {
                case Tone::success: return "Success";
                case Tone::warning: return "Warning";
                case Tone::error:   return "Error";
                case Tone::busy:    return "In progress";
                case Tone::info:    return "Information";
                case Tone::neutral: return "Status";
            }
            return "Status";
        }

        void applyColours()
        {
            message.setColour (juce::Label::textColourId,
                               tone == Tone::neutral ? theme::colour::dim
                                                     : theme::colour::text.withAlpha (0.90f));
            repaint();
        }

        Tone tone = Tone::neutral;
        juce::Label message;
    };
}
