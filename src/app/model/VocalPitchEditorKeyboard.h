#pragma once

#include "VocalPitchEditorFrame.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_keyboard
{
    enum class Command
    {
        navigatePrevious,
        navigateNext,
        pitchUp,
        pitchDown,
        timeEarlier,
        timeLater,
        resizeEarlier,
        resizeLater,
        boundaryEarlier,
        boundaryLater,
        splitNote,
        joinNotes,
        resetSelection,
        fitSelection,
        toggleBypass,
        automaticAudition
    };

    enum class RequestKind
    {
        none,
        editIntent,
        navigatePrevious,
        navigateNext,
        setSelection,
        resetSelection,
        fitSelection,
        setBypassed,
        automaticAudition
    };

    struct Request
    {
        RequestKind kind = RequestKind::none;
        uint64_t frameRevision = 0;
        vocal_editor_interaction::Intent intent;
        std::vector<int> noteIds;
        int focusedNoteId = 0;
        bool requestedBypassed = false;
        std::string label;
        std::string shortcut;
        std::string disabledReason;
        bool invalid = false;
        std::string error;

        bool enabled() const noexcept
        {
            return ! invalid && kind != RequestKind::none;
        }
    };

    inline std::string labelFor (Command command)
    {
        switch (command)
        {
            case Command::navigatePrevious: return "Previous vocal note";
            case Command::navigateNext: return "Next vocal note";
            case Command::pitchUp: return "Raise selected notes";
            case Command::pitchDown: return "Lower selected notes";
            case Command::timeEarlier: return "Move selected notes earlier";
            case Command::timeLater: return "Move selected notes later";
            case Command::resizeEarlier: return "Shorten selected note";
            case Command::resizeLater: return "Lengthen selected note";
            case Command::boundaryEarlier: return "Move shared boundary earlier";
            case Command::boundaryLater: return "Move shared boundary later";
            case Command::splitNote: return "Split selected note at midpoint";
            case Command::joinNotes: return "Join selected notes";
            case Command::resetSelection: return "Reset selected corrections";
            case Command::fitSelection: return "Fit selected notes";
            case Command::toggleBypass: return "Toggle vocal before and after";
            case Command::automaticAudition: return "Audition automatic correction";
        }
        return {};
    }

    inline std::string shortcutFor (Command command)
    {
        switch (command)
        {
            case Command::navigatePrevious: return "Shift+Tab";
            case Command::navigateNext: return "Tab";
            case Command::pitchUp: return "Up";
            case Command::pitchDown: return "Down";
            case Command::timeEarlier: return "Left";
            case Command::timeLater: return "Right";
            case Command::resizeEarlier: return "Alt+Left";
            case Command::resizeLater: return "Alt+Right";
            case Command::boundaryEarlier: return "Shift+Alt+Left";
            case Command::boundaryLater: return "Shift+Alt+Right";
            case Command::splitNote: return "S";
            case Command::joinNotes: return "J";
            case Command::resetSelection: return "Delete";
            case Command::fitSelection: return "F";
            case Command::toggleBypass: return "B";
            case Command::automaticAudition: return "A";
        }
        return {};
    }

    inline Request invalidRequest (Command command, std::string error)
    {
        Request result;
        result.label = labelFor (command);
        result.shortcut = shortcutFor (command);
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline Request disabledRequest (Command command, std::string reason)
    {
        Request result;
        result.label = labelFor (command);
        result.shortcut = shortcutFor (command);
        result.disabledReason = std::move (reason);
        return result;
    }

    inline Request intentRequest (Command command,
                                  vocal_editor_interaction::Intent intent)
    {
        if (! intent.valid())
            return disabledRequest (command,
                "The requested vocal edit cannot be applied at this position.");
        Request result;
        result.kind = RequestKind::editIntent;
        result.intent = std::move (intent);
        result.noteIds = result.intent.noteIds;
        result.label = labelFor (command);
        result.shortcut = shortcutFor (command);
        return result;
    }

    inline const vocal_editor_view::NoteBlob* selectedNote (
        const vocal_editor_snapshot::Snapshot& snapshot, int focusedNoteId)
    {
        const auto found = std::find_if (
            snapshot.layout.notes.begin(), snapshot.layout.notes.end(),
            [focusedNoteId] (const auto& note)
            {
                return note.noteId == focusedNoteId;
            });
        return found == snapshot.layout.notes.end() ? nullptr : &*found;
    }

    inline Request planUnstamped (
        const vocal_editor_snapshot::Snapshot& snapshot,
        int focusedNoteId, Command command,
        double pitchStepSemitones = 1.0,
        double timeStepSeconds = 0.01)
    {
        const auto actions = vocal_editor_actions::makeState (
            snapshot, focusedNoteId);
        if (! actions.ok())
            return invalidRequest (command, actions.error);
        if (! std::isfinite (pitchStepSemitones)
            || ! std::isfinite (timeStepSeconds)
            || pitchStepSemitones <= 0.0 || timeStepSeconds <= 0.0)
            return invalidRequest (command, "Invalid vocal editor keyboard step.");

        const auto useAction = [command] (const vocal_editor_actions::Action& action)
        {
            return action.enabled
                ? Request {} : disabledRequest (command, action.disabledReason);
        };
        const auto& selected = snapshot.inspector.noteIds;

        if (command == Command::navigatePrevious
            || command == Command::navigateNext)
        {
            if (snapshot.layout.notes.empty())
                return disabledRequest (command, "No visible vocal notes to navigate.");
            Request result;
            result.kind = command == Command::navigatePrevious
                ? RequestKind::navigatePrevious : RequestKind::navigateNext;
            result.label = labelFor (command);
            result.shortcut = shortcutFor (command);
            return result;
        }

        if (command == Command::pitchUp || command == Command::pitchDown
            || command == Command::timeEarlier || command == Command::timeLater)
        {
            const auto& action = command == Command::pitchUp
                    || command == Command::pitchDown
                ? actions.pitchNudge : actions.timeNudge;
            if (! action.enabled) return useAction (action);
            using Key = vocal_editor_interaction::KeyCommand;
            const auto key = command == Command::pitchUp ? Key::pitchUp
                : command == Command::pitchDown ? Key::pitchDown
                : command == Command::timeEarlier ? Key::timeEarlier
                : Key::timeLater;
            return intentRequest (command,
                vocal_editor_interaction::planKeyCommand (
                    key, focusedNoteId, selected,
                    pitchStepSemitones, timeStepSeconds));
        }

        if (command == Command::resizeEarlier
            || command == Command::resizeLater)
        {
            if (! actions.resizeOutputEnd.enabled)
                return useAction (actions.resizeOutputEnd);
            const auto* note = selectedNote (snapshot, focusedNoteId);
            if (note == nullptr)
                return invalidRequest (command, "Missing focused vocal note.");
            const double requested = note->outputEndSeconds
                + (command == Command::resizeEarlier
                    ? -timeStepSeconds : timeStepSeconds);
            return intentRequest (command,
                vocal_editor_interaction::planOutputEndResize (
                    snapshot.layout, focusedNoteId,
                    snapshot.layout.viewport.xForTime (requested),
                    timeStepSeconds, true));
        }

        if (command == Command::boundaryEarlier
            || command == Command::boundaryLater)
        {
            if (! actions.moveSharedBoundary.enabled)
                return useAction (actions.moveSharedBoundary);
            const auto& ids = actions.moveSharedBoundary.noteIds;
            const auto* left = selectedNote (snapshot, ids[0]);
            if (left == nullptr)
                return invalidRequest (command, "Missing shared vocal boundary.");
            const double currentOutput = vocal_editor_view::outputAtSource (
                snapshot.layout.timeAnchors, left->sourceEndSeconds);
            const double requested = currentOutput
                + (command == Command::boundaryEarlier
                    ? -timeStepSeconds : timeStepSeconds);
            return intentRequest (command,
                vocal_editor_interaction::planSharedBoundary (
                    snapshot.layout, ids[0], ids[1],
                    snapshot.layout.viewport.xForTime (requested)));
        }

        if (command == Command::splitNote)
        {
            if (! actions.splitNote.enabled) return useAction (actions.splitNote);
            const auto* note = selectedNote (snapshot, focusedNoteId);
            if (note == nullptr)
                return invalidRequest (command, "Missing focused vocal note.");
            const double source = (note->sourceStartSeconds
                                   + note->sourceEndSeconds) * 0.5;
            const double output = vocal_editor_view::outputAtSource (
                snapshot.layout.timeAnchors, source);
            return intentRequest (command,
                vocal_editor_interaction::planSplit (
                    snapshot.layout, focusedNoteId,
                    snapshot.layout.viewport.xForTime (output)));
        }

        if (command == Command::joinNotes)
        {
            if (! actions.joinNotes.enabled) return useAction (actions.joinNotes);
            return intentRequest (command,
                vocal_editor_interaction::planJoin (
                    snapshot.layout, actions.joinNotes.noteIds[0],
                    actions.joinNotes.noteIds[1]));
        }

        const auto actionRequest = [command] (
            const vocal_editor_actions::Action& action, RequestKind kind)
        {
            if (! action.enabled)
                return disabledRequest (command, action.disabledReason);
            Request result;
            result.kind = kind;
            result.noteIds = action.noteIds;
            result.label = labelFor (command);
            result.shortcut = shortcutFor (command);
            return result;
        };
        if (command == Command::resetSelection)
            return actionRequest (actions.resetSelection,
                                  RequestKind::resetSelection);
        if (command == Command::fitSelection)
            return actionRequest (actions.fitSelection,
                                  RequestKind::fitSelection);
        if (command == Command::automaticAudition)
            return actionRequest (actions.automaticAudition,
                                  RequestKind::automaticAudition);
        if (command == Command::toggleBypass)
        {
            auto result = actionRequest (
                actions.toggleBypass, RequestKind::setBypassed);
            result.requestedBypassed = ! snapshot.bypassed;
            return result;
        }
        return invalidRequest (command, "Unknown vocal editor keyboard command.");
    }

    inline Request plan (const vocal_editor_snapshot::Snapshot& snapshot,
                         int focusedNoteId, Command command,
                         double pitchStepSemitones = 1.0,
                         double timeStepSeconds = 0.01)
    {
        auto result = planUnstamped (
            snapshot, focusedNoteId, command,
            pitchStepSemitones, timeStepSeconds);
        if (snapshot.ok())
            result.frameRevision = vocal_editor_frame::revisionFor (
                snapshot, focusedNoteId);
        return result;
    }

    inline Request plan (const vocal_editor_frame::Frame& frame,
                         Command command,
                         double pitchStepSemitones = 1.0,
                         double timeStepSeconds = 0.01)
    {
        if (! frame.ok())
            return invalidRequest (command, frame.error);
        auto result = planUnstamped (
            frame.snapshot, frame.focusedNoteId, command,
            pitchStepSemitones, timeStepSeconds);
        result.frameRevision = frame.revision;
        return result;
    }
}
