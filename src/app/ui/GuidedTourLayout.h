#pragma once

#include <juce_graphics/juce_graphics.h>

namespace dishsoap
{
    // Place a coach-mark card close to its subject without letting it escape
    // the app window.  Keeping this geometry pure makes the awkward small-
    // window cases testable without constructing a desktop UI.
    inline juce::Rectangle<int> guidedTourCardBounds (juce::Rectangle<int> viewport,
                                                       juce::Rectangle<int> target,
                                                       int preferredWidth = 400,
                                                       int preferredHeight = 214)
    {
        // Components are laid out once at 0x0 during construction. Returning an
        // empty card avoids inverted clamp bounds until a real viewport exists.
        if (viewport.isEmpty())
            return {};

        constexpr int margin = 16;
        constexpr int gap = 14;

        auto safe = viewport.reduced (juce::jmin (margin, viewport.getWidth() / 4),
                                      juce::jmin (margin, viewport.getHeight() / 4));
        const int width  = juce::jmax (1, juce::jmin (preferredWidth,  safe.getWidth()));
        const int height = juce::jmax (1, juce::jmin (preferredHeight, safe.getHeight()));

        auto centredAtX = [&] (int x, int y)
        {
            return juce::Rectangle<int> (x - width / 2, y, width, height);
        };
        auto centredAtY = [&] (int x, int y)
        {
            return juce::Rectangle<int> (x, y - height / 2, width, height);
        };

        juce::Rectangle<int> card;
        if (! target.isEmpty() && target.getBottom() + gap + height <= safe.getBottom())
            card = centredAtX (target.getCentreX(), target.getBottom() + gap);
        else if (! target.isEmpty() && target.getY() - gap - height >= safe.getY())
            card = centredAtX (target.getCentreX(), target.getY() - gap - height);
        else if (! target.isEmpty() && target.getRight() + gap + width <= safe.getRight())
            card = centredAtY (target.getRight() + gap, target.getCentreY());
        else if (! target.isEmpty() && target.getX() - gap - width >= safe.getX())
            card = centredAtY (target.getX() - gap - width, target.getCentreY());
        else
            card = juce::Rectangle<int> (width, height).withCentre (safe.getCentre());

        return card.withPosition (juce::jlimit (safe.getX(), safe.getRight()  - width,  card.getX()),
                                  juce::jlimit (safe.getY(), safe.getBottom() - height, card.getY()));
    }
}
