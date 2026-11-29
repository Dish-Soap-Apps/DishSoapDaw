#pragma once

#include "VocalEditorWorkflow.h"
#include "../model/VocalPitchEditorViewportInput.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_state
{
    struct Transition
    {
        vocal_editor_frame::Frame frame;
        bool accepted = false;
        bool stateChanged = false;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    class State
    {
    public:
        State (double sourceStartSeconds, double sourceLengthSeconds,
               vocal_editor_view::Viewport viewport,
               std::vector<int> selectedNoteIds = {},
               int focusedNoteId = 0,
               vocal_editor_grid::Options grid = {})
            : sourceStart (sourceStartSeconds), sourceLength (sourceLengthSeconds),
              currentViewport (viewport), selected (std::move (selectedNoteIds)),
              focused (focusedNoteId), gridOptions (grid)
        {
        }

        Transition refresh (VocalEditorSession& session)
        {
            if (liveGestureActive())
                return invalidTransition (
                    "Vocal editor state cannot refresh during a live gesture.");
            const auto compatibility = session.revalidate();
            if (! compatibility.canEdit() || compatibility.fingerprint.isEmpty())
                return invalidTransition (
                    "Vocal editor state cannot refresh an unavailable session.");
            const bool sourceChanged = current.revision != 0
                && sourceFingerprint != compatibility.fingerprint;
            auto nextSelected = selected;
            int nextFocused = focused;
            const auto window = session.resolveWindow (
                sourceStart, sourceLength);
            if (! window.ok())
                return invalidTransition (window.stale
                    ? "Vocal editor state belongs to stale audio."
                    : window.error.toStdString());
            const auto layout = session.editorLayout (
                sourceStart, sourceLength, currentViewport);
            if (! layout.ok()) return invalidTransition (layout.error);

            if (sourceChanged)
            {
                nextSelected.clear();
                nextFocused = 0;
            }
            else
            {
                const auto noteExists = [&window] (int id)
                {
                    return std::any_of (
                        window.analysis.notes.begin(),
                        window.analysis.notes.end(),
                        [id] (const auto& note) { return note.id == id; });
                };
                nextSelected.erase (std::remove_if (
                    nextSelected.begin(), nextSelected.end(),
                    [&noteExists] (int id) { return ! noteExists (id); }),
                    nextSelected.end());
            }

            nextFocused = focusForLayout (
                layout, nextSelected, nextFocused);

            auto next = session.editorFrame (
                sourceStart, sourceLength, currentViewport,
                nextSelected, nextFocused, gridOptions);
            if (! next.ok()) return invalidTransition (next.error);

            Transition result;
            result.accepted = true;
            result.stateChanged = sourceChanged || current.revision == 0
                || current.revision != next.revision;
            current = std::move (next);
            selected = current.snapshot.inspector.noteIds;
            focused = current.focusedNoteId;
            sourceFingerprint = compatibility.fingerprint;
            result.frame = current;
            return result;
        }

        Transition setGrid (vocal_editor_grid::Options grid,
                            VocalEditorSession& session)
        {
            if (! grid.valid() || grid.scaleRoot < 0 || grid.scaleRoot > 11
                || grid.scaleMode < 0 || grid.scaleMode > 7 || liveGestureActive())
                return invalidTransition ("Invalid vocal editor scale grid.");
            const auto previous = gridOptions;
            gridOptions = grid;
            auto result = refresh (session);
            if (! result.ok() || ! result.accepted) gridOptions = previous;
            return result;
        }

        Transition refreshAfterRecovery (VocalEditorSession& session)
        {
            const auto previousSelected = selected;
            const int previousFocused = focused;
            selected.clear();
            focused = 0;
            auto result = refresh (session);
            if (! result.ok())
            {
                selected = previousSelected;
                focused = previousFocused;
            }
            return result;
        }

        Transition reconcileViewport (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_viewport_input::Result& viewportResult,
            VocalEditorSession& session)
        {
            if (liveGestureActive() || current.revision == 0
                || ! current.ok() || ! sourceFrame.ok()
                || sourceFrame.revision != current.revision
                || ! sessionMatchesSource (session))
                return invalidTransition (
                    "Vocal viewport state reconciliation belongs to another frame.");
            if (! viewportResult.ok())
                return invalidTransition (viewportResult.error);
            if (! viewportResult.accepted)
            {
                Transition result;
                result.frame = current;
                result.error = viewportResult.error;
                return result;
            }
            if (! viewportResult.viewport.has_value()
                || ! viewportResult.viewport->valid())
                return invalidTransition (
                    "Vocal viewport workflow returned no valid viewport.");

            const bool changed = ! sameViewport (
                currentViewport, *viewportResult.viewport);
            if (viewportResult.changed != changed
                || viewportResult.frameNeedsRefresh != changed)
                return invalidTransition (
                    "Vocal viewport workflow returned inconsistent refresh state.");
            if (! changed)
            {
                Transition result;
                result.frame = current;
                result.accepted = true;
                return result;
            }

            const auto compatibility = session.revalidate();
            if (! compatibility.canEdit())
                return invalidTransition (
                    "Vocal viewport cannot refresh an unavailable session.");
            const auto layout = session.editorLayout (
                sourceStart, sourceLength, *viewportResult.viewport);
            if (! layout.ok()) return invalidTransition (layout.error);
            const int nextFocused = focusForLayout (
                layout, selected, focused);
            auto next = session.editorFrame (
                sourceStart, sourceLength, *viewportResult.viewport,
                selected, nextFocused, gridOptions);
            if (! next.ok()) return invalidTransition (next.error);

            Transition result;
            result.accepted = true;
            result.stateChanged = current.revision != next.revision;
            currentViewport = next.snapshot.layout.viewport;
            current = std::move (next);
            selected = current.snapshot.inspector.noteIds;
            focused = current.focusedNoteId;
            result.frame = current;
            return result;
        }

        Transition reconcile (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_workflow::Result& workflow,
            VocalEditorSession& session)
        {
            if (liveGestureActive() || current.revision == 0
                || ! current.ok() || ! sourceFrame.ok()
                || sourceFrame.revision != current.revision
                || workflow.sourceFrameRevision != sourceFrame.revision
                || ! sessionMatchesSource (session))
                return invalidTransition (
                    "Vocal editor state reconciliation belongs to another frame.");
            if (! workflow.ok()) return invalidTransition (workflow.error);
            if (! workflow.accepted)
            {
                Transition result;
                result.frame = current;
                result.error = workflow.error;
                return result;
            }
            if (! validSelectionPayload (workflow))
                return invalidTransition (
                    "Vocal editor workflow returned invalid selection state.");
            if (workflow.viewport.has_value()
                && ! workflow.viewport->valid())
                return invalidTransition (
                    "Vocal editor workflow returned an invalid viewport.");

            auto nextViewport = workflow.viewport.value_or (currentViewport);
            auto nextSelected = workflow.selectionProvided
                ? workflow.selectedNoteIds : selected;
            const int nextFocused = workflow.selectionProvided
                ? workflow.focusedNoteId : focused;
            const bool localChange = ! sameViewport (
                    nextViewport, currentViewport)
                || nextSelected != selected || nextFocused != focused;
            if (! workflow.frameNeedsRefresh
                && (workflow.changed || localChange))
                return invalidTransition (
                    "Vocal editor workflow omitted a required frame refresh.");

            if (! workflow.frameNeedsRefresh)
            {
                Transition result;
                result.frame = current;
                result.accepted = true;
                return result;
            }

            auto next = session.editorFrame (
                sourceStart, sourceLength, nextViewport,
                nextSelected, nextFocused, gridOptions);
            if (! next.ok()) return invalidTransition (next.error);

            Transition result;
            result.accepted = true;
            result.stateChanged = current.revision != next.revision;
            currentViewport = nextViewport;
            current = std::move (next);
            selected = current.snapshot.inspector.noteIds;
            focused = current.focusedNoteId;
            result.frame = current;
            return result;
        }

        Transition reconcileAutomaticApply (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_workflow::AutomaticApplyResult& automatic,
            VocalEditorSession& session)
        {
            if (liveGestureActive() || current.revision == 0
                || ! current.ok() || ! sourceFrame.ok()
                || sourceFrame.revision != current.revision
                || automatic.sourceFrameRevision != sourceFrame.revision
                || ! sessionMatchesSource (session))
                return invalidTransition (
                    "Automatic vocal state reconciliation belongs to another frame.");
            if (! automatic.ok()) return invalidTransition (automatic.error);
            if (! automatic.accepted)
            {
                Transition result;
                result.frame = current;
                result.error = automatic.error;
                return result;
            }
            if (! automatic.frameNeedsRefresh
                || automatic.changed
                    != (automatic.correction.changedNotes > 0))
                return invalidTransition (
                    "Automatic vocal workflow returned inconsistent refresh state.");

            const auto compatibility = session.revalidate();
            if (! compatibility.canEdit())
                return invalidTransition (
                    "Automatic vocal state cannot refresh an unavailable session.");
            const auto layout = session.editorLayout (
                sourceStart, sourceLength, currentViewport);
            if (! layout.ok()) return invalidTransition (layout.error);
            const int nextFocused = focusForLayout (
                layout, selected, focused);
            auto next = session.editorFrame (
                sourceStart, sourceLength, currentViewport,
                selected, nextFocused, gridOptions);
            if (! next.ok()) return invalidTransition (next.error);

            Transition result;
            result.accepted = true;
            result.stateChanged = current.revision != next.revision;
            current = std::move (next);
            selected = current.snapshot.inspector.noteIds;
            focused = current.focusedNoteId;
            result.frame = current;
            return result;
        }

        Transition retargetWindow (
            double nextSourceStart, double nextSourceLength,
            vocal_editor_view::Viewport nextViewport,
            VocalEditorSession& session)
        {
            const double nextSourceEnd = nextSourceStart + nextSourceLength;
            if (liveGestureActive() || current.revision == 0 || ! current.ok()
                || ! sessionMatchesSource (session)
                || ! std::isfinite (nextSourceStart)
                || ! std::isfinite (nextSourceLength)
                || ! std::isfinite (nextSourceEnd)
                || nextSourceStart < 0.0 || nextSourceLength <= 0.0
                || nextSourceEnd <= nextSourceStart || ! nextViewport.valid())
                return invalidTransition (
                    "Invalid vocal editor source-window retarget.");
            const auto compatibility = session.revalidate();
            if (! compatibility.canEdit() || ! sessionMatchesSource (session))
                return invalidTransition (
                    "Vocal source window cannot retarget an unavailable session.");
            const auto window = session.resolveWindow (
                nextSourceStart, nextSourceLength);
            if (! window.ok())
                return invalidTransition (window.stale
                    ? "Vocal source-window retarget belongs to stale audio."
                    : window.error.toStdString());

            auto nextSelected = selected;
            const auto noteExists = [&window] (int id)
            {
                return std::any_of (
                    window.analysis.notes.begin(), window.analysis.notes.end(),
                    [id] (const auto& note) { return note.id == id; });
            };
            nextSelected.erase (std::remove_if (
                nextSelected.begin(), nextSelected.end(),
                [&noteExists] (int id) { return ! noteExists (id); }),
                nextSelected.end());
            const auto layout = session.editorLayout (
                nextSourceStart, nextSourceLength, nextViewport);
            if (! layout.ok()) return invalidTransition (layout.error);
            const int nextFocused = focusForLayout (
                layout, nextSelected, focused);
            auto next = session.editorFrame (
                nextSourceStart, nextSourceLength, nextViewport,
                nextSelected, nextFocused, gridOptions);
            if (! next.ok()) return invalidTransition (next.error);

            const bool windowChanged =
                std::abs (sourceStart - nextSourceStart) > 1.0e-9
                || std::abs (sourceLength - nextSourceLength) > 1.0e-9
                || ! sameViewport (currentViewport, nextViewport);
            Transition result;
            result.accepted = true;
            result.stateChanged = windowChanged
                || current.revision != next.revision;
            sourceStart = nextSourceStart;
            sourceLength = nextSourceLength;
            currentViewport = next.snapshot.layout.viewport;
            current = std::move (next);
            selected = current.snapshot.inspector.noteIds;
            focused = current.focusedNoteId;
            result.frame = current;
            return result;
        }

        Transition beginLiveGesture (
            const vocal_editor_frame::Frame& sourceFrame,
            const VocalEditorSession& session)
        {
            if (liveGestureActive() || current.revision == 0
                || ! current.ok() || ! sourceFrame.ok()
                || sourceFrame.revision != current.revision
                || ! sessionMatchesSource (session))
                return invalidTransition (
                    "Live vocal gesture belongs to another editor state.");
            liveGestureRevision = sourceFrame.revision;
            liveGestureRefreshPending = false;
            liveGestureSelected = selected;
            liveGestureFocused = focused;
            Transition result;
            result.frame = current;
            result.accepted = true;
            return result;
        }

        Transition acceptLiveGestureUpdate (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_workflow::Result& workflow,
            const VocalEditorSession& session)
        {
            if (! validLiveGestureOutcome (
                    sourceFrame, workflow, session))
                return invalidTransition (
                    "Live vocal update does not match its gesture frame.");
            if (! workflow.accepted)
            {
                Transition result;
                result.frame = current;
                result.error = workflow.error;
                return result;
            }
            if (! workflow.selectionProvided
                || ! validSelectionPayload (workflow)
                || workflow.viewport.has_value()
                || workflow.auditionRequested
                || (workflow.changed && ! workflow.frameNeedsRefresh))
                return invalidTransition (
                    "Live vocal update returned inconsistent state.");

            liveGestureRefreshPending = liveGestureRefreshPending
                || workflow.frameNeedsRefresh;
            liveGestureSelected = workflow.selectedNoteIds;
            liveGestureFocused = workflow.focusedNoteId;
            Transition result;
            result.frame = current;
            result.accepted = true;
            return result;
        }

        Transition finishLiveGesture (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_workflow::Result& workflow,
            VocalEditorSession& session)
        {
            const auto accepted = acceptLiveGestureUpdate (
                sourceFrame, workflow, session);
            if (! accepted.ok() || ! accepted.accepted) return accepted;
            return completeLiveGesture (session);
        }

        Transition cancelLiveGesture (VocalEditorSession& session)
        {
            if (! liveGestureActive())
                return invalidTransition ("No live vocal gesture is active.");
            return completeLiveGesture (session);
        }

        bool liveGestureActive() const noexcept
        {
            return liveGestureRevision != 0;
        }

        bool liveGestureRefreshPendingNow() const noexcept
        {
            return liveGestureRefreshPending;
        }

        const vocal_editor_frame::Frame& frame() const noexcept
        {
            return current;
        }

        const vocal_editor_view::Viewport& viewport() const noexcept
        {
            return currentViewport;
        }

        const std::vector<int>& selectedNoteIds() const noexcept
        {
            return selected;
        }

        int focusedNoteId() const noexcept { return focused; }

        double sourceStartSeconds() const noexcept { return sourceStart; }
        double sourceLengthSeconds() const noexcept { return sourceLength; }

        const juce::String& fingerprint() const noexcept
        {
            return sourceFingerprint;
        }

    private:
        bool validLiveGestureOutcome (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_workflow::Result& workflow,
            const VocalEditorSession& session) const noexcept
        {
            return liveGestureActive() && current.ok() && sourceFrame.ok()
                && sourceFrame.revision == liveGestureRevision
                && sourceFrame.revision == current.revision
                && workflow.ok() && workflow.continuousPointerDrag
                && workflow.sourceFrameRevision == liveGestureRevision
                && sessionMatchesSource (session);
        }

        Transition completeLiveGesture (VocalEditorSession& session)
        {
            if (! liveGestureRefreshPending)
            {
                clearLiveGesture();
                Transition result;
                result.frame = current;
                result.accepted = true;
                return result;
            }
            const auto compatibility = session.revalidate();
            if (! compatibility.canEdit() || ! sessionMatchesSource (session))
                return invalidTransition (
                    "Live vocal gesture cannot refresh an unavailable session.");
            const auto layout = session.editorLayout (
                sourceStart, sourceLength, currentViewport);
            if (! layout.ok()) return invalidTransition (layout.error);
            const int nextFocused = focusForLayout (
                layout, liveGestureSelected, liveGestureFocused);
            auto next = session.editorFrame (
                sourceStart, sourceLength, currentViewport,
                liveGestureSelected, nextFocused, gridOptions);
            if (! next.ok()) return invalidTransition (next.error);

            Transition result;
            result.accepted = true;
            result.stateChanged = current.revision != next.revision;
            current = std::move (next);
            selected = current.snapshot.inspector.noteIds;
            focused = current.focusedNoteId;
            clearLiveGesture();
            result.frame = current;
            return result;
        }

        void clearLiveGesture()
        {
            liveGestureRevision = 0;
            liveGestureRefreshPending = false;
            liveGestureSelected.clear();
            liveGestureFocused = 0;
        }

        bool sessionMatchesSource (
            const VocalEditorSession& session) const noexcept
        {
            const auto snapshot = session.snapshot();
            return sourceFingerprint.isNotEmpty()
                && snapshot.fingerprint == sourceFingerprint;
        }

        static int focusForLayout (
            const vocal_editor_view::Layout& layout,
            const std::vector<int>& selectedNoteIds,
            int requestedFocus)
        {
            if (std::any_of (layout.notes.begin(), layout.notes.end(),
                    [requestedFocus] (const auto& note)
                    {
                        return note.noteId == requestedFocus;
                    }))
                return requestedFocus;
            for (const int id :
                 vocal_editor_controller::navigationOrder (layout))
                if (std::binary_search (
                        selectedNoteIds.begin(), selectedNoteIds.end(), id))
                    return id;
            return 0;
        }

        static bool sameViewport (
            const vocal_editor_view::Viewport& left,
            const vocal_editor_view::Viewport& right) noexcept
        {
            return std::abs (left.startSeconds - right.startSeconds) <= 1.0e-9
                && std::abs (left.endSeconds - right.endSeconds) <= 1.0e-9
                && std::abs (left.lowestMidi - right.lowestMidi) <= 1.0e-6f
                && std::abs (left.highestMidi - right.highestMidi) <= 1.0e-6f
                && std::abs (left.widthPixels - right.widthPixels) <= 1.0e-9
                && std::abs (left.heightPixels - right.heightPixels) <= 1.0e-9;
        }

        static bool validSelectionPayload (
            const vocal_editor_workflow::Result& workflow) noexcept
        {
            if (! workflow.selectionProvided)
                return workflow.selectedNoteIds.empty()
                    && workflow.focusedNoteId == 0;
            const auto& ids = workflow.selectedNoteIds;
            if (! std::is_sorted (ids.begin(), ids.end())
                || std::adjacent_find (ids.begin(), ids.end()) != ids.end()
                || std::any_of (ids.begin(), ids.end(),
                    [] (int id) { return id <= 0; }))
                return false;
            return ids.empty() ? workflow.focusedNoteId == 0
                : std::binary_search (
                    ids.begin(), ids.end(), workflow.focusedNoteId);
        }

        Transition invalidTransition (std::string error) const
        {
            Transition result;
            result.frame = current;
            result.invalid = true;
            result.error = std::move (error);
            return result;
        }

        double sourceStart = 0.0;
        double sourceLength = 0.0;
        vocal_editor_view::Viewport currentViewport;
        std::vector<int> selected;
        int focused = 0;
        vocal_editor_grid::Options gridOptions;
        vocal_editor_frame::Frame current;
        juce::String sourceFingerprint;
        uint64_t liveGestureRevision = 0;
        bool liveGestureRefreshPending = false;
        std::vector<int> liveGestureSelected;
        int liveGestureFocused = 0;
    };
}
