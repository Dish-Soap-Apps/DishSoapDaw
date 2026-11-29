#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"

namespace dishsoap
{
    enum class EmptyStateIcon { mixer, clips, notes, inspector, library };

    // Shared calm-state treatment for workspaces with nothing to show yet.
    // It deliberately paints no background, so it can sit over a studio bed,
    // a list viewport or a recessed inspector without becoming a modal card.
    inline void paintEmptyState (juce::Graphics& g, juce::Rectangle<int> bounds,
                                 EmptyStateIcon icon, const juce::String& title,
                                 const juce::String& guidance)
    {
        namespace c = theme::colour;
        if (bounds.getWidth() < 80 || bounds.getHeight() < 80)
            return;

        auto content = bounds.reduced (juce::jmin (24, bounds.getWidth() / 8), 12);
        const float centreY = (float) content.getCentreY() - 17.0f;
        auto badge = juce::Rectangle<float> (56.0f, 56.0f)
                         .withCentre ({ (float) content.getCentreX(), centreY - 28.0f });

        g.setColour (c::shadowSm);
        g.fillRoundedRectangle (badge.translated (0.0f, 2.0f), theme::radius::lg);
        g.setGradientFill ({ c::surface3.brighter (0.035f), badge.getX(), badge.getY(),
                             c::surface2, badge.getX(), badge.getBottom(), false });
        g.fillRoundedRectangle (badge, theme::radius::lg);
        g.setColour (c::line);
        g.drawRoundedRectangle (badge.reduced (0.5f), theme::radius::lg, 1.0f);

        auto glyph = badge.reduced (15.0f);
        g.setColour (c::accent2.withAlpha (0.78f));
        switch (icon)
        {
            case EmptyStateIcon::mixer:
                for (int i = 0; i < 3; ++i)
                {
                    const float x = glyph.getX() + 3.0f + (float) i * glyph.getWidth() * 0.38f;
                    g.drawVerticalLine ((int) x, glyph.getY(), glyph.getBottom());
                    const float y = glyph.getY() + (i == 0 ? 6.0f : i == 1 ? 14.0f : 9.0f);
                    g.fillRoundedRectangle (x - 4.0f, y, 8.0f, 4.0f, 2.0f);
                }
                break;
            case EmptyStateIcon::clips:
                for (int row = 0; row < 2; ++row)
                    for (int col = 0; col < 3; ++col)
                        g.drawRoundedRectangle (glyph.getX() + (float) col * 9.0f,
                                                glyph.getY() + (float) row * 12.0f,
                                                7.0f, 9.0f, 1.8f, 1.2f);
                break;
            case EmptyStateIcon::notes:
                g.fillEllipse (glyph.getX(), glyph.getBottom() - 8.0f, 9.0f, 7.0f);
                g.fillEllipse (glyph.getRight() - 9.0f, glyph.getBottom() - 12.0f, 9.0f, 7.0f);
                g.fillRect (glyph.getX() + 6.5f, glyph.getY() + 3.0f, 2.5f, glyph.getHeight() - 8.0f);
                g.fillRect (glyph.getRight() - 2.5f, glyph.getY(), 2.5f, glyph.getHeight() - 9.0f);
                g.fillRect (glyph.getX() + 7.0f, glyph.getY(), glyph.getWidth() - 7.0f, 3.5f);
                break;
            case EmptyStateIcon::inspector:
                g.drawRoundedRectangle (glyph, 2.0f, 1.4f);
                for (int i = 0; i < 3; ++i)
                {
                    const float y = glyph.getY() + 5.0f + (float) i * 7.0f;
                    g.drawLine (glyph.getX() + 4.0f, y, glyph.getRight() - 4.0f, y, 1.1f);
                    g.fillEllipse (glyph.getX() + 7.0f + (float) i * 4.0f, y - 2.0f, 4.0f, 4.0f);
                }
                break;
            case EmptyStateIcon::library:
                g.fillRoundedRectangle (glyph.withTrimmedTop (5.0f), 2.0f);
                g.fillRoundedRectangle (glyph.getX(), glyph.getY() + 2.0f,
                                        glyph.getWidth() * 0.46f, 7.0f, 1.5f);
                g.setColour (c::surface2);
                for (int i = 0; i < 5; ++i)
                {
                    const float h = 4.0f + (float) ((i * 7) % 9);
                    const float x = glyph.getX() + 5.0f + (float) i * 4.0f;
                    g.fillRoundedRectangle (x, glyph.getCentreY() - h * 0.5f + 4.0f,
                                            2.0f, h, 1.0f);
                }
                break;
        }

        const int titleY = juce::roundToInt (badge.getBottom() + 13.0f);
        g.setColour (c::text.withAlpha (0.88f));
        g.setFont (theme::type::heading());
        g.drawText (title, content.getX(), titleY, content.getWidth(), 22,
                    juce::Justification::centred);
        g.setColour (c::faint);
        g.setFont (theme::type::body());
        g.drawFittedText (guidance, content.getX(), titleY + 25, content.getWidth(), 38,
                          juce::Justification::centredTop, 2, 0.85f);
    }
}
