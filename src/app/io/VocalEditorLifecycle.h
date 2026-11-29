#pragma once

#include "VocalEditorRuntime.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_lifecycle
{
    inline constexpr bool productionRegistrationEnabled =
        vocal_editor_view::productionSurfaceEnabled;

    enum class State
    {
        closed,
        analysing,
        ready,
        recoveryRequired,
        cancelled,
        failed
    };

    struct Configuration
    {
        double sourceStartSeconds = 0.0;
        double sourceLengthSeconds = 0.0;
        vocal_editor_view::Viewport viewport;
        std::vector<int> selectedNoteIds;
        int focusedNoteId = 0;
        vocal_editor_workflow::Options workflowOptions;
    };

    struct Snapshot
    {
        State state = State::closed;
        VocalEditorSession::Snapshot session;
        uint64_t frameRevision = 0;
        bool historyRefreshDeferred = false;
        bool liveGestureActive = false;
        std::string error;

        bool canDispatch() const noexcept
        {
            return state == State::ready && session.canEdit()
                && frameRevision != 0 && ! liveGestureActive;
        }

        bool canRecover() const noexcept
        {
            return state == State::recoveryRequired
                && session.clipStateStale;
        }

        bool canRedoRecovery() const noexcept
        {
            return canRecover() && historyRefreshDeferred;
        }
    };

    class Lifecycle
    {
    public:
        Lifecycle (VocalAnalysisCoordinator& coordinator,
                   Configuration configurationToUse)
            : editorSession (coordinator),
              configuration (std::move (configurationToUse))
        {
        }

        ~Lifecycle() { (void) close(); }

        Snapshot open (juce::ValueTree source, juce::ValueTree clip,
                       const juce::AudioBuffer<float>& decodedAudio,
                       double sampleRate)
        {
            return openPrepared (source, clip, VocalEditorSession::PreparedSource::prepare (
                juce::AudioBuffer<float> (decodedAudio), sampleRate,
                source.getChildWithName (ids::VocalAnalysis)));
        }

        Snapshot openPrepared (juce::ValueTree source, juce::ValueTree clip,
                               std::shared_ptr<const VocalEditorSession::PreparedSource> prepared)
        {
            if (! close()) return snapshot();
            if (! validConfiguration (configuration))
            {
                currentState = State::failed;
                currentError = "Invalid vocal editor lifecycle configuration.";
                return snapshot();
            }
            if (prepared == nullptr || ! configuredWindowFitsDecodedAudio (
                    configuration, prepared->audio(), prepared->rate()))
            {
                currentState = State::failed;
                currentError =
                    "Vocal editor source window exceeds decoded audio.";
                return snapshot();
            }
            decodedSourceSamples = prepared->audio().getNumSamples();
            decodedSourceSampleRate = prepared->rate();
            currentState = State::analysing;
            currentError.clear();
            return adoptSession (editorSession.beginPrepared (
                std::move (source), std::move (clip),
                std::move (prepared)));
        }

        Snapshot cancelAnalysis()
        {
            if (currentState == State::analysing)
            {
                editorSession.cancel();
                return adoptTerminalSession (editorSession.snapshot());
            }
            return snapshot();
        }

        Snapshot poll()
        {
            if (currentState != State::analysing)
                return snapshot();
            return adoptSession (editorSession.poll());
        }

        Snapshot revalidate()
        {
            if (currentState == State::closed
                || currentState == State::analysing
                || currentState == State::cancelled
                || currentState == State::failed)
                return snapshot();
            const auto sessionState = editorSession.revalidate();
            if (editorRuntime.has_value()
                && editorRuntime->state().liveGestureActive())
            {
                if (sessionState.state == VocalEditorSession::State::ready
                    && sessionState.canEdit())
                {
                    currentState = State::ready;
                    deferredHistoryRefresh = false;
                    currentError.clear();
                    return snapshot();
                }
                if (! releaseLiveGestureForTransition (
                        "Vocal editor session changed during a live gesture."))
                    return snapshot();
            }
            if (sessionState.state != VocalEditorSession::State::ready)
                return adoptTerminalSession (sessionState);
            if (sessionState.canEdit())
            {
                if (! editorRuntime.has_value())
                    return activate (sessionState);
                auto transition = editorRuntime->state().frame().revision == 0
                    ? editorRuntime->initialize (editorSession)
                    : editorRuntime->synchronize (editorSession);
                if (transition.ok() && transition.accepted)
                {
                    currentState = State::ready;
                    deferredHistoryRefresh = false;
                    currentError.clear();
                }
                else
                {
                    currentState = State::failed;
                    currentError = transition.error;
                }
                return snapshot();
            }
            if (sessionState.clipStateStale && editorRuntime.has_value()
                && vocal_editor_workflow::requestForStaleRecovery (
                    editorSession).enabled())
            {
                currentState = State::recoveryRequired;
                currentError = sessionState.clipStateError.toStdString();
                return snapshot();
            }
            currentState = State::failed;
            editorRuntime.reset();
            deferredHistoryRefresh = false;
            currentError = sessionState.clipStateError.isNotEmpty()
                ? sessionState.clipStateError.toStdString()
                : "Vocal editor session is unavailable.";
            return snapshot();
        }

        vocal_editor_runtime::RecoveryDispatch recover (
            juce::UndoManager* undo)
        {
            if (currentState != State::recoveryRequired
                || ! editorRuntime.has_value())
                return invalidRecovery (
                    "Vocal editor lifecycle has no prepared stale recovery.");
            auto result = editorRuntime->executeStaleRecovery (
                editorSession, undo);
            if (result.ok())
            {
                currentState = State::ready;
                deferredHistoryRefresh = false;
                currentError.clear();
            }
            else
                currentError = ! result.transition.error.empty()
                    ? result.transition.error : result.workflow.error;
            return result;
        }

        vocal_editor_runtime::HistoryDispatch undo (
            juce::UndoManager& undoManager)
        {
            return dispatchHistory (undoManager, false);
        }

        vocal_editor_runtime::HistoryDispatch redo (
            juce::UndoManager& undoManager)
        {
            return dispatchHistory (undoManager, true);
        }

        vocal_editor_runtime::CommandDispatch executeCommand (
            vocal_editor_keyboard::Command command,
            juce::UndoManager* undo,
            double pitchStepSemitones = 1.0,
            double timeStepSeconds = 0.01)
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return invalidCommand (command,
                    "Vocal editor lifecycle is not ready for commands.");
            if (editorRuntime->state().liveGestureActive())
                return invalidCommand (command,
                    "Vocal editor commands cannot run during a live gesture.");

            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidCommand (command,
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");
            return editorRuntime->execute (
                command, editorSession, undo,
                pitchStepSemitones, timeStepSeconds);
        }

        vocal_editor_runtime::InspectorControlDispatch
        executeInspectorControls (
            vocal_project::NoteControlPatch patch,
            juce::UndoManager* undo)
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return invalidInspectorControls (
                    "Vocal editor lifecycle is not ready for inspector controls.");
            if (editorRuntime->state().liveGestureActive())
                return invalidInspectorControls (
                    "Vocal inspector controls cannot run during a live gesture.");

            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidInspectorControls (
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");
            return editorRuntime->executeInspectorControls (
                std::move (patch), editorSession, undo);
        }

        vocal_editor_runtime::AutomaticApplyDispatch executeAutomaticApply (
            vocal_project::AutomaticCorrectionOptions options,
            juce::UndoManager* undo)
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return invalidAutomaticApply (
                    "Vocal editor lifecycle is not ready for automatic correction.");
            if (editorRuntime->state().liveGestureActive())
                return invalidAutomaticApply (
                    "Automatic correction cannot run during a live gesture.");

            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidAutomaticApply (
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");
            return editorRuntime->executeAutomaticApply (
                options, editorSession, undo);
        }

        vocal_editor_runtime::AutomaticAuditionDispatch auditionAutomatic (
            const juce::AudioBuffer<float>& decodedSource,
            double sampleRate,
            vocal_project::AutomaticCorrectionOptions correctionOptions = {},
            dsp::vocal::RenderOptions renderOptions = {})
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return invalidAutomaticAudition (decodedSource,
                    "Vocal editor lifecycle is not ready for audition.");
            if (editorRuntime->state().liveGestureActive())
                return invalidAutomaticAudition (decodedSource,
                    "Automatic audition cannot run during a live gesture.");

            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidAutomaticAudition (decodedSource,
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");

            const auto sessionState = editorSession.snapshot();
            if (decodedSource.getNumChannels() <= 0
                || decodedSource.getNumSamples() != decodedSourceSamples
                || ! std::isfinite (sampleRate)
                || ! sameDoubleIdentity (
                    sampleRate, decodedSourceSampleRate)
                || sessionState.fingerprint.isEmpty()
                || vocal_project::fingerprintDecodedAudio (
                    decodedSource, sampleRate) != sessionState.fingerprint)
                return invalidReadyAutomaticAudition (
                    decodedSource,
                    "Automatic vocal audition source does not match its editor session.");

            const auto& runtimeState = editorRuntime->state();
            const double firstSampleValue =
                runtimeState.sourceStartSeconds() * sampleRate;
            const double windowSamplesValue =
                runtimeState.sourceLengthSeconds() * sampleRate;
            if (! std::isfinite (firstSampleValue)
                || ! std::isfinite (windowSamplesValue))
                return invalidReadyAutomaticAudition (
                    decodedSource,
                    "Automatic vocal audition window is invalid.");

            const auto firstSample = (int) std::llround (firstSampleValue);
            const auto requestedWindowSamples =
                (int) std::llround (windowSamplesValue);
            if (firstSample < 0 || firstSample >= decodedSourceSamples
                || requestedWindowSamples <= 0
                || firstSample > decodedSourceSamples
                    - requestedWindowSamples)
                return invalidReadyAutomaticAudition (
                    decodedSource,
                    "Automatic vocal audition window exceeds its decoded source.");

            juce::AudioBuffer<float> decodedWindow (
                decodedSource.getNumChannels(), requestedWindowSamples);
            for (int channel = 0;
                 channel < decodedSource.getNumChannels(); ++channel)
                decodedWindow.copyFrom (
                    channel, 0, decodedSource, channel,
                    firstSample, requestedWindowSamples);
            return editorRuntime->auditionAutomatic (
                decodedWindow, sampleRate, editorSession,
                correctionOptions, renderOptions);
        }

        vocal_editor_state::Transition setPitchSnap (
            vocal_project::PitchSnapMode snap, int root, int mode)
        {
            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
            {
                vocal_editor_state::Transition result;
                result.invalid = true;
                result.error = "Vocal snapping requires a ready editor without a live gesture.";
                return result;
            }
            auto result = editorRuntime->setPitchSnap (snap, root, mode, editorSession);
            if (result.ok() && result.accepted)
                configuration.workflowOptions.commands = editorRuntime->options().commands;
            return result;
        }

        vocal_editor_runtime::ViewportInputDispatch panViewport (
            double deltaX, double deltaY)
        {
            const auto error = viewportDispatchError();
            if (! error.empty()) return invalidViewportInput (error);
            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidViewportInput (
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");
            return editorRuntime->panViewport (
                deltaX, deltaY, editorSession);
        }

        vocal_editor_runtime::ViewportInputDispatch zoomViewportTime (
            double anchorX, double factor)
        {
            const auto error = viewportDispatchError();
            if (! error.empty()) return invalidViewportInput (error);
            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidViewportInput (
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");
            return editorRuntime->zoomViewportTime (
                anchorX, factor, editorSession);
        }

        vocal_editor_runtime::ViewportInputDispatch zoomViewportPitch (
            double anchorY, double factor)
        {
            const auto error = viewportDispatchError();
            if (! error.empty()) return invalidViewportInput (error);
            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidViewportInput (
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");
            return editorRuntime->zoomViewportPitch (
                anchorY, factor, editorSession);
        }

        vocal_editor_runtime::WindowDispatch retargetWindow (
            double sourceStartSeconds, double sourceLengthSeconds,
            vocal_editor_view::Viewport viewport)
        {
            const auto error = viewportDispatchError();
            if (! error.empty()) return invalidWindow (error);
            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidWindow (
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");
            if (! windowFitsDecodedSource (
                    sourceStartSeconds, sourceLengthSeconds))
                return invalidWindow (
                    "Vocal editor source-window retarget exceeds decoded audio.");
            return editorRuntime->retargetWindow (
                sourceStartSeconds, sourceLengthSeconds,
                viewport, editorSession);
        }

        vocal_editor_runtime::PointerDispatch dispatchPointerBegin (
            const vocal_editor_pointer::Update& begin)
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return invalidPointerDispatch (
                    "Vocal editor lifecycle is not ready for pointer input.");
            if (editorRuntime->state().liveGestureActive())
                return invalidPointerDispatch (
                    "A vocal pointer gesture is already active.");
            const auto readiness = revalidate();
            if (! readiness.canDispatch() || ! editorRuntime.has_value())
                return invalidPointerDispatch (
                    ! readiness.error.empty() ? readiness.error
                        : "Vocal editor lifecycle is not dispatchable.");
            return editorRuntime->dispatchPointerBegin (
                begin, editorSession);
        }

        vocal_editor_runtime::PointerDispatch dispatchPointerUpdate (
            const vocal_editor_pointer::Update& update,
            juce::UndoManager* undo)
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return invalidPointerDispatch (
                    "Vocal editor lifecycle has no active pointer owner.");
            if (editorRuntime->state().liveGestureActive()
                && vocal_editor_interaction::validContinuousDragIntent (
                    update.absoluteIntent)
                && undo == nullptr)
                return invalidPointerDispatch (
                    "Live vocal pointer mutation requires an undo owner.");
            auto result = editorRuntime->dispatchPointerUpdate (
                update, editorSession, undo);
            adoptPointerOwnershipFailure (result.transition);
            return result;
        }

        vocal_editor_runtime::PointerDispatch dispatchPointerFinish (
            const vocal_editor_pointer::Finish& finish,
            juce::UndoManager* undo)
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return invalidPointerDispatch (
                    "Vocal editor lifecycle has no active pointer owner.");
            auto result = editorRuntime->dispatchPointerFinish (
                finish, editorSession, undo);
            adoptPointerOwnershipFailure (result.transition);
            return result;
        }

        vocal_editor_state::Transition cancelPointer()
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return invalidPointerTransition (
                    "Vocal editor lifecycle has no active pointer owner.");
            auto result = editorRuntime->cancelPointer (editorSession);
            adoptPointerOwnershipFailure (result);
            return result;
        }

        vocal_editor_runtime::PointerAbort abortPointer()
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
            {
                vocal_editor_runtime::PointerAbort result;
                result.transition = invalidPointerTransition (
                    "Vocal editor lifecycle has no active pointer owner.");
                return result;
            }
            auto result = editorRuntime->abortPointer (editorSession);
            adoptPointerOwnershipFailure (result.transition);
            return result;
        }

        bool close()
        {
            if (editorRuntime.has_value()
                && editorRuntime->state().liveGestureActive())
            {
                const auto aborted = editorRuntime->abortPointer (
                    editorSession);
                if (! aborted.ok())
                {
                    currentState = State::failed;
                    currentError = aborted.transition.error;
                    return false;
                }
            }
            editorSession.reset();
            editorRuntime.reset();
            decodedSourceSamples = 0;
            decodedSourceSampleRate = 0.0;
            currentState = State::closed;
            deferredHistoryRefresh = false;
            currentError.clear();
            return true;
        }

        Snapshot snapshot() const
        {
            Snapshot result;
            result.state = currentState;
            if (currentState != State::closed)
                result.session = editorSession.snapshot();
            result.frameRevision = editorRuntime.has_value()
                ? editorRuntime->state().frame().revision : 0;
            result.historyRefreshDeferred = deferredHistoryRefresh;
            result.liveGestureActive = editorRuntime.has_value()
                && editorRuntime->state().liveGestureActive();
            result.error = currentError;
            return result;
        }

        const vocal_editor_runtime::Runtime* runtime() const noexcept
        {
            return editorRuntime.has_value() ? &*editorRuntime : nullptr;
        }

        const VocalEditorSession& session() const noexcept { return editorSession; }

        const Configuration& options() const noexcept { return configuration; }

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

        static bool validConfiguration (
            const Configuration& candidate) noexcept
        {
            const double sourceEnd = candidate.sourceStartSeconds
                + candidate.sourceLengthSeconds;
            const auto& selected = candidate.selectedNoteIds;
            const bool selectionValid = std::is_sorted (
                    selected.begin(), selected.end())
                && std::adjacent_find (selected.begin(), selected.end())
                    == selected.end()
                && std::none_of (selected.begin(), selected.end(),
                    [] (int id) { return id <= 0; })
                && (selected.empty() ? candidate.focusedNoteId == 0
                    : std::binary_search (
                        selected.begin(), selected.end(),
                        candidate.focusedNoteId));
            return std::isfinite (candidate.sourceStartSeconds)
                && std::isfinite (candidate.sourceLengthSeconds)
                && std::isfinite (sourceEnd)
                && candidate.sourceStartSeconds >= 0.0
                && candidate.sourceLengthSeconds > 0.0
                && sourceEnd > candidate.sourceStartSeconds
                && candidate.viewport.valid()
                && selectionValid
                && vocal_editor_runtime::validOptions (
                    candidate.workflowOptions);
        }

        static bool configuredWindowFitsDecodedAudio (
            const Configuration& candidate,
            const juce::AudioBuffer<float>& decodedAudio,
            double sampleRate) noexcept
        {
            if (decodedAudio.getNumChannels() <= 0
                || decodedAudio.getNumSamples() <= 0
                || ! std::isfinite (sampleRate) || sampleRate <= 0.0)
                return true;
            return windowFitsDecodedExtent (
                candidate.sourceStartSeconds,
                candidate.sourceLengthSeconds,
                decodedAudio.getNumSamples(), sampleRate);
        }

        static bool windowFitsDecodedExtent (
            double sourceStartSeconds, double sourceLengthSeconds,
            int decodedSamples, double sampleRate) noexcept
        {
            if (decodedSamples <= 0 || ! std::isfinite (sampleRate)
                || sampleRate <= 0.0)
                return false;
            const double decodedDuration = decodedSamples / sampleRate;
            const double sourceEnd = sourceStartSeconds + sourceLengthSeconds;
            return std::isfinite (sourceStartSeconds)
                && std::isfinite (sourceLengthSeconds)
                && std::isfinite (sourceEnd)
                && sourceStartSeconds >= 0.0
                && sourceLengthSeconds > 0.0
                && sourceEnd > sourceStartSeconds
                && sourceEnd <= decodedDuration + 1.0 / sampleRate;
        }

        bool windowFitsDecodedSource (
            double sourceStartSeconds,
            double sourceLengthSeconds) const noexcept
        {
            return windowFitsDecodedExtent (
                sourceStartSeconds, sourceLengthSeconds,
                decodedSourceSamples, decodedSourceSampleRate);
        }

        Snapshot adoptSession (const VocalEditorSession::Snapshot& sessionState)
        {
            if (sessionState.state == VocalEditorSession::State::analysing)
            {
                currentState = State::analysing;
                currentError.clear();
                return snapshot();
            }
            if (sessionState.state == VocalEditorSession::State::ready)
                return activate (sessionState);
            return adoptTerminalSession (sessionState);
        }

        Snapshot activate (const VocalEditorSession::Snapshot& sessionState)
        {
            deferredHistoryRefresh = false;
            editorRuntime.emplace (
                configuration.sourceStartSeconds,
                configuration.sourceLengthSeconds,
                configuration.viewport,
                configuration.selectedNoteIds,
                configuration.focusedNoteId,
                configuration.workflowOptions);
            const auto transition = editorRuntime->initialize (editorSession);
            if (transition.ok() && transition.accepted && sessionState.canEdit())
            {
                currentState = State::ready;
                currentError.clear();
                return snapshot();
            }
            if (sessionState.clipStateStale
                && vocal_editor_workflow::requestForStaleRecovery (
                    editorSession).enabled())
            {
                currentState = State::recoveryRequired;
                currentError = sessionState.clipStateError.toStdString();
                return snapshot();
            }
            editorRuntime.reset();
            currentState = State::failed;
            deferredHistoryRefresh = false;
            currentError = ! transition.error.empty() ? transition.error
                : sessionState.clipStateError.isNotEmpty()
                    ? sessionState.clipStateError.toStdString()
                    : sessionState.error.toStdString();
            return snapshot();
        }

        Snapshot adoptTerminalSession (
            const VocalEditorSession::Snapshot& sessionState)
        {
            if (! releaseLiveGestureForTransition (
                    "Vocal editor session became unavailable during a live gesture."))
                return snapshot();
            editorRuntime.reset();
            currentState = sessionState.state == VocalEditorSession::State::cancelled
                ? State::cancelled : State::failed;
            deferredHistoryRefresh = false;
            currentError = sessionState.error.toStdString();
            return snapshot();
        }

        bool releaseLiveGestureForTransition (std::string fallback)
        {
            if (! editorRuntime.has_value()
                || ! editorRuntime->state().liveGestureActive())
                return true;
            const auto aborted = editorRuntime->abortPointer (editorSession);
            if (aborted.ok()) return true;
            currentState = State::failed;
            deferredHistoryRefresh = false;
            currentError = ! aborted.transition.error.empty()
                ? aborted.transition.error : std::move (fallback);
            return false;
        }

        void adoptPointerOwnershipFailure (
            const vocal_editor_state::Transition& transition)
        {
            if (transition.ok() || ! editorRuntime.has_value()
                || ! editorRuntime->state().liveGestureActive()
                || editorRuntime->ownsSessionState (editorSession))
                return;
            currentState = State::failed;
            deferredHistoryRefresh = false;
            currentError = ! transition.error.empty() ? transition.error
                : "Vocal editor pointer ownership no longer matches its session.";
        }

        static vocal_editor_runtime::RecoveryDispatch invalidRecovery (
            std::string error)
        {
            vocal_editor_runtime::RecoveryDispatch result;
            result.workflow.invalid = true;
            result.workflow.error = error;
            result.transition.invalid = true;
            result.transition.error = std::move (error);
            return result;
        }

        static vocal_editor_runtime::CommandDispatch invalidCommand (
            vocal_editor_keyboard::Command command, std::string error)
        {
            vocal_editor_runtime::CommandDispatch result;
            result.request = vocal_editor_keyboard::invalidRequest (
                command, error);
            result.dispatch.workflow.invalid = true;
            result.dispatch.workflow.error = error;
            result.dispatch.transition.invalid = true;
            result.dispatch.transition.error = std::move (error);
            return result;
        }

        static vocal_editor_runtime::InspectorControlDispatch
        invalidInspectorControls (std::string error)
        {
            vocal_editor_runtime::InspectorControlDispatch result;
            result.request.invalid = true;
            result.request.error = error;
            result.dispatch.workflow.invalid = true;
            result.dispatch.workflow.error = error;
            result.dispatch.transition.invalid = true;
            result.dispatch.transition.error = std::move (error);
            return result;
        }

        static vocal_editor_runtime::AutomaticApplyDispatch
        invalidAutomaticApply (std::string error)
        {
            vocal_editor_runtime::AutomaticApplyDispatch result;
            result.request.invalid = true;
            result.request.error = error;
            result.dispatch.workflow.invalid = true;
            result.dispatch.workflow.error = error;
            result.dispatch.transition.invalid = true;
            result.dispatch.transition.error = std::move (error);
            return result;
        }

        static vocal_editor_runtime::AutomaticAuditionDispatch
        invalidAutomaticAudition (
            const juce::AudioBuffer<float>& decodedWindow,
            std::string error)
        {
            vocal_editor_runtime::AutomaticAuditionDispatch result;
            result.request = vocal_editor_keyboard::invalidRequest (
                vocal_editor_keyboard::Command::automaticAudition, error);
            result.audition = vocal_editor_workflow::invalidAudition (
                decodedWindow, std::move (error));
            return result;
        }

        vocal_editor_runtime::AutomaticAuditionDispatch
        invalidReadyAutomaticAudition (
            const juce::AudioBuffer<float>& decodedSource,
            std::string error) const
        {
            vocal_editor_runtime::AutomaticAuditionDispatch result;
            result.request = vocal_editor_keyboard::plan (
                editorRuntime->state().frame(),
                vocal_editor_keyboard::Command::automaticAudition);
            result.audition = vocal_editor_workflow::invalidAudition (
                decodedSource, std::move (error));
            return result;
        }

        std::string viewportDispatchError() const
        {
            if (currentState != State::ready
                || ! editorRuntime.has_value())
                return "Vocal editor lifecycle is not ready for viewport input.";
            if (editorRuntime->state().liveGestureActive())
                return "Vocal viewport input cannot run during a live gesture.";
            return {};
        }

        static vocal_editor_runtime::ViewportInputDispatch
        invalidViewportInput (std::string error)
        {
            vocal_editor_runtime::ViewportInputDispatch result;
            result.request = vocal_editor_viewport_input::invalidRequest (error);
            result.dispatch.viewport.invalid = true;
            result.dispatch.viewport.error = error;
            result.dispatch.transition.invalid = true;
            result.dispatch.transition.error = std::move (error);
            return result;
        }

        static vocal_editor_runtime::WindowDispatch invalidWindow (
            std::string error)
        {
            vocal_editor_runtime::WindowDispatch result;
            result.request.invalid = true;
            result.request.error = error;
            result.transition.invalid = true;
            result.transition.error = std::move (error);
            return result;
        }

        static vocal_editor_runtime::PointerDispatch invalidPointerDispatch (
            std::string error)
        {
            vocal_editor_runtime::PointerDispatch result;
            result.workflow.invalid = true;
            result.workflow.error = error;
            result.transition = invalidPointerTransition (std::move (error));
            return result;
        }

        static vocal_editor_state::Transition invalidPointerTransition (
            std::string error)
        {
            vocal_editor_state::Transition result;
            result.invalid = true;
            result.error = std::move (error);
            return result;
        }

        vocal_editor_runtime::HistoryDispatch dispatchHistory (
            juce::UndoManager& undoManager, bool redoRequested)
        {
            const bool stateAllowsHistory = currentState == State::ready
                || (currentState == State::recoveryRequired
                    && redoRequested && deferredHistoryRefresh);
            if (! stateAllowsHistory
                || ! editorRuntime.has_value())
                return invalidHistory (redoRequested,
                    "Vocal editor lifecycle has no active history owner.");

            auto result = redoRequested
                ? editorRuntime->redo (undoManager, editorSession)
                : editorRuntime->undo (undoManager, editorSession);
            if (result.refreshDeferred)
            {
                const auto sessionState = editorSession.snapshot();
                if (sessionState.clipStateStale
                    && vocal_editor_workflow::requestForStaleRecovery (
                        editorSession).enabled())
                {
                    currentState = State::recoveryRequired;
                    deferredHistoryRefresh = true;
                    currentError = sessionState.clipStateError.toStdString();
                }
                else
                {
                    currentState = State::failed;
                    deferredHistoryRefresh = false;
                    currentError = ! result.transition.error.empty()
                        ? result.transition.error
                        : "Vocal editor history could not refresh its session.";
                }
            }
            else if (result.ok())
            {
                currentState = State::ready;
                deferredHistoryRefresh = false;
                currentError.clear();
            }
            else if (editorRuntime.has_value()
                     && ! editorRuntime->ownsSessionState (editorSession))
            {
                const bool preserveLiveOwner =
                    editorRuntime->state().liveGestureActive();
                const auto sessionState = editorSession.revalidate();
                if (! sessionState.canEdit())
                {
                    currentState = State::failed;
                    deferredHistoryRefresh = false;
                    currentError = ! result.transition.error.empty()
                        ? result.transition.error
                        : "Vocal editor history no longer owns its session.";
                    if (! preserveLiveOwner) editorRuntime.reset();
                }
            }
            return result;
        }

        static vocal_editor_runtime::HistoryDispatch invalidHistory (
            bool redoRequested, std::string error)
        {
            vocal_editor_runtime::HistoryDispatch result;
            result.redo = redoRequested;
            result.transition.invalid = true;
            result.transition.error = std::move (error);
            return result;
        }

        VocalEditorSession editorSession;
        Configuration configuration;
        std::optional<vocal_editor_runtime::Runtime> editorRuntime;
        int decodedSourceSamples = 0;
        double decodedSourceSampleRate = 0.0;
        State currentState = State::closed;
        bool deferredHistoryRefresh = false;
        std::string currentError;
    };
}
