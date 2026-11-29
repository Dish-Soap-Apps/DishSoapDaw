#pragma once

#include "../model/VocalPitchEditorFrame.h"
#include "../model/VocalPitchEditorOverlay.h"
#include "theme/Tokens.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace dishsoap::vocal_editor_painter
{
    // Protocol 7 passed its manifest-bound listening gate. Application
    // components may now register this adapter through the lifecycle owner.
    inline constexpr bool productionRegistrationEnabled =
        vocal_editor_view::productionSurfaceEnabled;

    struct Colours
    {
        juce::Colour background;
        juce::Colour minorGrid;
        juce::Colour majorGrid;
        juce::Colour scaleGrid;
        juce::Colour rootGrid;
        juce::Colour protectedUnvoiced;
        juce::Colour protectedSibilant;
        juce::Colour sourceCurve;
        juce::Colour correctedCurve;
        juce::Colour detectedNote;
        juce::Colour pitchEdit;
        juce::Colour timingEdit;
        juce::Colour selection;
        juce::Colour focus;
        juce::Colour text;
        juce::Colour dimText;
    };

    inline Colours coloursFor (const theme::Palette& palette,
                               bool colourSafe)
    {
        Colours result {
            palette.surface,
            palette.lineSoft,
            palette.line.withAlpha (0.86f),
            palette.tKeys.withAlpha (0.25f),
            palette.accent.withAlpha (0.72f),
            palette.surface3.withAlpha (0.42f),
            palette.tDrum.withAlpha (0.32f),
            palette.dim.withAlpha (0.72f),
            palette.accent2,
            palette.tVox.withAlpha (0.78f),
            palette.accent,
            palette.good,
            palette.text,
            palette.accent2,
            palette.text,
            palette.dim
        };
        if (colourSafe)
        {
            result.protectedSibilant = juce::Colour (0xffD55E00).withAlpha (0.34f);
            result.correctedCurve = juce::Colour (0xff0072B2);
            result.detectedNote = juce::Colour (0xffCC79A7).withAlpha (0.82f);
            result.pitchEdit = juce::Colour (0xffE69F00);
            result.timingEdit = juce::Colour (0xff009E73);
            result.selection = juce::Colour (0xffF0E442);
            result.focus = juce::Colour (0xff56B4E9);
        }
        return result;
    }

    struct Options
    {
        bool colourSafe = false;
        bool drawLabels = true;
    };

    struct Result
    {
        size_t gridLines = 0;
        size_t protectedRegions = 0;
        size_t curves = 0;
        size_t notes = 0;
        size_t selectionOutlines = 0;
        size_t labels = 0;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline Result invalidResult (std::string error)
    {
        Result result;
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline juce::Rectangle<float> mapRectangle (
        const vocal_editor_view::Rectangle& source,
        const vocal_editor_view::Viewport& viewport,
        juce::Rectangle<float> target) noexcept
    {
        const double scaleX = target.getWidth() / viewport.widthPixels;
        const double scaleY = target.getHeight() / viewport.heightPixels;
        return {
            (float) (target.getX() + source.x * scaleX),
            (float) (target.getY() + source.y * scaleY),
            (float) (source.width * scaleX),
            (float) (source.height * scaleY)
        };
    }

    inline void hatch (juce::Graphics& graphics, juce::Rectangle<float> bounds,
                       juce::Colour colour, float spacing = 7.0f)
    {
        juce::Graphics::ScopedSaveState saved (graphics);
        graphics.reduceClipRegion (bounds.toNearestInt());
        graphics.setColour (colour);
        const float span = bounds.getHeight() + bounds.getWidth();
        for (float x = bounds.getX() - bounds.getHeight();
             x < bounds.getRight(); x += std::max (3.0f, spacing))
            graphics.drawLine (x, bounds.getBottom(), x + span, bounds.getY(), 1.0f);
    }

    inline void drawCurve (juce::Graphics& graphics,
                           const vocal_editor_presentation::Curve& curve,
                           const vocal_editor_view::Viewport& viewport,
                           juce::Rectangle<float> target,
                           juce::Colour colour, float thickness)
    {
        if (curve.points.empty()) return;
        const double scaleX = target.getWidth() / viewport.widthPixels;
        const double scaleY = target.getHeight() / viewport.heightPixels;
        juce::Path path;
        path.startNewSubPath (
            (float) (target.getX() + curve.points.front().x * scaleX),
            (float) (target.getY() + curve.points.front().y * scaleY));
        for (size_t index = 1; index < curve.points.size(); ++index)
            path.lineTo (
                (float) (target.getX() + curve.points[index].x * scaleX),
                (float) (target.getY() + curve.points[index].y * scaleY));
        graphics.setColour (colour);
        graphics.strokePath (path, juce::PathStrokeType (
            thickness, juce::PathStrokeType::curved,
            juce::PathStrokeType::rounded));
    }

    inline Result paint (juce::Graphics& graphics,
                         const vocal_editor_frame::Frame& frame,
                         juce::Rectangle<float> target,
                         const theme::Palette& palette = theme::palettes::graphite,
                         Options options = {})
    {
        if (! frame.ok() || ! frame.scene.ok()
            || ! std::isfinite (target.getX()) || ! std::isfinite (target.getY())
            || ! std::isfinite (target.getWidth())
            || ! std::isfinite (target.getHeight())
            || target.getWidth() <= 0.0f || target.getHeight() <= 0.0f)
            return invalidResult ("Invalid vocal editor paint request.");

        Result result;
        const auto colours = coloursFor (palette, options.colourSafe);
        const auto& viewport = frame.scene.viewport;
        const double scaleX = target.getWidth() / viewport.widthPixels;
        const double scaleY = target.getHeight() / viewport.heightPixels;
        juce::Graphics::ScopedSaveState saved (graphics);
        graphics.reduceClipRegion (target.toNearestInt());
        graphics.setColour (colours.background);
        graphics.fillRect (target);

        for (const auto& line : frame.scene.pitchGrid)
        {
            juce::Colour colour = colours.minorGrid;
            if (line.tone == vocal_editor_presentation::GridTone::root)
                colour = colours.rootGrid;
            else if (line.tone == vocal_editor_presentation::GridTone::octave
                     || line.tone == vocal_editor_presentation::GridTone::major)
                colour = colours.majorGrid;
            else if (line.tone == vocal_editor_presentation::GridTone::scale)
                colour = colours.scaleGrid;
            const float y = (float) (target.getY() + line.position * scaleY);
            graphics.setColour (colour);
            graphics.drawHorizontalLine ((int) std::lround (y),
                                         target.getX(), target.getRight());
            ++result.gridLines;
        }
        for (const auto& line : frame.scene.timeGrid)
        {
            const float x = (float) (target.getX() + line.position * scaleX);
            graphics.setColour (line.tone == vocal_editor_presentation::GridTone::major
                ? colours.majorGrid : colours.minorGrid);
            graphics.drawVerticalLine ((int) std::lround (x),
                                       target.getY(), target.getBottom());
            ++result.gridLines;
        }

        for (const auto& region : frame.scene.protectedRegions)
        {
            const auto bounds = mapRectangle (region.bounds, viewport, target);
            const bool sibilant = region.tone
                == vocal_editor_presentation::ProtectionTone::sibilant;
            graphics.setColour (sibilant
                ? colours.protectedSibilant : colours.protectedUnvoiced);
            graphics.fillRect (bounds);
            if (sibilant)
                hatch (graphics, bounds,
                       colours.protectedSibilant.withAlpha (0.72f), 9.0f);
            ++result.protectedRegions;
        }

        for (const auto& curve : frame.scene.sourceCurves)
        {
            drawCurve (graphics, curve, viewport, target,
                       colours.sourceCurve, curve.selected ? 1.5f : 1.0f);
            ++result.curves;
        }
        for (const auto& curve : frame.scene.correctedCurves)
        {
            drawCurve (graphics, curve, viewport, target,
                       colours.correctedCurve, curve.selected ? 2.5f : 1.6f);
            ++result.curves;
        }

        for (const auto& note : frame.scene.notes)
        {
            const auto bounds = mapRectangle (note.bounds, viewport, target);
            juce::Colour fill = colours.detectedNote;
            if (note.tone == vocal_editor_presentation::NoteTone::pitchEdited
                || note.tone
                    == vocal_editor_presentation::NoteTone::pitchAndTimingEdited)
                fill = colours.pitchEdit;
            else if (note.tone
                     == vocal_editor_presentation::NoteTone::timingEdited)
                fill = colours.timingEdit;
            graphics.setColour (fill.withAlpha (0.76f));
            graphics.fillRoundedRectangle (bounds, 3.0f);
            if (note.tone == vocal_editor_presentation::NoteTone::pitchEdited
                || note.tone
                    == vocal_editor_presentation::NoteTone::pitchAndTimingEdited)
                hatch (graphics, bounds, colours.text.withAlpha (0.28f), 6.0f);
            if (note.tone == vocal_editor_presentation::NoteTone::timingEdited
                || note.tone
                    == vocal_editor_presentation::NoteTone::pitchAndTimingEdited)
            {
                graphics.setColour (colours.timingEdit);
                graphics.fillRect (bounds.getX(), bounds.getBottom() - 3.0f,
                                   bounds.getWidth(), 3.0f);
            }
            ++result.notes;
        }

        for (const auto& outline : frame.scene.selectionOutlines)
        {
            const auto bounds = mapRectangle (outline.bounds, viewport, target)
                .expanded (2.0f);
            graphics.setColour (colours.selection);
            graphics.drawRoundedRectangle (bounds, 4.0f, 2.0f);
            if (outline.focused)
            {
                graphics.setColour (colours.focus);
                graphics.drawRoundedRectangle (bounds.expanded (3.0f), 5.0f, 1.5f);
            }
            ++result.selectionOutlines;
        }

        if (options.drawLabels)
        {
            const float fontHeight = std::clamp (
                target.getHeight() / 34.0f, 9.0f, 13.0f);
            graphics.setFont (fontHeight);
            graphics.setColour (colours.dimText);
            for (const auto& line : frame.scene.timeGrid)
                if (! line.label.empty())
                {
                    const float x = (float) (target.getX()
                        + line.position * scaleX + 3.0);
                    graphics.drawText (line.label,
                        juce::Rectangle<float> (
                            x, target.getY() + 2.0f, 72.0f, fontHeight + 3.0f),
                        juce::Justification::centredLeft, false);
                    ++result.labels;
                }
            graphics.setColour (colours.text);
            for (const auto& note : frame.scene.notes)
            {
                const auto bounds = mapRectangle (note.bounds, viewport, target);
                if (bounds.getWidth() < 24.0f) continue;
                graphics.drawFittedText (note.label, bounds.reduced (4.0f).toNearestInt(),
                                         juce::Justification::centredLeft, 1);
                ++result.labels;
            }
        }
        return result;
    }

    inline Result paintOverlay (
        juce::Graphics& graphics,
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_overlay::Overlay& overlay,
        juce::Rectangle<float> target,
        const theme::Palette& palette = theme::palettes::graphite,
        Options options = {})
    {
        if (! frame.ok() || ! overlay.ok()
            || target.getWidth() <= 0.0f || target.getHeight() <= 0.0f)
            return invalidResult ("Invalid vocal editor overlay paint request.");
        Result result;
        const auto colours = coloursFor (palette, options.colourSafe);
        const auto& viewport = frame.scene.viewport;
        const double scaleX = target.getWidth() / viewport.widthPixels;
        juce::Graphics::ScopedSaveState saved (graphics);
        graphics.reduceClipRegion (target.toNearestInt());

        if (overlay.hover.valid())
        {
            const auto bounds = mapRectangle (
                overlay.hoverBounds, viewport, target).expanded (1.0f);
            graphics.setColour (colours.focus.withAlpha (0.72f));
            graphics.drawRoundedRectangle (bounds, 4.0f, 1.5f);
            if (overlay.hoverHandle.has_value())
            {
                graphics.setColour (colours.focus.withAlpha (0.46f));
                graphics.fillRect (mapRectangle (
                    *overlay.hoverHandle, viewport, target));
            }
        }
        for (const auto& ghost : overlay.ghostNotes)
        {
            const auto bounds = mapRectangle (ghost.bounds, viewport, target);
            graphics.setColour (colours.correctedCurve.withAlpha (0.18f));
            graphics.fillRoundedRectangle (bounds, 3.0f);
            graphics.setColour (colours.correctedCurve.withAlpha (0.78f));
            graphics.drawRoundedRectangle (bounds, 3.0f, 1.5f);
            ++result.notes;
        }
        if (overlay.lasso.has_value())
        {
            const auto bounds = mapRectangle (*overlay.lasso, viewport, target);
            graphics.setColour (colours.selection.withAlpha (0.12f));
            graphics.fillRect (bounds);
            graphics.setColour (colours.selection.withAlpha (0.86f));
            graphics.drawRect (bounds, 1.5f);
            ++result.selectionOutlines;
        }
        for (const auto& guide : overlay.verticalGuides)
        {
            juce::Colour colour = colours.selection;
            if (guide.kind == vocal_editor_overlay::GuideKind::sharedBoundary)
                colour = colours.timingEdit;
            else if (guide.kind == vocal_editor_overlay::GuideKind::playhead)
                colour = palette.rec;
            const float x = (float) (target.getX()
                + guide.position * scaleX);
            graphics.setColour (colour);
            graphics.drawVerticalLine ((int) std::lround (x),
                                       target.getY(), target.getBottom());
            ++result.gridLines;
        }
        return result;
    }
}
