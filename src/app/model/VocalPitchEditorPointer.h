#pragma once

#include "VocalPitchEditorController.h"
#include "VocalPitchEditorFrame.h"
#include "VocalPitchEditorOverlay.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_pointer
{
    struct Update
    {
        vocal_editor_overlay::Overlay overlay;
        vocal_editor_interaction::Intent absoluteIntent;
        uint64_t frameRevision = 0;
        std::vector<int> selectedNoteIds;
        int focusedNoteId = 0;
        bool active = false;
        bool lasso = false;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    struct Finish
    {
        vocal_editor_interaction::Intent intent;
        uint64_t frameRevision = 0;
        std::vector<int> selectedNoteIds;
        int focusedNoteId = 0;
        bool selectionChanged = false;
        bool cancelled = false;
    };

    class Gesture
    {
    public:
        bool synchronise (const vocal_editor_frame::Frame& frame)
        {
            if (! frame.ok())
            {
                cancel();
                controller.clear();
                return false;
            }
            if (! controller.restore (
                    frame.snapshot.layout,
                    frame.snapshot.visibleSelectedNoteIds,
                    frame.focusedNoteId))
            {
                cancel();
                controller.clear();
                return false;
            }
            return true;
        }

        Update begin (const vocal_editor_frame::Frame& frame,
                      double x, double y,
                      vocal_editor_view::SelectionMode mode =
                          vocal_editor_view::SelectionMode::replace)
        {
            cancel();
            if (! synchronise (frame) || ! std::isfinite (x)
                || ! std::isfinite (y))
                return invalidUpdate ("Invalid vocal pointer start.");
            const auto result = controller.pointerDown (
                frame.snapshot.layout, x, y, mode);
            target = result.target;
            startX = x;
            startY = y;
            lassoActive = result.beginLasso;
            selectionMode = mode;
            gestureActive = result.canDrag() || lassoActive;
            selectionBefore = frame.snapshot.visibleSelectedNoteIds;
            return currentUpdate (frame, x, y, 1.0,
                                  frame.snapshot.grid.timeSnapSeconds, false);
        }

        Update update (const vocal_editor_frame::Frame& frame,
                       double x, double y, double pitchStepSemitones,
                       double timeGridSeconds, bool bypassSnap = false)
        {
            if (! frame.ok() || ! gestureActive || ! std::isfinite (x)
                || ! std::isfinite (y))
                return invalidUpdate ("No active vocal pointer gesture.");
            return currentUpdate (frame, x, y, pitchStepSemitones,
                                  timeGridSeconds, bypassSnap);
        }

        Finish finish (const vocal_editor_frame::Frame& frame,
                       double x, double y)
        {
            Finish result;
            if (! frame.ok() || ! gestureActive || ! std::isfinite (x)
                || ! std::isfinite (y))
            {
                result.cancelled = true;
                cancel();
                return result;
            }
            if (lassoActive)
                controller.finishLasso (
                    frame.snapshot.layout, startX, startY, x, y,
                    selectionMode);
            else
                result.intent = latestIntent;
            result.frameRevision = frame.revision;
            result.selectedNoteIds.assign (
                controller.selection().ids().begin(),
                controller.selection().ids().end());
            result.focusedNoteId = controller.focusedNoteId();
            result.selectionChanged = result.selectedNoteIds != selectionBefore;
            cancel();
            return result;
        }

        void cancel() noexcept
        {
            gestureActive = false;
            lassoActive = false;
            target = {};
            latestIntent = {};
            selectionBefore.clear();
            startX = 0.0;
            startY = 0.0;
            selectionMode = vocal_editor_view::SelectionMode::replace;
        }

        bool active() const noexcept { return gestureActive; }
        bool selectingLasso() const noexcept { return lassoActive; }
        const vocal_editor_controller::Controller& selectionController() const noexcept
        {
            return controller;
        }

    private:
        static Update invalidUpdate (std::string error)
        {
            Update result;
            result.invalid = true;
            result.error = std::move (error);
            return result;
        }

        Update currentUpdate (const vocal_editor_frame::Frame& frame,
                              double x, double y,
                              double pitchStepSemitones,
                              double timeGridSeconds, bool bypassSnap)
        {
            Update result;
            result.frameRevision = frame.revision;
            result.active = gestureActive;
            result.lasso = lassoActive;
            result.focusedNoteId = controller.focusedNoteId();
            result.selectedNoteIds.assign (
                controller.selection().ids().begin(),
                controller.selection().ids().end());
            vocal_editor_overlay::Input overlayInput;
            overlayInput.hover = vocal_editor_interaction::targetAt (
                frame.snapshot.layout, x, y);
            if (lassoActive)
            {
                if (std::abs (x - startX) > 1.0e-9
                    && std::abs (y - startY) > 1.0e-9)
                    overlayInput.lasso = vocal_editor_interaction::normalisedLasso (
                        startX, startY, x, y);
            }
            else if (target.zone == vocal_editor_interaction::HitZone::body)
            {
                latestIntent = vocal_editor_interaction::planBodyDrag (
                    frame.snapshot.layout, target.noteId,
                    result.selectedNoteIds, startX, startY, x, y,
                    pitchStepSemitones, timeGridSeconds, bypassSnap);
            }
            else if (target.zone == vocal_editor_interaction::HitZone::rightEdge)
            {
                latestIntent = vocal_editor_interaction::planOutputEndResize (
                    frame.snapshot.layout, target.noteId, x,
                    timeGridSeconds, bypassSnap);
            }
            else if (target.zone == vocal_editor_interaction::HitZone::leftEdge)
            {
                const auto found = std::find_if (
                    frame.snapshot.layout.notes.begin(),
                    frame.snapshot.layout.notes.end(),
                    [this] (const auto& note)
                    {
                        return note.noteId == target.noteId;
                    });
                if (found != frame.snapshot.layout.notes.begin()
                    && found != frame.snapshot.layout.notes.end())
                {
                    const auto& previous = *std::prev (found);
                    latestIntent = vocal_editor_interaction::planSharedBoundary (
                        frame.snapshot.layout, previous.noteId,
                        target.noteId, x);
                }
            }
            overlayInput.previewIntent = latestIntent;
            result.absoluteIntent = latestIntent;
            result.overlay = vocal_editor_overlay::makeOverlay (
                frame, overlayInput);
            if (! result.overlay.ok())
                return invalidUpdate (result.overlay.error);
            return result;
        }

        vocal_editor_controller::Controller controller;
        vocal_editor_interaction::PointerTarget target;
        vocal_editor_interaction::Intent latestIntent;
        std::vector<int> selectionBefore;
        double startX = 0.0;
        double startY = 0.0;
        bool gestureActive = false;
        bool lassoActive = false;
        vocal_editor_view::SelectionMode selectionMode =
            vocal_editor_view::SelectionMode::replace;
    };
}
