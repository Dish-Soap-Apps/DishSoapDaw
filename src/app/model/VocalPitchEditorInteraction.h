#pragma once

#include "VocalPitchEditorViewState.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_interaction
{
    enum class HitZone { none, body, leftEdge, rightEdge };
    enum class DragAxis { undecided, pitch, time };
    enum class IntentKind
    {
        none,
        transposeSelection,
        moveSelection,
        resizeOutputEnd,
        splitNote,
        joinNotes,
        moveSharedBoundary
    };

    struct PointerTarget
    {
        int noteId = 0;
        HitZone zone = HitZone::none;
        bool valid() const noexcept { return noteId > 0 && zone != HitZone::none; }
    };

    struct Intent
    {
        IntentKind kind = IntentKind::none;
        int anchorNoteId = 0;
        std::vector<int> noteIds;
        double deltaSemitones = 0.0;
        double deltaSeconds = 0.0;
        double requestedOutputEndSeconds = 0.0;
        double requestedSourceSeconds = 0.0;

        bool valid() const noexcept
        {
            return kind != IntentKind::none && anchorNoteId > 0
                && std::isfinite (deltaSemitones)
                && std::isfinite (deltaSeconds)
                && std::isfinite (requestedOutputEndSeconds)
                && std::isfinite (requestedSourceSeconds);
        }
    };

    enum class DragUpdateStatus { invalid, noChange, change };

    struct DragUpdate
    {
        DragUpdateStatus status = DragUpdateStatus::invalid;
        Intent incrementalIntent;
    };

    inline bool validContinuousDragIntent (const Intent& intent) noexcept
    {
        return intent.valid()
            && (intent.kind == IntentKind::transposeSelection
                || intent.kind == IntentKind::moveSelection)
            && ! intent.noteIds.empty()
            && std::all_of (intent.noteIds.begin(), intent.noteIds.end(),
                [] (int id) { return id > 0; })
            && std::is_sorted (intent.noteIds.begin(), intent.noteIds.end())
            && std::adjacent_find (intent.noteIds.begin(), intent.noteIds.end())
                == intent.noteIds.end()
            && std::binary_search (intent.noteIds.begin(), intent.noteIds.end(),
                                   intent.anchorNoteId);
    }

    class ContinuousDrag
    {
    public:
        DragUpdate next (const Intent& absoluteIntent)
        {
            if (hasPending || ! validContinuousDragIntent (absoluteIntent))
                return {};
            if (hasAccepted
                && (absoluteIntent.kind != acceptedAbsolute.kind
                    || absoluteIntent.anchorNoteId != acceptedAbsolute.anchorNoteId
                    || absoluteIntent.noteIds != acceptedAbsolute.noteIds))
                return {};

            const double absoluteDelta = deltaFor (absoluteIntent);
            const double acceptedDelta = hasAccepted
                ? deltaFor (acceptedAbsolute) : 0.0;
            const double incrementalDelta = absoluteDelta - acceptedDelta;
            if (std::abs (incrementalDelta) < 1.0e-12)
                return { DragUpdateStatus::noChange, {} };

            pendingAbsolute = absoluteIntent;
            hasPending = true;
            auto incremental = absoluteIntent;
            incremental.deltaSemitones = 0.0;
            incremental.deltaSeconds = 0.0;
            if (incremental.kind == IntentKind::transposeSelection)
                incremental.deltaSemitones = incrementalDelta;
            else
                incremental.deltaSeconds = incrementalDelta;
            return { DragUpdateStatus::change, std::move (incremental) };
        }

        void acknowledge (bool accepted) noexcept
        {
            if (! hasPending) return;
            if (accepted)
            {
                acceptedAbsolute = pendingAbsolute;
                hasAccepted = true;
            }
            hasPending = false;
            pendingAbsolute = {};
        }

        void reset() noexcept
        {
            hasAccepted = false;
            hasPending = false;
            acceptedAbsolute = {};
            pendingAbsolute = {};
        }

        bool active() const noexcept { return hasAccepted || hasPending; }
        bool awaitingAcknowledgement() const noexcept { return hasPending; }

    private:
        static double deltaFor (const Intent& intent) noexcept
        {
            return intent.kind == IntentKind::transposeSelection
                ? intent.deltaSemitones : intent.deltaSeconds;
        }

        Intent acceptedAbsolute;
        Intent pendingAbsolute;
        bool hasAccepted = false;
        bool hasPending = false;
    };

    inline const vocal_editor_view::NoteBlob* findNote (
        const vocal_editor_view::Layout& layout, int noteId) noexcept
    {
        const auto found = std::find_if (layout.notes.begin(), layout.notes.end(),
            [noteId] (const auto& note) { return note.noteId == noteId; });
        return found != layout.notes.end() ? &*found : nullptr;
    }

    inline PointerTarget targetAt (const vocal_editor_view::Layout& layout,
                                    double x, double y,
                                    double edgePixels = 6.0,
                                    double tolerancePixels = 3.0) noexcept
    {
        if (! std::isfinite (edgePixels) || ! std::isfinite (tolerancePixels))
            return {};
        const auto* note = vocal_editor_view::hitTest (
            layout, x, y, tolerancePixels);
        if (note == nullptr) return {};
        const double edge = std::clamp (edgePixels, 0.0,
                                        note->bounds.width * 0.5);
        const double leftDistance = std::abs (x - note->bounds.x);
        const double rightDistance = std::abs (
            x - (note->bounds.x + note->bounds.width));
        if (leftDistance <= edge && leftDistance <= rightDistance)
            return { note->noteId, HitZone::leftEdge };
        if (rightDistance <= edge)
            return { note->noteId, HitZone::rightEdge };
        return { note->noteId, HitZone::body };
    }

    inline DragAxis lockBodyAxis (double deltaX, double deltaY,
                                  double thresholdPixels = 4.0) noexcept
    {
        if (! std::isfinite (deltaX) || ! std::isfinite (deltaY)
            || std::hypot (deltaX, deltaY) < std::max (0.0, thresholdPixels))
            return DragAxis::undecided;
        return std::abs (deltaY) > std::abs (deltaX)
            ? DragAxis::pitch : DragAxis::time;
    }

    inline double snap (double value, double interval) noexcept
    {
        if (! std::isfinite (value) || ! std::isfinite (interval)
            || interval <= 0.0)
            return value;
        return std::round (value / interval) * interval;
    }

    inline std::vector<int> normaliseSelection (
        std::vector<int> selectedNoteIds, int anchorNoteId)
    {
        selectedNoteIds.erase (std::remove_if (
            selectedNoteIds.begin(), selectedNoteIds.end(),
            [] (int id) { return id <= 0; }), selectedNoteIds.end());
        std::sort (selectedNoteIds.begin(), selectedNoteIds.end());
        selectedNoteIds.erase (std::unique (
            selectedNoteIds.begin(), selectedNoteIds.end()), selectedNoteIds.end());
        if (anchorNoteId > 0 && ! std::binary_search (
                selectedNoteIds.begin(), selectedNoteIds.end(), anchorNoteId))
            selectedNoteIds.push_back (anchorNoteId);
        std::sort (selectedNoteIds.begin(), selectedNoteIds.end());
        return selectedNoteIds;
    }

    inline Intent planBodyDrag (
        const vocal_editor_view::Layout& layout, int anchorNoteId,
        std::vector<int> selectedNoteIds,
        double startX, double startY, double currentX, double currentY,
        double pitchStepSemitones, double timeGridSeconds,
        bool bypassSnap = false, double thresholdPixels = 4.0)
    {
        Intent result;
        if (! layout.ok() || ! layout.viewport.valid()) return result;
        const auto* anchor = findNote (layout, anchorNoteId);
        if (anchor == nullptr) return result;
        const double deltaX = currentX - startX;
        const double deltaY = currentY - startY;
        const auto axis = lockBodyAxis (deltaX, deltaY, thresholdPixels);
        if (axis == DragAxis::undecided) return result;
        if (! bypassSnap
            && (axis == DragAxis::pitch
                    ? (! std::isfinite (pitchStepSemitones)
                        || pitchStepSemitones <= 0.0)
                    : (! std::isfinite (timeGridSeconds)
                        || timeGridSeconds <= 0.0)))
            return result;
        result.anchorNoteId = anchorNoteId;
        result.noteIds = normaliseSelection (
            std::move (selectedNoteIds), anchorNoteId);
        if (axis == DragAxis::pitch)
        {
            result.kind = IntentKind::transposeSelection;
            result.deltaSemitones = -deltaY
                * (layout.viewport.highestMidi - layout.viewport.lowestMidi)
                / layout.viewport.heightPixels;
            if (! bypassSnap)
                result.deltaSemitones = snap (
                    result.deltaSemitones, pitchStepSemitones);
        }
        else
        {
            result.kind = IntentKind::moveSelection;
            const double rawDelta = deltaX
                * (layout.viewport.endSeconds - layout.viewport.startSeconds)
                / layout.viewport.widthPixels;
            const double requestedStart = ! bypassSnap
                ? snap (anchor->outputStartSeconds + rawDelta, timeGridSeconds)
                : anchor->outputStartSeconds + rawDelta;
            result.deltaSeconds = requestedStart - anchor->outputStartSeconds;
        }
        return result;
    }

    inline Intent planOutputEndResize (
        const vocal_editor_view::Layout& layout, int noteId, double x,
        double timeGridSeconds, bool bypassSnap = false)
    {
        Intent result;
        const auto* note = findNote (layout, noteId);
        if (note == nullptr || ! layout.viewport.valid() || ! std::isfinite (x))
            return result;
        if (! bypassSnap && (! std::isfinite (timeGridSeconds)
                             || timeGridSeconds <= 0.0))
            return result;
        result.kind = IntentKind::resizeOutputEnd;
        result.anchorNoteId = noteId;
        result.noteIds = { noteId };
        result.requestedOutputEndSeconds = layout.viewport.timeAtX (x);
        if (! bypassSnap)
            result.requestedOutputEndSeconds = snap (
                result.requestedOutputEndSeconds, timeGridSeconds);
        if (result.requestedOutputEndSeconds <= note->outputStartSeconds)
            return {};
        return result;
    }

    inline double sourceTimeAtX (const vocal_editor_view::Layout& layout,
                                 const vocal_editor_view::NoteBlob& note,
                                 double x) noexcept
    {
        if (! layout.viewport.valid() || ! std::isfinite (x)
            || note.outputEndSeconds <= note.outputStartSeconds
            || note.sourceEndSeconds <= note.sourceStartSeconds)
            return note.sourceStartSeconds;
        const double output = layout.viewport.timeAtX (x);
        return std::clamp (vocal_editor_view::sourceAtOutput (
            layout.timeAnchors, output), note.sourceStartSeconds,
            note.sourceEndSeconds);
    }

    inline Intent planSplit (const vocal_editor_view::Layout& layout,
                             int noteId, double x)
    {
        Intent result;
        const auto* note = findNote (layout, noteId);
        if (note == nullptr || ! std::isfinite (x)) return result;
        result.kind = IntentKind::splitNote;
        result.anchorNoteId = noteId;
        result.noteIds = { noteId };
        result.requestedSourceSeconds = sourceTimeAtX (
            layout, *note, x);
        if (result.requestedSourceSeconds <= note->sourceStartSeconds
            || result.requestedSourceSeconds >= note->sourceEndSeconds)
            return {};
        return result;
    }

    inline Intent planSharedBoundary (
        const vocal_editor_view::Layout& layout,
        int leftNoteId, int rightNoteId, double x)
    {
        Intent result;
        const auto* left = findNote (layout, leftNoteId);
        const auto* right = findNote (layout, rightNoteId);
        if (left == nullptr || right == nullptr || leftNoteId == rightNoteId
            || ! std::isfinite (x)
            || std::abs (left->sourceEndSeconds - right->sourceStartSeconds) > 1.0e-8
            || right->outputEndSeconds <= left->outputStartSeconds)
            return result;
        const double source = std::clamp (vocal_editor_view::sourceAtOutput (
            layout.timeAnchors, layout.viewport.timeAtX (x)),
            left->sourceStartSeconds, right->sourceEndSeconds);
        if (source <= left->sourceStartSeconds || source >= right->sourceEndSeconds)
            return result;
        result.kind = IntentKind::moveSharedBoundary;
        result.anchorNoteId = leftNoteId;
        result.noteIds = { leftNoteId, rightNoteId };
        result.requestedSourceSeconds = source;
        return result;
    }

    inline Intent planJoin (const vocal_editor_view::Layout& layout,
                            int leftNoteId, int rightNoteId)
    {
        Intent result;
        if (! layout.ok() || leftNoteId <= 0 || rightNoteId <= 0
            || leftNoteId == rightNoteId)
            return result;
        for (size_t index = 1; index < layout.notes.size(); ++index)
            if (layout.notes[index - 1].noteId == leftNoteId
                && layout.notes[index].noteId == rightNoteId)
            {
                result.kind = IntentKind::joinNotes;
                result.anchorNoteId = leftNoteId;
                result.noteIds = { leftNoteId, rightNoteId };
                return result;
            }
        return result;
    }

    enum class KeyCommand
    {
        pitchUp,
        pitchDown,
        timeLater,
        timeEarlier
    };

    inline Intent planKeyCommand (KeyCommand command, int anchorNoteId,
                                  std::vector<int> selectedNoteIds,
                                  double pitchStepSemitones,
                                  double timeStepSeconds)
    {
        Intent result;
        if (anchorNoteId <= 0 || ! std::isfinite (pitchStepSemitones)
            || ! std::isfinite (timeStepSeconds)
            || pitchStepSemitones <= 0.0 || timeStepSeconds <= 0.0)
            return result;
        result.anchorNoteId = anchorNoteId;
        result.noteIds = normaliseSelection (
            std::move (selectedNoteIds), anchorNoteId);
        if (command == KeyCommand::pitchUp || command == KeyCommand::pitchDown)
        {
            result.kind = IntentKind::transposeSelection;
            result.deltaSemitones = command == KeyCommand::pitchUp
                ? pitchStepSemitones : -pitchStepSemitones;
        }
        else
        {
            result.kind = IntentKind::moveSelection;
            result.deltaSeconds = command == KeyCommand::timeLater
                ? timeStepSeconds : -timeStepSeconds;
        }
        return result;
    }

    inline vocal_editor_view::Rectangle normalisedLasso (
        double startX, double startY, double endX, double endY) noexcept
    {
        if (! std::isfinite (startX) || ! std::isfinite (startY)
            || ! std::isfinite (endX) || ! std::isfinite (endY))
        {
            const auto invalid = std::numeric_limits<double>::quiet_NaN();
            return { invalid, invalid, invalid, invalid };
        }
        return { std::min (startX, endX), std::min (startY, endY),
                 std::abs (endX - startX), std::abs (endY - startY) };
    }
}
