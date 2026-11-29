#pragma once

#include "VocalEditorState.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_runtime
{
    struct WorkflowDispatch
    {
        vocal_editor_workflow::Result workflow;
        vocal_editor_state::Transition transition;

        bool ok() const noexcept
        {
            return workflow.ok() && transition.ok();
        }
    };

    using InspectorDispatch = WorkflowDispatch;

    struct CommandDispatch
    {
        vocal_editor_keyboard::Request request;
        WorkflowDispatch dispatch;

        bool ok() const noexcept
        {
            return request.enabled() && dispatch.ok();
        }
    };

    struct InspectorControlDispatch
    {
        vocal_editor_workflow::InspectorRequest request;
        InspectorDispatch dispatch;

        bool ok() const noexcept
        {
            return request.enabled() && dispatch.ok();
        }
    };

    struct AutomaticDispatch
    {
        vocal_editor_workflow::AutomaticApplyResult workflow;
        vocal_editor_state::Transition transition;

        bool ok() const noexcept
        {
            return workflow.ok() && transition.ok();
        }
    };

    struct AutomaticApplyDispatch
    {
        vocal_editor_workflow::AutomaticApplyRequest request;
        AutomaticDispatch dispatch;

        bool ok() const noexcept
        {
            return request.enabled() && dispatch.ok();
        }
    };

    struct AutomaticAuditionDispatch
    {
        vocal_editor_keyboard::Request request;
        vocal_editor_workflow::AuditionResult audition;

        bool ok() const noexcept
        {
            return request.enabled() && audition.ok();
        }
    };

    struct RecoveryDispatch
    {
        vocal_editor_workflow::RecoveryRequest request;
        vocal_editor_workflow::RecoveryResult workflow;
        vocal_editor_state::Transition transition;

        bool ok() const noexcept
        {
            return request.enabled() && workflow.ok() && transition.ok();
        }
    };

    struct ViewportDispatch
    {
        vocal_editor_viewport_input::Result viewport;
        vocal_editor_state::Transition transition;

        bool ok() const noexcept
        {
            return viewport.ok() && transition.ok();
        }
    };

    struct ViewportInputDispatch
    {
        vocal_editor_viewport_input::Request request;
        ViewportDispatch dispatch;

        bool ok() const noexcept
        {
            return request.enabled() && dispatch.ok();
        }
    };

    struct WindowRequest
    {
        uint64_t frameRevision = 0;
        double sourceStartSeconds = 0.0;
        double sourceLengthSeconds = 0.0;
        vocal_editor_view::Viewport viewport;
        std::string label = "Change vocal editor source window";
        bool invalid = false;
        std::string error;

        bool enabled() const noexcept
        {
            return ! invalid && frameRevision != 0;
        }
    };

    struct WindowDispatch
    {
        WindowRequest request;
        vocal_editor_state::Transition transition;

        bool ok() const noexcept
        {
            return request.enabled() && transition.ok();
        }
    };

    struct PointerDispatch
    {
        vocal_editor_workflow::Result workflow;
        vocal_editor_state::Transition transition;
        bool liveLeaseStarted = false;
        bool transactionStarted = false;

        bool ok() const noexcept
        {
            return workflow.ok() && transition.ok();
        }
    };

    struct PointerAbort
    {
        vocal_editor_state::Transition transition;
        bool rolledBack = false;

        bool ok() const noexcept { return transition.ok(); }
    };

    struct HistoryDispatch
    {
        vocal_editor_state::Transition transition;
        bool historyChanged = false;
        bool refreshDeferred = false;
        bool redo = false;

        bool ok() const noexcept
        {
            return historyChanged
                && (transition.ok() || refreshDeferred);
        }
    };

    inline bool validOptions (
        const vocal_editor_workflow::Options& options) noexcept
    {
        using Snap = vocal_project::PitchSnapMode;
        const auto& commands = options.commands;
        const bool snapValid = commands.pitchSnap == Snap::none
            || commands.pitchSnap == Snap::chromatic
            || commands.pitchSnap == Snap::projectScale;
        return std::isfinite (commands.clipDurationSeconds)
            && commands.clipDurationSeconds >= 0.0
            && snapValid
            && commands.scaleRoot >= 0 && commands.scaleRoot <= 11
            && commands.scaleMode >= 0 && commands.scaleMode <= 7
            && options.viewport.valid()
            && std::isfinite (options.fitTimePaddingSeconds)
            && options.fitTimePaddingSeconds >= 0.0
            && std::isfinite (options.fitPitchPaddingSemitones)
            && options.fitPitchPaddingSemitones >= 0.0f;
    }

    inline vocal_editor_view::Viewport canonicalViewport (
        vocal_editor_view::Viewport viewport,
        const vocal_editor_viewport::Limits& limits)
    {
        const auto canonical = vocal_editor_viewport::clamp (
            viewport, limits);
        return canonical.value_or (viewport);
    }

    class Runtime
    {
    public:
        Runtime (double sourceStartSeconds, double sourceLengthSeconds,
                 vocal_editor_view::Viewport viewport,
                 std::vector<int> selectedNoteIds = {},
                 int focusedNoteId = 0,
                 vocal_editor_workflow::Options options = {})
            : editorState (sourceStartSeconds, sourceLengthSeconds,
                           canonicalViewport (viewport, options.viewport),
                           std::move (selectedNoteIds), focusedNoteId,
                           { 48.0, 180.0, options.commands.scaleRoot,
                             options.commands.pitchSnap == vocal_project::PitchSnapMode::projectScale
                                 ? options.commands.scaleMode : 0 }),
              workflowOptions (options)
        {
        }

        vocal_editor_state::Transition initialize (VocalEditorSession& session)
        {
            if (! validOptions (workflowOptions))
                return invalidTransition (
                    editorState.frame(),
                    "Invalid vocal editor runtime configuration.");
            if ((editorState.frame().revision != 0
                    && ! sessionMatchesBoundSource (session))
                || (editorState.frame().revision == 0
                    && hasBoundSessionIdentity()
                    && ! sessionMatchesPreparedSession (session)))
                return invalidTransition (
                    editorState.frame(), sessionIdentityError());
            auto result = editorState.refresh (session);
            if (result.ok() && result.accepted)
            {
                bindSessionIdentity (session);
                historyRefreshDeferred = false;
            }
            else if (editorState.frame().revision == 0
                && ! hasBoundSessionIdentity()
                && vocal_editor_workflow::requestForStaleRecovery (
                    session).enabled())
            {
                bindSessionIdentity (session);
                historyRefreshDeferred = false;
            }
            return result;
        }

        vocal_editor_state::Transition synchronize (
            VocalEditorSession& session)
        {
            if (! validOptions (workflowOptions))
                return invalidTransition (
                    editorState.frame(),
                    "Invalid vocal editor runtime configuration.");
            if (! sessionMatchesBoundSource (session))
                return invalidTransition (
                    editorState.frame(), sessionIdentityError());
            auto result = editorState.refresh (session);
            if (result.ok() && result.accepted)
            {
                bindSessionIdentity (session);
                historyRefreshDeferred = false;
            }
            return result;
        }

        HistoryDispatch undo (
            juce::UndoManager& undoManager, VocalEditorSession& session)
        {
            return dispatchHistory (undoManager, session, false);
        }

        HistoryDispatch redo (
            juce::UndoManager& undoManager, VocalEditorSession& session)
        {
            return dispatchHistory (undoManager, session, true);
        }

        WorkflowDispatch dispatch (
            const vocal_editor_keyboard::Request& request,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            const auto sourceFrame = editorState.frame();
            if (! sessionMatchesState (session))
                return invalidWorkflowDispatch (
                    sourceFrame, sessionIdentityError());
            if (editorState.liveGestureActive())
                return invalidWorkflowDispatch (
                    sourceFrame, liveGestureExclusionError());
            return dispatchFromFrame (sourceFrame, request, session, undo);
        }

        CommandDispatch execute (
            vocal_editor_keyboard::Command command,
            VocalEditorSession& session, juce::UndoManager* undo,
            double pitchStepSemitones = 1.0,
            double timeStepSeconds = 0.01)
        {
            const auto sourceFrame = editorState.frame();
            CommandDispatch result;
            result.request = vocal_editor_keyboard::plan (
                sourceFrame, command, pitchStepSemitones, timeStepSeconds);
            if (! sessionMatchesState (session))
            {
                result.dispatch = invalidWorkflowDispatch (
                    sourceFrame, sessionIdentityError());
                return result;
            }
            if (editorState.liveGestureActive())
            {
                result.dispatch = invalidWorkflowDispatch (
                    sourceFrame, liveGestureExclusionError());
                return result;
            }
            if (! result.request.enabled())
            {
                const auto error = ! result.request.error.empty()
                    ? result.request.error
                    : ! result.request.disabledReason.empty()
                        ? result.request.disabledReason
                        : "Vocal editor command is disabled.";
                result.dispatch.workflow.invalid = true;
                result.dispatch.workflow.error = error;
                result.dispatch.transition = invalidTransition (
                    sourceFrame, error);
                return result;
            }
            if (undo != nullptr && mutatesProject (result.request.kind))
                undo->beginNewTransaction (result.request.label);
            result.dispatch = dispatchFromFrame (
                sourceFrame, result.request, session, undo);
            return result;
        }

        InspectorDispatch dispatchInspector (
            const vocal_editor_workflow::InspectorRequest& request,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            const auto sourceFrame = editorState.frame();
            if (! sessionMatchesState (session))
                return invalidWorkflowDispatch (
                    sourceFrame, sessionIdentityError());
            if (editorState.liveGestureActive())
                return invalidWorkflowDispatch (
                    sourceFrame, liveGestureExclusionError());
            return dispatchInspectorFromFrame (
                sourceFrame, request, session, undo);
        }

        InspectorControlDispatch executeInspectorControls (
            vocal_project::NoteControlPatch patch,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            const auto sourceFrame = editorState.frame();
            InspectorControlDispatch result;
            result.request =
                vocal_editor_workflow::requestForInspectorControls (
                    sourceFrame, std::move (patch));
            if (! sessionMatchesState (session))
            {
                result.dispatch = invalidWorkflowDispatch (
                    sourceFrame, sessionIdentityError());
                return result;
            }
            if (editorState.liveGestureActive())
            {
                result.dispatch = invalidWorkflowDispatch (
                    sourceFrame, liveGestureExclusionError());
                return result;
            }
            if (! result.request.enabled())
            {
                const auto error = failureReason (
                    result.request.error, result.request.disabledReason,
                    "Vocal inspector controls are disabled.");
                result.dispatch.workflow.invalid = true;
                result.dispatch.workflow.error = error;
                result.dispatch.transition = invalidTransition (
                    sourceFrame, error);
                return result;
            }
            if (undo != nullptr)
                undo->beginNewTransaction (result.request.label);
            result.dispatch = dispatchInspectorFromFrame (
                sourceFrame, result.request, session, undo);
            return result;
        }

        AutomaticDispatch dispatchAutomaticApply (
            const vocal_editor_workflow::AutomaticApplyRequest& request,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            const auto sourceFrame = editorState.frame();
            if (! sessionMatchesState (session))
                return invalidAutomaticDispatch (
                    sourceFrame, sessionIdentityError());
            if (editorState.liveGestureActive())
                return invalidAutomaticDispatch (
                    sourceFrame, liveGestureExclusionError());
            return dispatchAutomaticFromFrame (
                sourceFrame, request, session, undo);
        }

        AutomaticApplyDispatch executeAutomaticApply (
            vocal_project::AutomaticCorrectionOptions options,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            const auto sourceFrame = editorState.frame();
            AutomaticApplyDispatch result;
            result.request =
                vocal_editor_workflow::requestForAutomaticApply (
                    sourceFrame, options);
            if (! sessionMatchesState (session))
            {
                result.dispatch = invalidAutomaticDispatch (
                    sourceFrame, sessionIdentityError());
                return result;
            }
            if (editorState.liveGestureActive())
            {
                result.dispatch = invalidAutomaticDispatch (
                    sourceFrame, liveGestureExclusionError());
                return result;
            }
            if (! result.request.enabled())
            {
                const auto error = failureReason (
                    result.request.error, result.request.disabledReason,
                    "Automatic vocal correction is disabled.");
                result.dispatch.workflow.invalid = true;
                result.dispatch.workflow.error = error;
                result.dispatch.transition = invalidTransition (
                    sourceFrame, error);
                return result;
            }
            if (undo != nullptr)
                undo->beginNewTransaction (result.request.label);
            result.dispatch = dispatchAutomaticFromFrame (
                sourceFrame, result.request, session, undo);
            return result;
        }

        AutomaticAuditionDispatch auditionAutomatic (
            const juce::AudioBuffer<float>& decodedWindow,
            double sampleRate, VocalEditorSession& session,
            vocal_project::AutomaticCorrectionOptions correctionOptions = {},
            dsp::vocal::RenderOptions renderOptions = {})
        {
            const auto sourceFrame = editorState.frame();
            AutomaticAuditionDispatch result;
            result.request = vocal_editor_keyboard::plan (
                sourceFrame,
                vocal_editor_keyboard::Command::automaticAudition);
            if (! sessionMatchesState (session))
            {
                result.audition = vocal_editor_workflow::invalidAudition (
                    decodedWindow, sessionIdentityError());
                return result;
            }
            if (editorState.liveGestureActive())
            {
                result.audition = vocal_editor_workflow::invalidAudition (
                    decodedWindow, liveGestureExclusionError());
                return result;
            }
            const auto sessionState = session.snapshot();
            const double expectedSamples =
                editorState.sourceLengthSeconds() * sampleRate;
            if (std::isfinite (sampleRate) && sampleRate > 0.0
                && decodedWindow.getNumSamples() > 0
                && (sessionState.analysis == nullptr
                    || ! sameDoubleIdentity (
                        sessionState.analysis->sampleRate, sampleRate)
                    || ! std::isfinite (expectedSamples)
                    || std::abs (expectedSamples
                        - decodedWindow.getNumSamples()) > 1.0))
            {
                result.audition = vocal_editor_workflow::invalidAudition (
                    decodedWindow,
                    "Automatic vocal audition audio does not match its editor window.");
                return result;
            }
            result.audition =
                vocal_editor_workflow::renderAutomaticAudition (
                    sourceFrame, result.request, session,
                    decodedWindow, sampleRate,
                    editorState.sourceStartSeconds(),
                    correctionOptions, renderOptions);
            return result;
        }

        RecoveryDispatch dispatchRecovery (
            const vocal_editor_workflow::RecoveryRequest& request,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            RecoveryDispatch result;
            result.request = request;
            if (! sessionMatchesRecoverySession (session))
                return invalidRecoveryDispatch (
                    std::move (result), sessionIdentityError());
            if (editorState.liveGestureActive())
                return invalidRecoveryDispatch (
                    std::move (result),
                    "Stale vocal recovery cannot run during a live gesture.");
            result.workflow = vocal_editor_workflow::dispatchStaleRecovery (
                result.request, session, undo);
            result.transition = reconcileRecovery (
                result.workflow, session);
            return result;
        }

        RecoveryDispatch executeStaleRecovery (
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            RecoveryDispatch result;
            result.request =
                vocal_editor_workflow::requestForStaleRecovery (session);
            if (! sessionMatchesRecoverySession (session))
                return invalidRecoveryDispatch (
                    std::move (result), sessionIdentityError());
            if (editorState.liveGestureActive())
                return invalidRecoveryDispatch (
                    std::move (result),
                    "Stale vocal recovery cannot run during a live gesture.");
            if (! result.request.enabled())
            {
                const auto error = failureReason (
                    result.request.error, result.request.disabledReason,
                    "Stale vocal recovery is disabled.");
                return invalidRecoveryDispatch (
                    std::move (result), error);
            }
            if (undo != nullptr)
                undo->beginNewTransaction (result.request.label);
            result.workflow = vocal_editor_workflow::dispatchStaleRecovery (
                result.request, session, undo);
            result.transition = reconcileRecovery (
                result.workflow, session);
            return result;
        }

        ViewportDispatch dispatchViewport (
            const vocal_editor_viewport_input::Request& request,
            VocalEditorSession& session)
        {
            const auto sourceFrame = editorState.frame();
            if (! sessionMatchesState (session))
                return invalidViewportDispatch (
                    sourceFrame, sessionIdentityError());
            if (editorState.liveGestureActive())
                return invalidViewportDispatch (
                    sourceFrame, liveGestureExclusionError());
            return dispatchViewportFromFrame (
                sourceFrame, request, session);
        }

        ViewportInputDispatch panViewport (
            double deltaX, double deltaY, VocalEditorSession& session)
        {
            const auto sourceFrame = editorState.frame();
            return executeViewportRequest (
                sourceFrame,
                vocal_editor_viewport_input::panPixels (
                    sourceFrame, deltaX, deltaY),
                session);
        }

        ViewportInputDispatch zoomViewportTime (
            double anchorX, double factor, VocalEditorSession& session)
        {
            const auto sourceFrame = editorState.frame();
            return executeViewportRequest (
                sourceFrame,
                vocal_editor_viewport_input::zoomTime (
                    sourceFrame, anchorX, factor),
                session);
        }

        ViewportInputDispatch zoomViewportPitch (
            double anchorY, double factor, VocalEditorSession& session)
        {
            const auto sourceFrame = editorState.frame();
            return executeViewportRequest (
                sourceFrame,
                vocal_editor_viewport_input::zoomPitch (
                    sourceFrame, anchorY, factor),
                session);
        }

        WindowDispatch dispatchWindow (
            const WindowRequest& request, VocalEditorSession& session)
        {
            const auto sourceFrame = editorState.frame();
            return dispatchWindowFromFrame (
                sourceFrame, request, session);
        }

        WindowDispatch retargetWindow (
            double sourceStartSeconds, double sourceLengthSeconds,
            vocal_editor_view::Viewport viewport,
            VocalEditorSession& session)
        {
            const auto sourceFrame = editorState.frame();
            const double sourceEndSeconds =
                sourceStartSeconds + sourceLengthSeconds;
            WindowRequest request;
            request.frameRevision = sourceFrame.revision;
            request.sourceStartSeconds = sourceStartSeconds;
            request.sourceLengthSeconds = sourceLengthSeconds;
            request.viewport = viewport;
            if (! sourceFrame.ok()
                || ! std::isfinite (sourceStartSeconds)
                || ! std::isfinite (sourceLengthSeconds)
                || ! std::isfinite (sourceEndSeconds)
                || sourceStartSeconds < 0.0
                || sourceLengthSeconds <= 0.0
                || sourceEndSeconds <= sourceStartSeconds
                || ! viewport.valid())
            {
                request.invalid = true;
                request.error = ! sourceFrame.ok() ? sourceFrame.error
                    : "Invalid vocal editor source-window request.";
            }
            return dispatchWindowFromFrame (
                sourceFrame, request, session);
        }

        PointerDispatch dispatchPointerBegin (
            const vocal_editor_pointer::Update& begin,
            VocalEditorSession& session)
        {
            const auto sourceFrame = editorState.frame();
            if (! sessionMatchesState (session))
                return invalidPointerDispatch (
                    sourceFrame, sessionIdentityError());
            if (editorState.liveGestureActive())
                return invalidPointerDispatch (
                    sourceFrame, liveGestureExclusionError());
            PointerDispatch result;
            result.workflow = vocal_editor_workflow::dispatchPointerBegin (
                sourceFrame, begin, session, workflowOptions);
            result.transition = reconcileWorkflow (
                sourceFrame, result.workflow, session);
            const bool bodyDrag = result.ok() && result.workflow.accepted
                && begin.active && ! begin.lasso
                && begin.overlay.hover.zone
                    == vocal_editor_interaction::HitZone::body;
            if (bodyDrag)
            {
                const auto lease = editorState.beginLiveGesture (
                    editorState.frame(), session);
                if (! lease.ok() || ! lease.accepted)
                    result.transition = lease;
                else
                {
                    result.liveLeaseStarted = true;
                    liveUndoOwner = nullptr;
                    liveUndoOwnerBound = false;
                }
            }
            return result;
        }

        PointerDispatch dispatchPointerUpdate (
            const vocal_editor_pointer::Update& update,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            const auto sourceFrame = editorState.frame();
            if (! sessionMatchesState (session))
                return invalidPointerDispatch (
                    sourceFrame, sessionIdentityError());
            if (editorState.liveGestureActive() && liveUndoOwnerBound
                && undo != liveUndoOwner)
                return invalidPointerDispatch (sourceFrame,
                    "Live vocal pointer update changed undo owner.");
            const auto* updateAction =
                vocal_editor_workflow::actionForIntent (
                    sourceFrame, update.absoluteIntent.kind);
            const bool updateMatchesFrame = update.ok() && update.active
                && update.frameRevision == sourceFrame.revision
                && updateAction != nullptr && updateAction->enabled
                && updateAction->noteIds == update.absoluteIntent.noteIds;
            const bool transactionCandidate = editorState.liveGestureActive()
                && ! liveUndoOwnerBound
                && updateMatchesFrame
                && vocal_editor_interaction::validContinuousDragIntent (
                    update.absoluteIntent);
            if (transactionCandidate && undo != nullptr)
            {
                undo->beginNewTransaction (update.absoluteIntent.kind
                        == vocal_editor_interaction::IntentKind::transposeSelection
                    ? "Drag selected vocal notes in pitch"
                    : "Drag selected vocal notes in time");
            }
            PointerDispatch result;
            result.workflow = vocal_editor_workflow::dispatchPointerUpdate (
                sourceFrame, update, continuousDrag,
                session, workflowOptions, undo);
            if (! result.workflow.ok())
                result.transition = invalidTransition (
                    sourceFrame, result.workflow.error);
            else if (result.workflow.continuousPointerDrag)
            {
                if (result.workflow.accepted && ! liveUndoOwnerBound)
                {
                    liveUndoOwner = undo;
                    liveUndoOwnerBound = true;
                    liveTransactionOwned = transactionCandidate
                        && undo != nullptr;
                }
                result.transition = editorState.acceptLiveGestureUpdate (
                    sourceFrame, result.workflow, session);
            }
            else
                result.transition = acceptedTransition (sourceFrame);
            if (result.ok() && result.workflow.accepted)
                bindSessionIdentity (session);
            result.liveLeaseStarted = editorState.liveGestureActive();
            return result;
        }

        PointerDispatch dispatchPointerFinish (
            const vocal_editor_pointer::Finish& finish,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            const auto sourceFrame = editorState.frame();
            if (! sessionMatchesState (session))
                return invalidPointerDispatch (
                    sourceFrame, sessionIdentityError());
            if (editorState.liveGestureActive() && liveUndoOwnerBound
                && undo != liveUndoOwner)
                return invalidPointerDispatch (sourceFrame,
                    "Live vocal pointer finish changed undo owner.");
            PointerDispatch result;
            if (! editorState.liveGestureActive() && undo != nullptr
                && finish.intent.valid())
            {
                const auto request =
                    vocal_editor_workflow::requestForPointerFinish (
                        sourceFrame, finish);
                if (request.enabled() && mutatesProject (request.kind))
                {
                    undo->beginNewTransaction (request.label);
                    result.transactionStarted = true;
                }
            }
            result.workflow = vocal_editor_workflow::dispatchPointerFinish (
                sourceFrame, finish, continuousDrag,
                session, workflowOptions, undo);
            if (! result.workflow.ok())
                result.transition = invalidTransition (
                    sourceFrame, result.workflow.error);
            else if (editorState.liveGestureActive())
            {
                // A body press reserves drag ownership before the pointer has
                // moved. A plain click (or sub-snap jitter) finishes as a
                // selection, not a continuous audio edit. Release that unused
                // reservation before reconciling the validated selection.
                if (finish.intent.kind == vocal_editor_interaction::IntentKind::none
                    && result.workflow.accepted
                    && ! result.workflow.continuousPointerDrag
                    && ! editorState.liveGestureRefreshPendingNow())
                {
                    const auto release = editorState.cancelLiveGesture (session);
                    result.transition = release.ok() && release.accepted
                        ? editorState.reconcile (sourceFrame, result.workflow, session)
                        : release;
                }
                else
                    result.transition = editorState.finishLiveGesture (
                        sourceFrame, result.workflow, session);
            }
            else
                result.transition = editorState.reconcile (
                    sourceFrame, result.workflow, session);
            if (result.ok() && result.workflow.accepted)
                bindSessionIdentity (session);
            result.liveLeaseStarted = editorState.liveGestureActive();
            if (! editorState.liveGestureActive()) clearLiveUndoOwner();
            return result;
        }

        vocal_editor_state::Transition cancelPointer (
            VocalEditorSession& session)
        {
            if (! sessionMatchesState (session))
                return invalidTransition (
                    editorState.frame(), sessionIdentityError());
            if (editorState.liveGestureRefreshPendingNow())
                return invalidTransition (editorState.frame(),
                    "A changed live vocal gesture must be finished or aborted.");
            continuousDrag.reset();
            auto result = editorState.liveGestureActive()
                ? editorState.cancelLiveGesture (session)
                : invalidTransition (
                    editorState.frame(), "No runtime pointer gesture is active.");
            if (! editorState.liveGestureActive()) clearLiveUndoOwner();
            return result;
        }

        PointerAbort abortPointer (VocalEditorSession& session)
        {
            PointerAbort result;
            if (! sessionMatchesState (session))
            {
                result.transition = invalidTransition (
                    editorState.frame(), sessionIdentityError());
                return result;
            }
            if (! editorState.liveGestureActive())
            {
                result.transition = invalidTransition (
                    editorState.frame(), "No runtime pointer gesture is active.");
                return result;
            }
            const bool pending = editorState.liveGestureRefreshPendingNow();
            if (pending)
            {
                if (! liveUndoOwnerBound || ! liveTransactionOwned
                    || liveUndoOwner == nullptr)
                {
                    result.transition = invalidTransition (
                        editorState.frame(),
                        "Live vocal gesture has no owned undo transaction.");
                    return result;
                }
                result.rolledBack =
                    liveUndoOwner->undoCurrentTransactionOnly();
                if (! result.rolledBack)
                {
                    result.transition = invalidTransition (
                        editorState.frame(),
                        "Live vocal gesture transaction could not be rolled back.");
                    return result;
                }
            }
            continuousDrag.reset();
            result.transition = editorState.cancelLiveGesture (session);
            if (result.transition.ok() && result.transition.accepted)
                bindSessionIdentity (session);
            if (! editorState.liveGestureActive()) clearLiveUndoOwner();
            return result;
        }

        bool pointerDragActive() const noexcept
        {
            return continuousDrag.active();
        }

        bool pointerUndoOwnerBound() const noexcept
        {
            return liveUndoOwnerBound;
        }

        bool pointerTransactionOwned() const noexcept
        {
            return liveTransactionOwned;
        }

        const vocal_editor_state::State& state() const noexcept
        {
            return editorState;
        }

        vocal_editor_state::Transition setPitchSnap (
            vocal_project::PitchSnapMode snap, int root, int mode,
            VocalEditorSession& session)
        {
            auto next = workflowOptions;
            next.commands.pitchSnap = snap;
            next.commands.scaleRoot = root;
            next.commands.scaleMode = mode;
            if (! validOptions (next) || editorState.liveGestureActive()
                || ! sessionMatchesState (session))
                return invalidTransition (editorState.frame(),
                    "Vocal snapping cannot change in this editor state.");
            auto result = editorState.setGrid (
                { 48.0, 180.0, root,
                  snap == vocal_project::PitchSnapMode::projectScale ? mode : 0 }, session);
            if (result.ok() && result.accepted) workflowOptions = next;
            return result;
        }

        const vocal_editor_workflow::Options& options() const noexcept
        {
            return workflowOptions;
        }

        bool ownsSessionState (
            const VocalEditorSession& session) const noexcept
        {
            return sessionMatchesState (session);
        }

    private:
        static bool sameDoubleIdentity (double left, double right) noexcept
        {
            std::uint64_t leftBits = 0;
            std::uint64_t rightBits = 0;
            static_assert (sizeof (leftBits) == sizeof (left));
            static_assert (sizeof (rightBits) == sizeof (right));
            std::memcpy (&leftBits, &left, sizeof (left));
            std::memcpy (&rightBits, &right, sizeof (right));
            return leftBits == rightBits;
        }

        HistoryDispatch dispatchHistory (
            juce::UndoManager& undoManager, VocalEditorSession& session,
            bool redoRequested)
        {
            HistoryDispatch result;
            result.redo = redoRequested;
            if (! sessionMatchesHistory (session))
            {
                result.transition = invalidTransition (
                    editorState.frame(), sessionIdentityError());
                return result;
            }
            if (editorState.liveGestureActive())
            {
                result.transition = invalidTransition (
                    editorState.frame(), liveGestureExclusionError());
                return result;
            }
            result.historyChanged = redoRequested
                ? undoManager.redo() : undoManager.undo();
            if (! result.historyChanged)
            {
                result.transition = invalidTransition (
                    editorState.frame(), redoRequested
                        ? "No vocal editor redo is available."
                        : "No vocal editor undo is available.");
                return result;
            }
            result.transition = editorState.refresh (session);
            result.refreshDeferred = ! result.transition.ok();
            bindSessionIdentity (session);
            historyRefreshDeferred = result.refreshDeferred;
            return result;
        }

        WorkflowDispatch dispatchFromFrame (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_keyboard::Request& request,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            WorkflowDispatch result;
            result.workflow = vocal_editor_workflow::dispatch (
                sourceFrame, request, session, workflowOptions, undo);
            result.transition = reconcileWorkflow (
                sourceFrame, result.workflow, session);
            if (result.ok() && result.workflow.accepted)
                bindSessionIdentity (session);
            return result;
        }

        InspectorDispatch dispatchInspectorFromFrame (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_workflow::InspectorRequest& request,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            InspectorDispatch result;
            result.workflow =
                vocal_editor_workflow::dispatchInspectorControls (
                    sourceFrame, request, session, undo);
            result.transition = reconcileWorkflow (
                sourceFrame, result.workflow, session);
            if (result.ok() && result.workflow.accepted)
                bindSessionIdentity (session);
            return result;
        }

        AutomaticDispatch dispatchAutomaticFromFrame (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_workflow::AutomaticApplyRequest& request,
            VocalEditorSession& session, juce::UndoManager* undo)
        {
            AutomaticDispatch result;
            result.workflow = vocal_editor_workflow::dispatchAutomaticApply (
                sourceFrame, request, session, undo);
            if (result.workflow.ok())
                result.transition = editorState.reconcileAutomaticApply (
                    sourceFrame, result.workflow, session);
            else
                result.transition = invalidTransition (
                    sourceFrame, result.workflow.error);
            if (result.ok() && result.workflow.accepted)
                bindSessionIdentity (session);
            return result;
        }

        ViewportDispatch dispatchViewportFromFrame (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_viewport_input::Request& request,
            VocalEditorSession& session)
        {
            ViewportDispatch result;
            result.viewport = vocal_editor_viewport_input::dispatch (
                sourceFrame, request, workflowOptions.viewport);
            if (result.viewport.ok())
                result.transition = editorState.reconcileViewport (
                    sourceFrame, result.viewport, session);
            else
                result.transition = invalidTransition (
                    sourceFrame, result.viewport.error);
            return result;
        }

        ViewportInputDispatch executeViewportRequest (
            const vocal_editor_frame::Frame& sourceFrame,
            vocal_editor_viewport_input::Request request,
            VocalEditorSession& session)
        {
            ViewportInputDispatch result;
            result.request = std::move (request);
            if (! sessionMatchesState (session))
            {
                result.dispatch = invalidViewportDispatch (
                    sourceFrame, sessionIdentityError());
                return result;
            }
            if (editorState.liveGestureActive())
            {
                result.dispatch = invalidViewportDispatch (
                    sourceFrame, liveGestureExclusionError());
                return result;
            }
            if (! result.request.enabled())
            {
                const auto error = ! result.request.error.empty()
                    ? result.request.error
                    : "Vocal viewport input is disabled.";
                result.dispatch.viewport.invalid = true;
                result.dispatch.viewport.error = error;
                result.dispatch.transition = invalidTransition (
                    sourceFrame, error);
                return result;
            }
            result.dispatch = dispatchViewportFromFrame (
                sourceFrame, result.request, session);
            return result;
        }

        WindowDispatch dispatchWindowFromFrame (
            const vocal_editor_frame::Frame& sourceFrame,
            const WindowRequest& request, VocalEditorSession& session)
        {
            WindowDispatch result;
            result.request = request;
            if (! sessionMatchesState (session))
            {
                result.transition = invalidTransition (
                    sourceFrame, sessionIdentityError());
                return result;
            }
            if (editorState.liveGestureActive())
            {
                result.transition = invalidTransition (
                    sourceFrame, liveGestureExclusionError());
                return result;
            }
            if (! result.request.enabled()
                || result.request.frameRevision != sourceFrame.revision)
            {
                result.transition = invalidTransition (
                    sourceFrame, result.request.invalid
                        ? result.request.error
                        : result.request.frameRevision != sourceFrame.revision
                            ? "Vocal source-window request belongs to another frame."
                            : "Vocal source-window request is disabled.");
                return result;
            }
            const auto canonical = vocal_editor_viewport::clamp (
                result.request.viewport, workflowOptions.viewport);
            if (! canonical.has_value())
            {
                result.transition = invalidTransition (
                    sourceFrame,
                    "Vocal source-window viewport cannot be resolved safely.");
                return result;
            }
            result.request.viewport = *canonical;
            result.transition = editorState.retargetWindow (
                result.request.sourceStartSeconds,
                result.request.sourceLengthSeconds,
                result.request.viewport, session);
            return result;
        }

        static std::string failureReason (
            const std::string& error, const std::string& disabledReason,
            std::string fallback)
        {
            return ! error.empty() ? error
                : ! disabledReason.empty() ? disabledReason
                : std::move (fallback);
        }

        static const char* liveGestureExclusionError() noexcept
        {
            return "Vocal editor operation cannot run during a live gesture.";
        }

        static const char* sessionIdentityError() noexcept
        {
            return "Vocal editor session does not match retained source or "
                   "clip content.";
        }

        bool sessionMatchesState (
            const VocalEditorSession& session) const noexcept
        {
            return editorState.frame().ok()
                && ! historyRefreshDeferred
                && sessionMatchesHistory (session);
        }

        bool sessionMatchesHistory (
            const VocalEditorSession& session) const noexcept
        {
            return sessionMatchesBoundSource (session)
                && boundClipRevision != 0
                && session.clipRevision() == boundClipRevision;
        }

        bool sessionMatchesBoundSource (
            const VocalEditorSession& session) const noexcept
        {
            const auto identity = session.identity();
            return editorState.frame().ok()
                && editorState.fingerprint().isNotEmpty()
                && sessionMatchesBoundClip (session)
                && identity.fingerprint == boundFingerprint
                && identity.fingerprint == editorState.fingerprint();
        }

        bool hasBoundSessionIdentity() const noexcept
        {
            return boundSourceId.isNotEmpty() && boundClipId.isNotEmpty()
                && boundFingerprint.isNotEmpty();
        }

        bool sessionMatchesPreparedSession (
            const VocalEditorSession& session) const noexcept
        {
            const auto identity = session.identity();
            return sessionMatchesBoundClip (session)
                && identity.fingerprint == boundFingerprint;
        }

        bool sessionMatchesRecoverySession (
            const VocalEditorSession& session) const noexcept
        {
            return sessionMatchesBoundClip (session)
                && (editorState.frame().ok()
                    || sessionMatchesPreparedSession (session));
        }

        bool sessionMatchesBoundClip (
            const VocalEditorSession& session) const noexcept
        {
            const auto identity = session.identity();
            return identity.valid()
                && boundSourceId.isNotEmpty() && boundClipId.isNotEmpty()
                && identity.sourceId == boundSourceId
                && identity.clipId == boundClipId;
        }

        void bindSessionIdentity (const VocalEditorSession& session)
        {
            const auto identity = session.identity();
            boundSourceId = identity.sourceId;
            boundClipId = identity.clipId;
            boundFingerprint = identity.fingerprint;
            boundClipRevision = session.clipRevision();
        }

        vocal_editor_state::Transition reconcileRecovery (
            const vocal_editor_workflow::RecoveryResult& recovery,
            VocalEditorSession& session)
        {
            if (! recovery.ok())
                return invalidTransition (
                    editorState.frame(), recovery.error);
            if (! recovery.accepted)
            {
                auto result = acceptedTransition (editorState.frame());
                result.accepted = false;
                result.error = recovery.error;
                return result;
            }
            if (! recovery.changed || ! recovery.frameNeedsRefresh)
                return invalidTransition (
                    editorState.frame(),
                    "Stale vocal recovery returned inconsistent refresh state.");
            auto result = editorState.refreshAfterRecovery (session);
            if (result.ok() && result.accepted)
            {
                bindSessionIdentity (session);
                historyRefreshDeferred = false;
            }
            return result;
        }

        RecoveryDispatch invalidRecoveryDispatch (
            RecoveryDispatch result, std::string error)
        {
            result.workflow.invalid = true;
            result.workflow.error = error;
            result.transition = invalidTransition (
                editorState.frame(), std::move (error));
            return result;
        }

        static bool mutatesProject (
            vocal_editor_keyboard::RequestKind kind) noexcept
        {
            using Kind = vocal_editor_keyboard::RequestKind;
            return kind == Kind::editIntent
                || kind == Kind::resetSelection
                || kind == Kind::setBypassed;
        }

        vocal_editor_state::Transition reconcileWorkflow (
            const vocal_editor_frame::Frame& sourceFrame,
            const vocal_editor_workflow::Result& workflow,
            VocalEditorSession& session)
        {
            return workflow.ok()
                ? editorState.reconcile (sourceFrame, workflow, session)
                : invalidTransition (sourceFrame, workflow.error);
        }

        static vocal_editor_state::Transition invalidTransition (
            const vocal_editor_frame::Frame& frame, std::string error)
        {
            vocal_editor_state::Transition result;
            result.frame = frame;
            result.invalid = true;
            result.error = std::move (error);
            return result;
        }

        static vocal_editor_state::Transition acceptedTransition (
            const vocal_editor_frame::Frame& frame)
        {
            vocal_editor_state::Transition result;
            result.frame = frame;
            result.accepted = true;
            return result;
        }

        static PointerDispatch invalidPointerDispatch (
            const vocal_editor_frame::Frame& frame, std::string error)
        {
            PointerDispatch result;
            result.workflow.invalid = true;
            result.workflow.error = error;
            result.transition = invalidTransition (frame, std::move (error));
            return result;
        }

        static WorkflowDispatch invalidWorkflowDispatch (
            const vocal_editor_frame::Frame& frame, std::string error)
        {
            WorkflowDispatch result;
            result.workflow.invalid = true;
            result.workflow.error = error;
            result.transition = invalidTransition (frame, std::move (error));
            return result;
        }

        static AutomaticDispatch invalidAutomaticDispatch (
            const vocal_editor_frame::Frame& frame, std::string error)
        {
            AutomaticDispatch result;
            result.workflow.invalid = true;
            result.workflow.error = error;
            result.transition = invalidTransition (frame, std::move (error));
            return result;
        }

        static ViewportDispatch invalidViewportDispatch (
            const vocal_editor_frame::Frame& frame, std::string error)
        {
            ViewportDispatch result;
            result.viewport.invalid = true;
            result.viewport.error = error;
            result.transition = invalidTransition (frame, std::move (error));
            return result;
        }

        void clearLiveUndoOwner() noexcept
        {
            liveUndoOwner = nullptr;
            liveUndoOwnerBound = false;
            liveTransactionOwned = false;
        }

        vocal_editor_state::State editorState;
        vocal_editor_workflow::Options workflowOptions;
        juce::String boundSourceId;
        juce::String boundClipId;
        juce::String boundFingerprint;
        uint64_t boundClipRevision = 0;
        vocal_editor_interaction::ContinuousDrag continuousDrag;
        juce::UndoManager* liveUndoOwner = nullptr;
        bool liveUndoOwnerBound = false;
        bool liveTransactionOwned = false;
        bool historyRefreshDeferred = false;
    };
}
