#pragma once

#include "MusicMath.h"
#include "../../shared/dsp/VocalPitchRender.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace dishsoap::vocal_editor_view
{
    // Protocol 7 passed its exact manifest-bound human matrix on 2026-08-11.
    // Production adapters may now register this surface; source suitability
    // and stale-session checks remain independent fail-closed requirements.
    inline constexpr bool productionSurfaceEnabled = true;

    struct Rectangle
    {
        double x = 0.0;
        double y = 0.0;
        double width = 0.0;
        double height = 0.0;

        bool valid() const noexcept
        {
            return std::isfinite (x) && std::isfinite (y)
                && std::isfinite (width) && std::isfinite (height)
                && width >= 0.0 && height >= 0.0;
        }

        bool contains (double px, double py, double extra = 0.0) const noexcept
        {
            return px >= x - extra && px <= x + width + extra
                && py >= y - extra && py <= y + height + extra;
        }

        bool intersects (const Rectangle& other) const noexcept
        {
            return valid() && other.valid()
                && x <= other.x + other.width && x + width >= other.x
                && y <= other.y + other.height && y + height >= other.y;
        }
    };

    struct Viewport
    {
        double startSeconds = 0.0;
        double endSeconds = 1.0;
        float lowestMidi = 48.0f;
        float highestMidi = 72.0f;
        double widthPixels = 1.0;
        double heightPixels = 1.0;

        bool valid() const noexcept
        {
            return std::isfinite (startSeconds) && std::isfinite (endSeconds)
                && std::isfinite (lowestMidi) && std::isfinite (highestMidi)
                && std::isfinite (widthPixels) && std::isfinite (heightPixels)
                && endSeconds > startSeconds && highestMidi > lowestMidi
                && widthPixels > 0.0 && heightPixels > 0.0;
        }

        double xForTime (double seconds) const noexcept
        {
            return (seconds - startSeconds) * widthPixels
                / (endSeconds - startSeconds);
        }

        double timeAtX (double x) const noexcept
        {
            return startSeconds + x * (endSeconds - startSeconds) / widthPixels;
        }

        double yForMidi (float midi) const noexcept
        {
            return (highestMidi - midi) * heightPixels
                / (highestMidi - lowestMidi);
        }

        float midiAtY (double y) const noexcept
        {
            return highestMidi - (float) (y * (highestMidi - lowestMidi)
                / heightPixels);
        }
    };

    struct NoteBlob
    {
        int noteId = 0;
        double sourceStartSeconds = 0.0;
        double sourceEndSeconds = 0.0;
        double outputStartSeconds = 0.0;
        double outputEndSeconds = 0.0;
        float sourceMidi = 60.0f;
        float displayedMidi = 60.0f;
        bool pitchEdited = false;
        bool timingEdited = false;
        Rectangle bounds;
    };

    struct CurvePoint
    {
        double sourceSeconds = 0.0;
        double outputSeconds = 0.0;
        float sourceMidi = 60.0f;
        float displayedMidi = 60.0f;
        float clarity = 0.0f;
        double x = 0.0;
        double y = 0.0;
    };

    struct PitchCurve
    {
        int noteId = 0;
        bool edited = false;
        std::vector<CurvePoint> points;
    };

    struct ProtectedRegion
    {
        double sourceStartSeconds = 0.0;
        double sourceEndSeconds = 0.0;
        double outputStartSeconds = 0.0;
        double outputEndSeconds = 0.0;
        dsp::vocal::FrameKind kind = dsp::vocal::FrameKind::unvoiced;
        Rectangle bounds;
    };

    struct Layout
    {
        Viewport viewport;
        std::vector<NoteBlob> notes;
        std::vector<PitchCurve> curves;
        std::vector<ProtectedRegion> protectedRegions;
        std::vector<dsp::WarpAnchor> timeAnchors;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline double outputAtSource (
        const std::vector<dsp::WarpAnchor>& anchors, double sourceSeconds) noexcept
    {
        if (anchors.size() < 2 || ! std::isfinite (sourceSeconds))
            return sourceSeconds;
        if (sourceSeconds <= anchors.front().sourceSeconds)
            return anchors.front().outputSeconds;
        if (sourceSeconds >= anchors.back().sourceSeconds)
            return anchors.back().outputSeconds;
        const auto right = std::upper_bound (anchors.begin(), anchors.end(), sourceSeconds,
            [] (double seconds, const auto& anchor)
            {
                return seconds < anchor.sourceSeconds;
            });
        const auto left = std::prev (right);
        const double span = right->sourceSeconds - left->sourceSeconds;
        const double amount = (sourceSeconds - left->sourceSeconds)
            / std::max (1.0e-12, span);
        return left->outputSeconds
            + (right->outputSeconds - left->outputSeconds) * amount;
    }

    inline double sourceAtOutput (
        const std::vector<dsp::WarpAnchor>& anchors, double outputSeconds) noexcept
    {
        if (anchors.size() < 2 || ! std::isfinite (outputSeconds))
            return outputSeconds;
        if (outputSeconds <= anchors.front().outputSeconds)
            return anchors.front().sourceSeconds;
        if (outputSeconds >= anchors.back().outputSeconds)
            return anchors.back().sourceSeconds;
        const auto right = std::upper_bound (anchors.begin(), anchors.end(), outputSeconds,
            [] (double seconds, const auto& anchor)
            {
                return seconds < anchor.outputSeconds;
            });
        const auto left = std::prev (right);
        const double span = right->outputSeconds - left->outputSeconds;
        const double amount = (outputSeconds - left->outputSeconds)
            / std::max (1.0e-12, span);
        return left->sourceSeconds
            + (right->sourceSeconds - left->sourceSeconds) * amount;
    }

    inline double inferredDuration (const dsp::vocal::Analysis& analysis,
                                    const Viewport& viewport) noexcept
    {
        double result = viewport.endSeconds;
        for (const auto& note : analysis.notes)
            if (std::isfinite (note.endSeconds)) result = std::max (result, note.endSeconds);
        for (const auto& span : analysis.unpitched)
            if (std::isfinite (span.endSeconds)) result = std::max (result, span.endSeconds);
        for (const auto& frame : analysis.frames)
            if (std::isfinite (frame.seconds)) result = std::max (result, frame.seconds);
        return result;
    }

    inline Layout makeLayout (
        const dsp::vocal::Analysis& analysis,
        const std::vector<dsp::vocal::NoteRenderEdit>& edits,
        Viewport viewport, double durationSeconds = 0.0)
    {
        Layout result;
        result.viewport = viewport;
        if (! viewport.valid() || analysis.cancelled)
        {
            result.invalid = true;
            result.error = "Invalid vocal editor viewport or analysis.";
            return result;
        }

        std::unordered_map<int, dsp::vocal::NoteRenderEdit> editById;
        editById.reserve (edits.size());
        for (const auto& edit : edits)
        {
            if (edit.noteId <= 0 || editById.find (edit.noteId) != editById.end())
            {
                result.invalid = true;
                result.error = "Duplicate or invalid vocal editor note edit.";
                return result;
            }
            if (! std::isfinite (edit.targetMidi)
                || ! std::isfinite (edit.pitchCenter)
                || ! std::isfinite (edit.drift)
                || ! std::isfinite (edit.modulation)
                || ! std::isfinite (edit.formantSemitones)
                || ! std::isfinite (edit.gainDb)
                || ! std::isfinite (edit.timingOffsetSeconds)
                || ! std::isfinite (edit.timingScale)
                || ! std::isfinite (edit.transition)
                || edit.targetMidi < 0.0f || edit.targetMidi > 127.0f
                || edit.pitchCenter < 0.0f || edit.pitchCenter > 1.0f
                || edit.drift < 0.0f || edit.drift > 2.0f
                || edit.modulation < 0.0f || edit.modulation > 2.0f
                || edit.formantSemitones < -12.0f || edit.formantSemitones > 12.0f
                || edit.gainDb < -60.0f || edit.gainDb > 24.0f
                || edit.timingOffsetSeconds < -10.0
                || edit.timingOffsetSeconds > 10.0
                || edit.timingScale < 0.25f || edit.timingScale > 4.0f
                || edit.transition < 0.0f || edit.transition > 1.0f)
            {
                result.invalid = true;
                result.error = "Malformed vocal editor note edit.";
                return result;
            }
            editById.emplace (edit.noteId, edit);
        }

        double priorProtectedEnd = -1.0;
        for (const auto& span : analysis.unpitched)
        {
            if (! std::isfinite (span.startSeconds)
                || ! std::isfinite (span.endSeconds)
                || span.endSeconds <= span.startSeconds
                || span.startSeconds < 0.0
                || span.startSeconds < priorProtectedEnd - 1.0e-8
                || span.kind == dsp::vocal::FrameKind::voiced)
            {
                result.invalid = true;
                result.error = "Malformed protected vocal span cannot be displayed.";
                return result;
            }
            priorProtectedEnd = span.endSeconds;
        }
        if (durationSeconds <= 0.0)
            durationSeconds = inferredDuration (analysis, viewport);
        if (! std::isfinite (durationSeconds) || durationSeconds <= 0.0)
        {
            result.invalid = true;
            result.error = "Invalid vocal editor source duration.";
            return result;
        }
        if (std::any_of (analysis.unpitched.begin(), analysis.unpitched.end(),
            [durationSeconds] (const auto& span)
            {
                return span.endSeconds > durationSeconds + 1.0e-8;
            }))
        {
            result.invalid = true;
            result.error = "Protected vocal span exceeds the source duration.";
            return result;
        }
        dsp::vocal::RenderPlanOptions planOptions;
        planOptions.automaticEditing = false;
        const auto renderPlan = dsp::vocal::buildRenderPlan (
            analysis, edits, durationSeconds, planOptions);
        if (! renderPlan.canRender())
        {
            result.invalid = true;
            result.error = "Vocal editor timing state cannot be rendered.";
            return result;
        }
        result.timeAnchors = renderPlan.timeAnchors;

        std::set<int> noteIds;
        double priorNoteEnd = -1.0;
        const double semitonePixels = viewport.heightPixels
            / (viewport.highestMidi - viewport.lowestMidi);
        const double blobHeight = std::clamp (semitonePixels * 0.72, 7.0, 28.0);
        for (const auto& note : analysis.notes)
        {
            if (note.id <= 0 || ! noteIds.insert (note.id).second
                || ! std::isfinite (note.startSeconds)
                || ! std::isfinite (note.endSeconds)
                || ! std::isfinite (note.centerMidi)
                || note.endSeconds <= note.startSeconds
                || note.startSeconds < 0.0 || note.endSeconds > durationSeconds + 1.0e-8
                || note.startSeconds < priorNoteEnd - 1.0e-8
                || note.centerMidi < 0.0f || note.centerMidi > 127.0f)
            {
                result.invalid = true;
                result.error = "Malformed vocal note cannot be displayed.";
                result.notes.clear();
                return result;
            }
            priorNoteEnd = note.endSeconds;

            auto found = editById.find (note.id);
            const bool hasEdit = found != editById.end();
            dsp::vocal::NoteRenderEdit resolvedEdit;
            if (hasEdit) resolvedEdit = found->second;
            const auto* edit = hasEdit ? &resolvedEdit : nullptr;
            const double outputStart = outputAtSource (
                renderPlan.timeAnchors, note.startSeconds);
            const double outputEnd = outputAtSource (
                renderPlan.timeAnchors, note.endSeconds);
            const float displayedMidi = edit != nullptr && edit->useTarget
                ? edit->targetMidi : note.centerMidi;
            const bool pitchShapeEdited = edit != nullptr && (edit->useTarget
                || std::abs (edit->pitchCenter - 1.0f) > 1.0e-6f
                || std::abs (edit->drift - 1.0f) > 1.0e-6f
                || std::abs (edit->modulation - 1.0f) > 1.0e-6f);
            if (! std::isfinite (outputStart) || ! std::isfinite (outputEnd)
                || ! std::isfinite (displayedMidi) || outputEnd <= outputStart
                || displayedMidi < 0.0f || displayedMidi > 127.0f)
            {
                result.invalid = true;
                result.error = "Invalid edited vocal note cannot be displayed.";
                result.notes.clear();
                result.curves.clear();
                result.protectedRegions.clear();
                return result;
            }
            double priorCurveSeconds = -1.0;
            for (const auto& point : note.curve)
            {
                if (! std::isfinite (point.seconds) || ! std::isfinite (point.midi)
                    || ! std::isfinite (point.clarity)
                    || point.seconds < note.startSeconds - 1.0e-8
                    || point.seconds > note.endSeconds + 1.0e-8
                    || point.seconds <= priorCurveSeconds
                    || point.midi < 0.0f || point.midi > 127.0f
                    || point.clarity < 0.0f || point.clarity > 1.0f)
                {
                    result.invalid = true;
                    result.error = "Malformed vocal pitch curve cannot be displayed.";
                    result.notes.clear();
                    result.curves.clear();
                    result.protectedRegions.clear();
                    return result;
                }
                priorCurveSeconds = point.seconds;
            }
            if (hasEdit) editById.erase (found);

            if (outputEnd <= viewport.startSeconds || outputStart >= viewport.endSeconds
                || displayedMidi < viewport.lowestMidi
                || displayedMidi > viewport.highestMidi)
                continue;

            // Minimum-width marks must stay inside the viewport, including a
            // subpixel sliver at the right edge. Out-of-bounds paint geometry
            // invalidates the entire editor frame, not just this one note.
            const double minimumWidth = std::min (1.0, viewport.widthPixels);
            const double left = std::clamp (viewport.xForTime (outputStart),
                                             0.0, viewport.widthPixels - minimumWidth);
            const double right = std::clamp (viewport.xForTime (outputEnd),
                                              0.0, viewport.widthPixels);
            const double centreY = viewport.yForMidi (displayedMidi);
            NoteBlob blob;
            blob.noteId = note.id;
            blob.sourceStartSeconds = note.startSeconds;
            blob.sourceEndSeconds = note.endSeconds;
            blob.outputStartSeconds = outputStart;
            blob.outputEndSeconds = outputEnd;
            blob.sourceMidi = note.centerMidi;
            blob.displayedMidi = displayedMidi;
            blob.pitchEdited = pitchShapeEdited;
            blob.timingEdited = edit != nullptr
                && (std::abs (edit->timingOffsetSeconds) > 1.0e-9
                    || std::abs (edit->timingScale - 1.0f) > 1.0e-6f);
            blob.bounds = { left, std::clamp (centreY - blobHeight * 0.5,
                                               0.0, viewport.heightPixels),
                            std::max (minimumWidth, right - left), blobHeight };
            if (blob.bounds.y + blob.bounds.height > viewport.heightPixels)
                blob.bounds.height = viewport.heightPixels - blob.bounds.y;
            result.notes.push_back (blob);

            PitchCurve curve;
            curve.noteId = note.id;
            curve.edited = pitchShapeEdited;
            dsp::vocal::NoteEdit pitchEdit;
            if (edit != nullptr)
            {
                pitchEdit.useTarget = edit->useTarget;
                pitchEdit.targetMidi = edit->targetMidi;
                pitchEdit.pitchCenter = edit->pitchCenter;
                pitchEdit.drift = edit->drift;
                pitchEdit.modulation = edit->modulation;
            }
            curve.points.reserve (note.curve.size());
            for (const auto& point : note.curve)
            {
                CurvePoint projected;
                projected.sourceSeconds = point.seconds;
                projected.outputSeconds = outputAtSource (
                    renderPlan.timeAnchors, point.seconds);
                projected.sourceMidi = point.midi;
                projected.displayedMidi = dsp::vocal::editedPitchAt (
                    note, point.seconds, pitchEdit);
                projected.clarity = point.clarity;
                projected.x = viewport.xForTime (projected.outputSeconds);
                projected.y = viewport.yForMidi (projected.displayedMidi);
                curve.points.push_back (projected);
            }
            result.curves.push_back (std::move (curve));
        }

        if (! editById.empty())
        {
            result.invalid = true;
            result.error = "Vocal editor edit targets a missing note.";
            result.notes.clear();
            result.curves.clear();
            result.protectedRegions.clear();
            result.timeAnchors.clear();
            return result;
        }
        for (const auto& span : analysis.unpitched)
        {
            const double outputStart = outputAtSource (
                renderPlan.timeAnchors, span.startSeconds);
            const double outputEnd = outputAtSource (
                renderPlan.timeAnchors, span.endSeconds);
            if (outputEnd <= viewport.startSeconds || outputStart >= viewport.endSeconds)
                continue;
            const double minimumWidth = std::min (1.0, viewport.widthPixels);
            const double left = std::clamp (
                viewport.xForTime (outputStart), 0.0, viewport.widthPixels - minimumWidth);
            const double right = std::clamp (
                viewport.xForTime (outputEnd), 0.0, viewport.widthPixels);
            result.protectedRegions.push_back ({
                span.startSeconds, span.endSeconds, outputStart, outputEnd,
                span.kind, { left, 0.0, std::max (minimumWidth, right - left),
                             viewport.heightPixels }
            });
        }
        return result;
    }

    inline const NoteBlob* hitTest (const Layout& layout, double x, double y,
                                    double tolerancePixels = 3.0) noexcept
    {
        if (! layout.ok() || ! std::isfinite (x) || ! std::isfinite (y)) return nullptr;
        for (auto note = layout.notes.rbegin(); note != layout.notes.rend(); ++note)
            if (note->bounds.contains (x, y, std::max (0.0, tolerancePixels)))
                return &*note;
        return nullptr;
    }

    inline std::vector<int> notesInLasso (const Layout& layout, Rectangle lasso)
    {
        std::vector<int> result;
        if (! layout.ok() || ! lasso.valid()) return result;
        if (lasso.width < 0.0 || lasso.height < 0.0) return result;
        for (const auto& note : layout.notes)
            if (note.bounds.intersects (lasso)) result.push_back (note.noteId);
        return result;
    }

    enum class SelectionMode { replace, add, toggle };

    class Selection
    {
    public:
        void select (int noteId, SelectionMode mode = SelectionMode::replace)
        {
            if (noteId <= 0) return;
            if (mode == SelectionMode::replace) selected.clear();
            if (mode == SelectionMode::toggle && selected.erase (noteId) != 0)
            {
                if (anchor == noteId) anchor = selected.empty() ? 0 : *selected.rbegin();
                return;
            }
            selected.insert (noteId);
            anchor = noteId;
        }

        void selectMany (const std::vector<int>& noteIds, bool additive)
        {
            if (! additive) selected.clear();
            for (int id : noteIds)
                if (id > 0)
                {
                    selected.insert (id);
                    anchor = id;
                }
            if (selected.empty()) anchor = 0;
        }

        void retainVisible (const Layout& layout)
        {
            std::set<int> visible;
            for (const auto& note : layout.notes) visible.insert (note.noteId);
            for (auto item = selected.begin(); item != selected.end();)
                if (visible.find (*item) == visible.end()) item = selected.erase (item);
                else ++item;
            if (selected.find (anchor) == selected.end())
                anchor = selected.empty() ? 0 : *selected.rbegin();
        }

        bool contains (int noteId) const noexcept
        {
            return selected.find (noteId) != selected.end();
        }

        const std::set<int>& ids() const noexcept { return selected; }
        int anchorId() const noexcept { return anchor; }
        void clear() noexcept { selected.clear(); anchor = 0; }

    private:
        std::set<int> selected;
        int anchor = 0;
    };

    inline std::string noteName (float midi)
    {
        static constexpr const char* names[] = {
            "C", "C sharp", "D", "D sharp", "E", "F",
            "F sharp", "G", "G sharp", "A", "A sharp", "B"
        };
        const int rounded = std::clamp ((int) std::lround (midi), 0, 127);
        const int cents = (int) std::lround ((midi - (float) rounded) * 100.0f);
        std::ostringstream text;
        text << names[rounded % 12] << music::octaveOf (rounded);
        if (cents != 0) text << (cents > 0 ? " plus " : " minus ")
                             << std::abs (cents) << " cents";
        return text.str();
    }

    inline std::string describe (const NoteBlob& note, bool selected)
    {
        std::ostringstream text;
        text << "Note " << note.noteId << ", " << noteName (note.displayedMidi)
             << ", " << std::fixed << std::setprecision (3)
             << note.outputStartSeconds << " to " << note.outputEndSeconds
             << " seconds";
        if (note.pitchEdited && note.timingEdited) text << ", pitch and timing edited";
        else if (note.pitchEdited) text << ", pitch edited";
        else if (note.timingEdited) text << ", timing edited";
        else text << ", detected";
        if (selected) text << ", selected";
        return text.str();
    }
}
