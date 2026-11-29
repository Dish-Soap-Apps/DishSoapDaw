#pragma once

#include "VocalPitchEditorViewState.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

namespace dishsoap::vocal_editor_viewport
{
    struct Limits
    {
        double startSeconds = 0.0;
        double endSeconds = 1.0;
        float lowestMidi = 0.0f;
        float highestMidi = 127.0f;
        double minimumTimeSpanSeconds = 0.050;
        float minimumPitchSpanSemitones = 6.0f;

        bool valid() const noexcept
        {
            return std::isfinite (startSeconds) && std::isfinite (endSeconds)
                && std::isfinite (lowestMidi) && std::isfinite (highestMidi)
                && std::isfinite (minimumTimeSpanSeconds)
                && std::isfinite (minimumPitchSpanSemitones)
                && endSeconds > startSeconds && highestMidi > lowestMidi
                && startSeconds >= 0.0 && lowestMidi >= 0.0f
                && highestMidi <= 127.0f
                && minimumTimeSpanSeconds > 0.0
                && minimumTimeSpanSeconds <= endSeconds - startSeconds
                && minimumPitchSpanSemitones > 0.0f
                && minimumPitchSpanSemitones <= highestMidi - lowestMidi;
        }
    };

    inline std::optional<vocal_editor_view::Viewport> clamp (
        vocal_editor_view::Viewport viewport, const Limits& limits)
    {
        if (! viewport.valid() || ! limits.valid()) return std::nullopt;

        const double availableTime = limits.endSeconds - limits.startSeconds;
        const double timeSpan = std::clamp (
            viewport.endSeconds - viewport.startSeconds,
            limits.minimumTimeSpanSeconds, availableTime);
        viewport.startSeconds = std::clamp (
            viewport.startSeconds, limits.startSeconds,
            limits.endSeconds - timeSpan);
        viewport.endSeconds = viewport.startSeconds + timeSpan;

        const float availablePitch = limits.highestMidi - limits.lowestMidi;
        const float pitchSpan = std::clamp (
            viewport.highestMidi - viewport.lowestMidi,
            limits.minimumPitchSpanSemitones, availablePitch);
        viewport.lowestMidi = std::clamp (
            viewport.lowestMidi, limits.lowestMidi,
            limits.highestMidi - pitchSpan);
        viewport.highestMidi = viewport.lowestMidi + pitchSpan;
        return viewport;
    }

    inline std::optional<vocal_editor_view::Viewport> pan (
        vocal_editor_view::Viewport viewport, const Limits& limits,
        double deltaSeconds, float deltaSemitones)
    {
        if (! std::isfinite (deltaSeconds) || ! std::isfinite (deltaSemitones))
            return std::nullopt;
        viewport.startSeconds += deltaSeconds;
        viewport.endSeconds += deltaSeconds;
        viewport.lowestMidi += deltaSemitones;
        viewport.highestMidi += deltaSemitones;
        return clamp (viewport, limits);
    }

    inline std::optional<vocal_editor_view::Viewport> zoomTimeAtX (
        vocal_editor_view::Viewport viewport, const Limits& limits,
        double anchorX, double factor)
    {
        if (! viewport.valid() || ! limits.valid() || ! std::isfinite (anchorX)
            || ! std::isfinite (factor) || factor <= 0.0
            || anchorX < 0.0 || anchorX > viewport.widthPixels)
            return std::nullopt;
        const double fraction = anchorX / viewport.widthPixels;
        const double anchorTime = viewport.timeAtX (anchorX);
        const double available = limits.endSeconds - limits.startSeconds;
        const double span = std::clamp (
            (viewport.endSeconds - viewport.startSeconds) / factor,
            limits.minimumTimeSpanSeconds, available);
        viewport.startSeconds = anchorTime - fraction * span;
        viewport.endSeconds = viewport.startSeconds + span;
        return clamp (viewport, limits);
    }

    inline std::optional<vocal_editor_view::Viewport> zoomPitchAtY (
        vocal_editor_view::Viewport viewport, const Limits& limits,
        double anchorY, double factor)
    {
        if (! viewport.valid() || ! limits.valid() || ! std::isfinite (anchorY)
            || ! std::isfinite (factor) || factor <= 0.0
            || anchorY < 0.0 || anchorY > viewport.heightPixels)
            return std::nullopt;
        const double fraction = anchorY / viewport.heightPixels;
        const float anchorMidi = viewport.midiAtY (anchorY);
        const float available = limits.highestMidi - limits.lowestMidi;
        const float span = std::clamp (
            (float) ((viewport.highestMidi - viewport.lowestMidi) / factor),
            limits.minimumPitchSpanSemitones, available);
        viewport.highestMidi = anchorMidi + (float) fraction * span;
        viewport.lowestMidi = viewport.highestMidi - span;
        return clamp (viewport, limits);
    }

    inline std::optional<vocal_editor_view::Viewport> fitSelection (
        const vocal_editor_view::Layout& layout, std::vector<int> noteIds,
        const Limits& limits, double timePaddingSeconds = 0.10,
        float pitchPaddingSemitones = 2.0f)
    {
        if (! layout.ok() || ! layout.viewport.valid() || ! limits.valid()
            || ! std::isfinite (timePaddingSeconds) || timePaddingSeconds < 0.0
            || ! std::isfinite (pitchPaddingSemitones)
            || pitchPaddingSemitones < 0.0f)
            return std::nullopt;
        std::sort (noteIds.begin(), noteIds.end());
        noteIds.erase (std::unique (noteIds.begin(), noteIds.end()), noteIds.end());
        if (noteIds.empty() || noteIds.front() <= 0) return std::nullopt;

        double firstTime = std::numeric_limits<double>::max();
        double lastTime = std::numeric_limits<double>::lowest();
        float lowestPitch = std::numeric_limits<float>::max();
        float highestPitch = std::numeric_limits<float>::lowest();
        for (int id : noteIds)
        {
            const auto found = std::find_if (layout.notes.begin(), layout.notes.end(),
                [id] (const auto& note) { return note.noteId == id; });
            if (found == layout.notes.end()
                || ! std::isfinite (found->outputStartSeconds)
                || ! std::isfinite (found->outputEndSeconds)
                || ! std::isfinite (found->displayedMidi)
                || found->outputEndSeconds <= found->outputStartSeconds
                || found->displayedMidi < 0.0f || found->displayedMidi > 127.0f)
                return std::nullopt;
            firstTime = std::min (firstTime, found->outputStartSeconds);
            lastTime = std::max (lastTime, found->outputEndSeconds);
            lowestPitch = std::min (lowestPitch, found->displayedMidi);
            highestPitch = std::max (highestPitch, found->displayedMidi);
        }

        const double timeCentre = (firstTime + lastTime) * 0.5;
        const double timeSpan = std::max (
            limits.minimumTimeSpanSeconds,
            lastTime - firstTime + timePaddingSeconds * 2.0);
        const float pitchCentre = (lowestPitch + highestPitch) * 0.5f;
        const float pitchSpan = std::max (
            limits.minimumPitchSpanSemitones,
            highestPitch - lowestPitch + pitchPaddingSemitones * 2.0f);
        auto result = layout.viewport;
        result.startSeconds = timeCentre - timeSpan * 0.5;
        result.endSeconds = timeCentre + timeSpan * 0.5;
        result.lowestMidi = pitchCentre - pitchSpan * 0.5f;
        result.highestMidi = pitchCentre + pitchSpan * 0.5f;
        return clamp (result, limits);
    }
}
