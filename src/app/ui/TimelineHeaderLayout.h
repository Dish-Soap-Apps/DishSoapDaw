#pragma once

#include <juce_graphics/juce_graphics.h>

#include "theme/Metrics.h"

namespace dishsoap
{
    // Where everything in one track header sits. The timeline paints its
    // headers and works out clicks from rectangle arithmetic rather than using
    // child components, so the paint code and the mouse code must agree on
    // every rectangle. They both ask here, and so do the tests, which is what
    // lets these numbers change without anything else having to be kept in step.
    //
    // A header reads left to right: the track-options chip (colour and kind),
    // the name over a second line of badges, then M / S / R / A. Everything a
    // person presses is theme::metrics::control (36 px) square.
    struct TimelineHeaderLayout
    {
        enum class Part { chip, name, kind, mute, solo, arm, automation, takes, triangle,
                          frozenBadge, delayBadge, renameEditor, resizeGrab };

        struct Input
        {
            int headerWidth = 0;
            int rowY = 0;            // top of the track row, in timeline coordinates
            int rowHeight = 0;       // the row's own height, vertical zoom included
            int depth = 0;           // folder nesting; indents the chip and name
            bool hasArm = false;     // audio and MIDI tracks can be record-armed
            bool isFolder = false;   // organisation only: no M / S / R / A
            bool isGroup = false;    // folder, bus or return: has a collapse triangle
            bool hasTakes = false;   // audio track with stashed takes
            bool frozen = false;
            bool hasDelay = false;   // a non-zero track delay shows a badge
            float resizeGrab = 8.0f; // the bottom edge that resizes the row
        };

        static constexpr float press  = (float) theme::metrics::control;   // every press target
        static constexpr float gap    = 4.0f;    // between M / S / R / A
        static constexpr float pad    = 8.0f;
        static constexpr float indent = 12.0f;   // per nesting level
        static constexpr float band   = (float) theme::metrics::trackRow;  // controls stay in the row's top band
        static constexpr float nameHeight = 18.0f, lineTwoHeight = 16.0f;

        // The rectangle a part is painted in. Empty when this row has no such part.
        static juce::Rectangle<float> visual (const Input& in, Part part) noexcept
        {
            const auto w = (float) in.headerWidth;
            const auto y = (float) in.rowY;
            const auto h = (float) in.rowHeight;

            // A tall row keeps its controls near the top instead of floating
            // them to the middle; a short one centres them.
            const float bandH   = juce::jmin (h, band);
            const float top     = y + juce::jmax (0.0f, (bandH - press) * 0.5f);
            const float chipX   = pad + 2.0f + (float) in.depth * indent;
            const float buttons = w - pad - 4.0f * press - 3.0f * gap;
            const float nameX   = chipX + press + pad;
            const float nameW   = juce::jmax (0.0f, buttons - pad - nameX);
            const float textTop = y + juce::jmax (0.0f, (bandH - nameHeight - lineTwoHeight) * 0.5f);
            const float lineTwo = textTop + nameHeight;
            const bool  lead    = in.isGroup || in.hasTakes;   // a small control starts line two
            const float badgeX  = nameX + (lead ? 30.0f : 0.0f);

            // A badge that would run into the buttons is left out rather than drawn over them.
            auto fits = [nameX, nameW] (juce::Rectangle<float> r)
            {
                return r.getRight() <= nameX + nameW + 0.5f ? r : juce::Rectangle<float>();
            };
            auto button = [&] (int slot)
            {
                return juce::Rectangle<float> (buttons + (float) slot * (press + gap), top, press, press);
            };

            switch (part)
            {
                case Part::chip:        return { chipX, top, press, press };
                case Part::name:        return { nameX, textTop, nameW, nameHeight };
                case Part::kind:        return (lead || in.frozen || in.hasDelay)
                                                   ? none() : box (nameX, lineTwo, nameW, lineTwoHeight);
                case Part::mute:        return in.isFolder ? none() : button (0);
                case Part::solo:        return in.isFolder ? none() : button (1);
                case Part::arm:         return (in.isFolder || ! in.hasArm) ? none() : button (2);
                case Part::automation:  return in.isFolder ? none() : button (3);
                case Part::takes:       return in.hasTakes ? box (nameX, lineTwo + 1.0f, 20.0f, 14.0f) : none();
                case Part::triangle:    return in.isGroup ? box (nameX + 2.0f, lineTwo + 2.0f, 12.0f, 12.0f) : none();
                case Part::frozenBadge: return in.frozen ? fits (box (badgeX, lineTwo + 1.0f, 40.0f, 14.0f)) : none();
                case Part::delayBadge:  return (in.hasDelay && ! in.isFolder)
                                                   ? fits (box (badgeX + (in.frozen ? 44.0f : 0.0f),
                                                                lineTwo + 1.0f, 46.0f, 13.0f))
                                                   : none();
                // Typing a name borrows the buttons' room for as long as it lasts.
                case Part::renameEditor: return { nameX - 4.0f, textTop - 2.0f,
                                                  juce::jmax (120.0f, w - pad - (nameX - 4.0f)), 22.0f };
                case Part::resizeGrab:  return { 0.0f, y + h - in.resizeGrab, w, in.resizeGrab };
            }
            return none();
        }

        // The rectangle that takes a press for a part. The small badges that
        // are also controls (the takes toggle, the collapse triangle) get a
        // target larger than their glyph, kept inside the row.
        static juce::Rectangle<float> hit (const Input& in, Part part) noexcept
        {
            const auto drawn = visual (in, part);
            if (drawn.isEmpty() || (part != Part::takes && part != Part::triangle))
                return drawn;

            const juce::Rectangle<float> row (0.0f, (float) in.rowY, (float) in.headerWidth, (float) in.rowHeight);
            // Starting at the glyph's own left edge keeps it clear of the chip beside it.
            return juce::Rectangle<float> (drawn.getX() - 2.0f, drawn.getCentreY() - 16.0f, press, 32.0f)
                       .getIntersection (row);
        }

        // An automation lane's header: a button naming the parameter it shows
        // (press for the lane's options) and one showing the track's
        // automation mode (press to choose it). Both sit under the track's name.
        static juce::Rectangle<float> laneModeButton (int headerWidth, int laneY, int laneHeight) noexcept
        {
            return { (float) headerWidth - pad - laneModeWidth,
                     (float) laneY + ((float) laneHeight - press) * 0.5f, laneModeWidth, press };
        }

        static juce::Rectangle<float> laneParamButton (int headerWidth, int laneY, int laneHeight) noexcept
        {
            const float left = pad + 2.0f + press + pad;
            const auto mode = laneModeButton (headerWidth, laneY, laneHeight);
            return { left, mode.getY(), juce::jmax (0.0f, mode.getX() - 6.0f - left), press };
        }

        static constexpr float laneModeWidth = 64.0f;

    private:
        static juce::Rectangle<float> none() noexcept   { return {}; }
        static juce::Rectangle<float> box (float x, float y, float w, float h) noexcept
        {
            return { x, y, w, h };
        }
    };
}
