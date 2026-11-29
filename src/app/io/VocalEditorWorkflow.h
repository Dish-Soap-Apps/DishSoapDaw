#pragma once

#include "VocalEditorSession.h"
#include "../model/VocalPitchEditorController.h"
#include "../model/VocalPitchEditorKeyboard.h"
#include "../model/VocalPitchEditorPointer.h"
#include "../model/VocalPitchEditorViewport.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_workflow
{
    struct Options
    {
        vocal_editor_commands::Options commands;
        vocal_editor_viewport::Limits viewport;
        double fitTimePaddingSeconds = 0.05;
        float fitPitchPaddingSemitones = 2.0f;
    };

    struct Result
    {
        bool accepted = false;
        bool changed = false;
        bool frameNeedsRefresh = false;
        bool auditionRequested = false;
        bool continuousPointerDrag = false;
        uint64_t sourceFrameRevision = 0;
        vocal_editor_commands::Result command;
        std::optional<vocal_editor_view::Viewport> viewport;
        std::vector<int> selectedNoteIds;
        int focusedNoteId = 0;
        // Distinguishes a deliberate empty selection from operations that do
        // not publish post-dispatch editor selection state (for example fit).
        bool selectionProvided = false;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    struct AuditionResult
    {
        bool accepted = false;
        vocal_project::AutomaticCorrectionPreviewResult preview;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    struct InspectorRequest
    {
        uint64_t frameRevision = 0;
        std::vector<int> noteIds;
        vocal_project::NoteControlPatch patch;
        std::string label = "Adjust vocal correction controls";
        std::string disabledReason;
        bool invalid = false;
        std::string error;

        bool enabled() const noexcept
        {
            return ! invalid && disabledReason.empty()
                && frameRevision != 0 && ! noteIds.empty();
        }
    };

    struct AutomaticApplyRequest
    {
        uint64_t frameRevision = 0;
        vocal_project::AutomaticCorrectionOptions options;
        std::string label = "Apply automatic vocal correction";
        std::string disabledReason;
        bool invalid = false;
        std::string error;

        bool enabled() const noexcept
        {
            return ! invalid && disabledReason.empty()
                && frameRevision != 0;
        }
    };

    struct AutomaticApplyResult
    {
        vocal_project::AutomaticCorrectionResult correction;
        uint64_t sourceFrameRevision = 0;
        bool accepted = false;
        bool changed = false;
        bool frameNeedsRefresh = false;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    struct RecoveryRequest
    {
        uint64_t recoveryRevision = 0;
        std::string label = "Discard corrections for replaced vocal audio";
        std::string disabledReason;
        bool invalid = false;
        std::string error;

        bool enabled() const noexcept
        {
            return ! invalid && disabledReason.empty()
                && recoveryRevision != 0;
        }
    };

    struct RecoveryResult
    {
        bool accepted = false;
        bool changed = false;
        bool frameNeedsRefresh = false;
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

    inline bool validInspectorPatch (
        const vocal_project::NoteControlPatch& patch) noexcept
    {
        const auto within = [] (const std::optional<float>& value,
                                float lowest, float highest)
        {
            return ! value.has_value()
                || (std::isfinite (*value)
                    && *value >= lowest && *value <= highest);
        };
        return within (patch.pitchCenter, 0.0f, 1.0f)
            && within (patch.drift, 0.0f, 2.0f)
            && within (patch.modulation, 0.0f, 2.0f)
            && within (patch.formantSemitones, -12.0f, 12.0f)
            && within (patch.gainDb, -60.0f, 24.0f)
            && within (patch.transition, 0.0f, 1.0f);
    }

    inline InspectorRequest requestForInspectorControls (
        const vocal_editor_frame::Frame& frame,
        vocal_project::NoteControlPatch patch)
    {
        InspectorRequest result;
        if (! frame.ok())
        {
            result.invalid = true;
            result.error = frame.error;
            return result;
        }
        result.frameRevision = frame.revision;
        result.noteIds = frame.actions.inspectorControls.noteIds;
        result.patch = std::move (patch);
        if (! validInspectorPatch (result.patch))
        {
            result.invalid = true;
            result.error = "Invalid vocal inspector control value.";
        }
        else if (! frame.actions.inspectorControls.enabled)
            result.disabledReason =
                frame.actions.inspectorControls.disabledReason;
        return result;
    }

    inline Result dispatchInspectorControls (
        const vocal_editor_frame::Frame& frame,
        const InspectorRequest& request,
        VocalEditorSession& session, juce::UndoManager* undo)
    {
        if (! frame.ok() || request.invalid || ! request.enabled()
            || request.frameRevision != frame.revision
            || ! frame.actions.inspectorControls.enabled
            || request.noteIds != frame.actions.inspectorControls.noteIds
            || ! validInspectorPatch (request.patch))
            return invalidResult (request.invalid ? request.error
                : ! frame.ok() ? frame.error
                : request.frameRevision != frame.revision
                    ? "Vocal inspector request belongs to another frame."
                : ! request.disabledReason.empty() ? request.disabledReason
                : "Vocal inspector request does not match its frame.");

        Result result;
        result.sourceFrameRevision = frame.revision;
        result.command = session.applyEditorControls (
            request.noteIds, request.patch, undo);
        result.accepted = result.command.accepted;
        result.changed = result.command.changed;
        result.frameNeedsRefresh = true;
        if (result.accepted)
        {
            result.selectedNoteIds = request.noteIds;
            result.focusedNoteId = frame.focusedNoteId;
            result.selectionProvided = true;
        }
        if (! result.accepted)
            result.error =
                "The vocal inspector edit was rejected by current project state.";
        return result;
    }

    inline bool validAutomaticOptions (
        const vocal_project::AutomaticCorrectionOptions& options) noexcept
    {
        using Strength = vocal_project::AutomaticCorrectionStrength;
        using Snap = vocal_project::PitchSnapMode;
        const bool strengthValid = options.strength == Strength::conservative
            || options.strength == Strength::strong;
        const bool snapValid = options.snap == Snap::none
            || options.snap == Snap::chromatic
            || options.snap == Snap::projectScale;
        return strengthValid && snapValid
            && options.scaleRoot >= 0 && options.scaleRoot <= 11
            && options.scaleMode >= 0 && options.scaleMode <= 7
            && std::isfinite (options.minimumConfidence)
            && options.minimumConfidence >= 0.0f
            && options.minimumConfidence <= 1.0f
            && std::isfinite (options.minimumDurationSeconds)
            && options.minimumDurationSeconds >= 0.01
            && options.minimumDurationSeconds <= 1.0;
    }

    inline AutomaticApplyRequest requestForAutomaticApply (
        const vocal_editor_frame::Frame& frame,
        vocal_project::AutomaticCorrectionOptions options = {})
    {
        AutomaticApplyRequest result;
        if (! frame.ok())
        {
            result.invalid = true;
            result.error = frame.error;
            return result;
        }
        result.frameRevision = frame.revision;
        result.options = options;
        if (! validAutomaticOptions (options))
        {
            result.invalid = true;
            result.error = "Invalid automatic vocal-correction options.";
        }
        else if (! frame.actions.automaticAudition.enabled)
            result.disabledReason =
                frame.actions.automaticAudition.disabledReason;
        return result;
    }

    inline AutomaticApplyResult dispatchAutomaticApply (
        const vocal_editor_frame::Frame& frame,
        const AutomaticApplyRequest& request,
        VocalEditorSession& session, juce::UndoManager* undo)
    {
        if (! frame.ok() || request.invalid || ! request.enabled()
            || request.frameRevision != frame.revision
            || ! frame.actions.automaticAudition.enabled
            || ! validAutomaticOptions (request.options))
        {
            AutomaticApplyResult result;
            result.invalid = true;
            result.error = request.invalid ? request.error
                : ! frame.ok() ? frame.error
                : request.frameRevision != frame.revision
                    ? "Automatic vocal correction belongs to another frame."
                : ! request.disabledReason.empty() ? request.disabledReason
                : "Automatic vocal correction does not match its frame.";
            return result;
        }

        AutomaticApplyResult result;
        result.sourceFrameRevision = frame.revision;
        result.correction = session.applyAutomatic (request.options, undo);
        result.accepted = result.correction.applied
            && ! result.correction.blocked;
        result.changed = result.accepted
            && result.correction.changedNotes > 0;
        result.frameNeedsRefresh = true;
        if (! result.accepted)
            result.error = result.correction.error.isNotEmpty()
                ? result.correction.error.toStdString()
                : "Automatic vocal correction was rejected by current project state.";
        return result;
    }

    inline RecoveryRequest requestForStaleRecovery (
        VocalEditorSession& session)
    {
        RecoveryRequest result;
        const auto state = session.revalidate();
        if (state.state != VocalEditorSession::State::ready
            || state.analysis == nullptr || state.fingerprint.isEmpty())
        {
            result.disabledReason =
                "Vocal analysis is not ready for stale-state recovery.";
            return result;
        }
        if (! state.clipStateStale)
        {
            result.disabledReason = state.clipStateError.isNotEmpty()
                ? "Current vocal correction state is malformed, not stale."
                : "Vocal corrections already match the current audio.";
            return result;
        }
        result.recoveryRevision = session.recoveryRevision();
        if (result.recoveryRevision == 0)
        {
            result.invalid = true;
            result.error = "Stale vocal state has no recovery revision.";
        }
        return result;
    }

    inline RecoveryResult dispatchStaleRecovery (
        const RecoveryRequest& request, VocalEditorSession& session,
        juce::UndoManager* undo)
    {
        const auto state = session.revalidate();
        const auto currentRevision = session.recoveryRevision();
        if (request.invalid || ! request.enabled()
            || state.state != VocalEditorSession::State::ready
            || ! state.clipStateStale
            || currentRevision == 0
            || request.recoveryRevision != currentRevision)
        {
            RecoveryResult result;
            result.invalid = true;
            result.error = request.invalid ? request.error
                : ! request.disabledReason.empty() ? request.disabledReason
                : request.recoveryRevision != currentRevision
                    ? "Vocal recovery request belongs to another clip state."
                    : "Vocal correction state is not eligible for stale recovery.";
            return result;
        }

        RecoveryResult result;
        result.changed = session.discardIncompatibleClipState (undo);
        result.accepted = result.changed && session.snapshot().canEdit();
        result.frameNeedsRefresh = result.accepted;
        if (! result.accepted)
            result.error = "Stale vocal correction state could not be discarded.";
        return result;
    }

    inline bool sameIds (const std::vector<int>& left,
                         const std::vector<int>& right) noexcept
    {
        return left == right;
    }

    inline const vocal_editor_actions::Action* actionForIntent (
        const vocal_editor_frame::Frame& frame,
        vocal_editor_interaction::IntentKind kind) noexcept
    {
        using Kind = vocal_editor_interaction::IntentKind;
        switch (kind)
        {
            case Kind::transposeSelection: return &frame.actions.pitchNudge;
            case Kind::moveSelection: return &frame.actions.timeNudge;
            case Kind::resizeOutputEnd: return &frame.actions.resizeOutputEnd;
            case Kind::splitNote: return &frame.actions.splitNote;
            case Kind::joinNotes: return &frame.actions.joinNotes;
            case Kind::moveSharedBoundary:
                return &frame.actions.moveSharedBoundary;
            case Kind::none: return nullptr;
        }
        return nullptr;
    }

    inline Result dispatch (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_keyboard::Request& request,
        VocalEditorSession& session, const Options& options,
        juce::UndoManager* undo)
    {
        using RequestKind = vocal_editor_keyboard::RequestKind;
        if (! frame.ok() || request.invalid || ! request.enabled()
            || request.frameRevision != frame.revision)
            return invalidResult (request.invalid ? request.error
                : ! frame.ok() ? frame.error
                : request.frameRevision != frame.revision
                    ? "Vocal editor request belongs to another frame."
                : "Disabled vocal editor request cannot be dispatched.");

        Result result;
        result.sourceFrameRevision = frame.revision;
        if (request.kind == RequestKind::editIntent)
        {
            const auto* action = actionForIntent (frame, request.intent.kind);
            if (action == nullptr || ! action->enabled
                || ! request.intent.valid()
                || ! sameIds (request.noteIds, request.intent.noteIds)
                || ! sameIds (request.noteIds, action->noteIds))
                return invalidResult ("Vocal editor intent does not match its frame.");
            result.command = session.applyEditorIntent (
                request.intent, options.commands, undo);
            result.accepted = result.command.accepted;
            result.changed = result.command.changed;
            result.frameNeedsRefresh = true;
            if (result.accepted)
            {
                result.selectionProvided = true;
                result.selectedNoteIds = request.noteIds;
                result.focusedNoteId = frame.focusedNoteId;
                if (request.intent.kind
                    == vocal_editor_interaction::IntentKind::splitNote)
                {
                    result.selectedNoteIds.push_back (
                        result.command.createdNoteId);
                    std::sort (result.selectedNoteIds.begin(),
                               result.selectedNoteIds.end());
                    result.focusedNoteId = result.command.createdNoteId;
                }
                else if (request.intent.kind
                         == vocal_editor_interaction::IntentKind::joinNotes)
                {
                    result.selectedNoteIds = {
                        request.intent.anchorNoteId
                    };
                    result.focusedNoteId = request.intent.anchorNoteId;
                }
            }
            if (! result.accepted)
                result.error = "The vocal edit was rejected by current project state.";
            return result;
        }

        if (request.kind == RequestKind::resetSelection)
        {
            if (! frame.actions.resetSelection.enabled
                || ! sameIds (request.noteIds,
                              frame.actions.resetSelection.noteIds))
                return invalidResult ("Vocal reset request does not match its frame.");
            result.command = session.resetEditorSelection (
                request.noteIds, undo);
            result.accepted = result.command.accepted;
            result.changed = result.command.changed;
            result.frameNeedsRefresh = true;
            if (result.accepted)
            {
                result.selectedNoteIds = request.noteIds;
                result.focusedNoteId = frame.focusedNoteId;
                result.selectionProvided = true;
            }
            if (! result.accepted)
                result.error = "The vocal reset was rejected by current project state.";
            return result;
        }

        if (request.kind == RequestKind::setBypassed)
        {
            if (! frame.actions.toggleBypass.enabled
                || ! request.noteIds.empty()
                || request.requestedBypassed == frame.snapshot.bypassed)
                return invalidResult ("Vocal bypass request does not match its frame.");
            result.command = session.setEditorBypassed (
                request.requestedBypassed, undo);
            result.accepted = result.command.accepted;
            result.changed = result.command.changed;
            result.frameNeedsRefresh = true;
            if (result.accepted)
            {
                result.selectedNoteIds =
                    frame.snapshot.inspector.noteIds;
                result.focusedNoteId = frame.focusedNoteId;
                result.selectionProvided = true;
            }
            if (! result.accepted)
                result.error = "Vocal bypass was rejected by current project state.";
            return result;
        }

        if (request.kind == RequestKind::fitSelection)
        {
            if (! frame.actions.fitSelection.enabled
                || ! sameIds (request.noteIds,
                              frame.actions.fitSelection.noteIds))
                return invalidResult ("Vocal fit request does not match its frame.");
            result.viewport = vocal_editor_viewport::fitSelection (
                frame.snapshot.layout, request.noteIds, options.viewport,
                options.fitTimePaddingSeconds,
                options.fitPitchPaddingSemitones);
            result.accepted = result.viewport.has_value();
            result.changed = result.accepted
                && (std::abs (result.viewport->startSeconds
                        - frame.snapshot.layout.viewport.startSeconds) > 1.0e-9
                    || std::abs (result.viewport->endSeconds
                        - frame.snapshot.layout.viewport.endSeconds) > 1.0e-9
                    || std::abs (result.viewport->lowestMidi
                        - frame.snapshot.layout.viewport.lowestMidi) > 1.0e-6f
                    || std::abs (result.viewport->highestMidi
                        - frame.snapshot.layout.viewport.highestMidi) > 1.0e-6f);
            result.frameNeedsRefresh = result.accepted;
            if (! result.accepted)
                result.error = "The selected vocal notes cannot be fitted safely.";
            return result;
        }

        if (request.kind == RequestKind::navigatePrevious
            || request.kind == RequestKind::navigateNext)
        {
            if (! request.noteIds.empty())
                return invalidResult ("Vocal navigation request has unexpected notes.");
            const auto order = vocal_editor_controller::navigationOrder (
                frame.snapshot.layout);
            if (order.empty())
                return invalidResult ("Vocal navigation frame has no visible notes.");
            const auto found = std::find (
                order.begin(), order.end(), frame.focusedNoteId);
            int index = request.kind == RequestKind::navigateNext
                ? 0 : (int) order.size() - 1;
            if (found != order.end())
                index = (int) std::distance (order.begin(), found)
                    + (request.kind == RequestKind::navigateNext ? 1 : -1);
            if (index < 0 || index >= (int) order.size())
            {
                result.error = request.kind == RequestKind::navigateNext
                    ? "There is no next visible vocal note."
                    : "There is no previous visible vocal note.";
                return result;
            }
            result.accepted = true;
            result.changed = order[(size_t) index] != frame.focusedNoteId
                || frame.snapshot.inspector.noteIds
                    != std::vector<int> { order[(size_t) index] };
            result.focusedNoteId = order[(size_t) index];
            result.selectedNoteIds = { result.focusedNoteId };
            result.selectionProvided = true;
            result.frameNeedsRefresh = result.changed;
            return result;
        }

        if (request.kind == RequestKind::setSelection)
        {
            if (! std::is_sorted (request.noteIds.begin(), request.noteIds.end())
                || std::adjacent_find (
                    request.noteIds.begin(), request.noteIds.end())
                    != request.noteIds.end()
                || std::any_of (request.noteIds.begin(), request.noteIds.end(),
                    [&frame] (int id)
                    {
                        return id <= 0 || std::none_of (
                            frame.snapshot.layout.notes.begin(),
                            frame.snapshot.layout.notes.end(),
                            [id] (const auto& note) { return note.noteId == id; });
                    })
                || (request.noteIds.empty()
                    ? request.focusedNoteId != 0
                    : ! std::binary_search (
                        request.noteIds.begin(), request.noteIds.end(),
                        request.focusedNoteId)))
                return invalidResult (
                    "Vocal pointer selection does not match its frame.");
            result.accepted = true;
            result.changed = request.noteIds
                    != frame.snapshot.visibleSelectedNoteIds
                || request.focusedNoteId != frame.focusedNoteId;
            result.selectedNoteIds = request.noteIds;
            result.focusedNoteId = request.focusedNoteId;
            result.selectionProvided = true;
            result.frameNeedsRefresh = result.changed;
            return result;
        }

        if (request.kind == RequestKind::automaticAudition)
        {
            if (! frame.actions.automaticAudition.enabled
                || ! request.noteIds.empty())
                return invalidResult (
                    "Automatic vocal audition request does not match its frame.");
            result.accepted = true;
            result.auditionRequested = true;
            return result;
        }

        return invalidResult ("Unsupported vocal editor workflow request.");
    }

    inline vocal_editor_keyboard::Request requestForPointerBegin (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_pointer::Update& begin)
    {
        using Request = vocal_editor_keyboard::Request;
        using RequestKind = vocal_editor_keyboard::RequestKind;
        const bool selectionChanged = frame.ok() && begin.ok()
            && begin.frameRevision == frame.revision
            && (begin.selectedNoteIds
                    != frame.snapshot.visibleSelectedNoteIds
                || begin.focusedNoteId != frame.focusedNoteId);
        if (! frame.ok() || ! begin.ok()
            || begin.frameRevision != frame.revision
            || (! begin.active && ! selectionChanged))
        {
            Request result;
            result.invalid = true;
            result.error = ! frame.ok() ? frame.error
                : ! begin.ok() ? begin.error
                : begin.frameRevision != frame.revision
                    ? "Vocal pointer press belongs to another frame."
                : "Inactive vocal pointer press has no selection change.";
            return result;
        }
        Request result;
        result.kind = RequestKind::setSelection;
        result.frameRevision = frame.revision;
        result.noteIds = begin.selectedNoteIds;
        result.focusedNoteId = begin.focusedNoteId;
        result.label = "Begin vocal pointer gesture";
        result.shortcut = "Pointer";
        return result;
    }

    inline Result dispatchPointerBegin (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_pointer::Update& begin,
        VocalEditorSession& session, const Options& options)
    {
        return dispatch (frame, requestForPointerBegin (frame, begin),
                         session, options, nullptr);
    }

    inline vocal_editor_keyboard::Request requestForPointerFinish (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_pointer::Finish& finish)
    {
        using Request = vocal_editor_keyboard::Request;
        using RequestKind = vocal_editor_keyboard::RequestKind;
        if (! frame.ok() || finish.cancelled
            || finish.frameRevision != frame.revision)
        {
            Request result;
            result.invalid = true;
            result.error = ! frame.ok() ? frame.error
                : finish.cancelled
                    ? "Cancelled vocal pointer gesture has no request."
                    : "Vocal pointer finish belongs to another frame.";
            return result;
        }
        if (finish.intent.valid())
        {
            const auto* action = actionForIntent (frame, finish.intent.kind);
            if (action == nullptr || ! action->enabled
                || action->noteIds != finish.intent.noteIds)
            {
                Request result;
                result.invalid = true;
                result.error = "Vocal pointer intent does not match its frame.";
                return result;
            }
            Request result;
            result.kind = RequestKind::editIntent;
            result.frameRevision = frame.revision;
            result.intent = finish.intent;
            result.noteIds = finish.intent.noteIds;
            result.label = finish.intent.kind
                    == vocal_editor_interaction::IntentKind::transposeSelection
                ? "Drag selected vocal notes in pitch"
                : finish.intent.kind
                    == vocal_editor_interaction::IntentKind::moveSelection
                ? "Drag selected vocal notes in time"
                : finish.intent.kind
                    == vocal_editor_interaction::IntentKind::resizeOutputEnd
                ? "Resize vocal note duration"
                : finish.intent.kind
                    == vocal_editor_interaction::IntentKind::moveSharedBoundary
                ? "Move shared vocal boundary"
                : finish.intent.kind
                    == vocal_editor_interaction::IntentKind::splitNote
                ? "Split vocal note"
                : "Join vocal notes";
            result.shortcut = "Pointer";
            return result;
        }
        Request result;
        result.kind = RequestKind::setSelection;
        result.frameRevision = frame.revision;
        result.noteIds = finish.selectedNoteIds;
        result.focusedNoteId = finish.focusedNoteId;
        result.label = "Change vocal note selection";
        result.shortcut = "Pointer";
        return result;
    }

    inline Result dispatchPointerDragIntent (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_interaction::Intent& absoluteIntent,
        vocal_editor_interaction::ContinuousDrag& drag,
        VocalEditorSession& session, const Options& options,
        juce::UndoManager* undo)
    {
        if (! frame.ok()) return invalidResult (frame.error);
        if (! vocal_editor_interaction::validContinuousDragIntent (
                absoluteIntent))
            return invalidResult (
                "Vocal pointer update is not a continuous body drag.");
        const auto* action = actionForIntent (frame, absoluteIntent.kind);
        if (action == nullptr || ! action->enabled
            || action->noteIds != absoluteIntent.noteIds)
            return invalidResult (
                "Vocal pointer update does not match its frame.");

        const auto applied = session.applyEditorDragUpdate (
            drag, absoluteIntent, options.commands, undo);
        if (applied.status
            == vocal_editor_interaction::DragUpdateStatus::invalid)
            return invalidResult (
                "Vocal pointer drag changed axis, anchor or selection.");

        Result result;
        result.sourceFrameRevision = frame.revision;
        result.continuousPointerDrag = true;
        result.accepted = applied.status
            == vocal_editor_interaction::DragUpdateStatus::noChange
            || applied.command.accepted;
        result.changed = applied.command.changed;
        result.command = applied.command;
        result.frameNeedsRefresh = applied.status
            == vocal_editor_interaction::DragUpdateStatus::change;
        if (result.accepted)
        {
            result.selectedNoteIds = absoluteIntent.noteIds;
            result.focusedNoteId = frame.focusedNoteId;
            result.selectionProvided = true;
        }
        if (! result.accepted)
            result.error = "The vocal drag was rejected by current project state.";
        return result;
    }

    inline Result dispatchPointerUpdate (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_pointer::Update& update,
        vocal_editor_interaction::ContinuousDrag& drag,
        VocalEditorSession& session, const Options& options,
        juce::UndoManager* undo)
    {
        if (! frame.ok() || ! update.ok() || ! update.active
            || update.frameRevision != frame.revision)
            return invalidResult (! frame.ok() ? frame.error
                : ! update.ok() ? update.error
                : update.frameRevision != frame.revision
                    ? "Vocal pointer update belongs to another frame."
                : "Inactive vocal pointer update cannot be dispatched.");
        using IntentKind = vocal_editor_interaction::IntentKind;
        if (update.absoluteIntent.kind == IntentKind::none)
            return {};
        if (update.absoluteIntent.kind != IntentKind::transposeSelection
            && update.absoluteIntent.kind != IntentKind::moveSelection)
            return {};
        return dispatchPointerDragIntent (
            frame, update.absoluteIntent, drag, session, options, undo);
    }

    inline Result dispatchPointerFinish (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_pointer::Finish& finish,
        vocal_editor_interaction::ContinuousDrag& drag,
        VocalEditorSession& session, const Options& options,
        juce::UndoManager* undo)
    {
        if (! frame.ok() || finish.cancelled
            || finish.frameRevision != frame.revision)
        {
            drag.reset();
            return invalidResult (! frame.ok() ? frame.error
                : finish.cancelled
                    ? "Cancelled vocal pointer gesture cannot be dispatched."
                    : "Vocal pointer finish belongs to another frame.");
        }
        if (vocal_editor_interaction::validContinuousDragIntent (
                finish.intent))
        {
            const auto result = dispatchPointerDragIntent (
                frame, finish.intent, drag, session, options, undo);
            drag.reset();
            return result;
        }
        if (drag.active())
        {
            drag.reset();
            return invalidResult (
                "Vocal pointer finish changed gesture kind.");
        }
        const auto request = requestForPointerFinish (frame, finish);
        const auto result = dispatch (
            frame, request, session, options, undo);
        drag.reset();
        return result;
    }

    inline AuditionResult invalidAudition (
        const juce::AudioBuffer<float>& decodedWindow, std::string error)
    {
        AuditionResult result;
        result.invalid = true;
        result.error = std::move (error);
        result.preview.correction.blocked = true;
        result.preview.correction.error = result.error;
        result.preview.render.audio.makeCopyOf (decodedWindow);
        result.preview.render.plan.invalidAnalysis = true;
        return result;
    }

    inline AuditionResult renderAutomaticAudition (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_keyboard::Request& request,
        VocalEditorSession& session,
        const juce::AudioBuffer<float>& decodedWindow, double sampleRate,
        double sourceStartSeconds,
        vocal_project::AutomaticCorrectionOptions correctionOptions = {},
        dsp::vocal::RenderOptions renderOptions = {})
    {
        using RequestKind = vocal_editor_keyboard::RequestKind;
        if (! frame.ok() || request.invalid || ! request.enabled()
            || request.frameRevision != frame.revision
            || request.kind != RequestKind::automaticAudition
            || ! frame.actions.automaticAudition.enabled
            || ! request.noteIds.empty()
            || ! std::isfinite (sampleRate) || sampleRate <= 0.0
            || ! std::isfinite (sourceStartSeconds) || sourceStartSeconds < 0.0
            || decodedWindow.getNumChannels() <= 0
            || decodedWindow.getNumSamples() <= 0)
            return invalidAudition (decodedWindow,
                request.invalid ? request.error
                : ! frame.ok() ? frame.error
                : request.frameRevision != frame.revision
                    ? "Automatic vocal audition belongs to another frame."
                : "Automatic vocal audition does not match its frame.");

        AuditionResult result;
        result.preview = session.previewAutomatic (
            decodedWindow, sampleRate, sourceStartSeconds,
            correctionOptions, renderOptions);
        result.accepted = result.preview.ok();
        if (! result.accepted)
            result.error = result.preview.correction.error.isNotEmpty()
                ? result.preview.correction.error.toStdString()
                : "Automatic vocal audition was rejected by current project state.";
        return result;
    }
}
