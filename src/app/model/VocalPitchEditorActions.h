#pragma once

#include "VocalPitchEditorPresentation.h"
#include "VocalPitchProjectState.h"

#include <algorithm>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_actions
{
    struct Action
    {
        bool enabled = false;
        std::vector<int> noteIds;
        std::string disabledReason;
    };

    struct State
    {
        Action pitchNudge;
        Action timeNudge;
        Action resizeOutputEnd;
        Action splitNote;
        Action joinNotes;
        Action moveSharedBoundary;
        Action inspectorControls;
        Action resetSelection;
        Action fitSelection;
        Action toggleBypass;
        Action automaticAudition;
        bool bypassed = false;
        std::string bypassActionLabel;
        std::string description;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline Action enabled (std::vector<int> noteIds = {})
    {
        return { true, std::move (noteIds), {} };
    }

    inline Action disabled (std::string reason)
    {
        return { false, {}, std::move (reason) };
    }

    inline State invalidState (std::string error)
    {
        State result;
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline bool allVisible (
        const vocal_editor_snapshot::Snapshot& snapshot,
        const std::vector<int>& noteIds)
    {
        return std::all_of (noteIds.begin(), noteIds.end(), [&snapshot] (int id)
        {
            return std::binary_search (snapshot.visibleSelectedNoteIds.begin(),
                                       snapshot.visibleSelectedNoteIds.end(), id);
        });
    }

    inline bool validPair (const vocal_editor_snapshot::Snapshot& snapshot,
                           const std::vector<int>& noteIds)
    {
        return noteIds.size() == 2 && noteIds[0] > 0 && noteIds[1] > 0
            && noteIds[0] != noteIds[1]
            && std::binary_search (snapshot.inspector.noteIds.begin(),
                                   snapshot.inspector.noteIds.end(), noteIds[0])
            && std::binary_search (snapshot.inspector.noteIds.begin(),
                                   snapshot.inspector.noteIds.end(), noteIds[1]);
    }

    inline State makeState (const vocal_editor_snapshot::Snapshot& snapshot,
                            int focusedNoteId)
    {
        const auto scene = vocal_editor_presentation::makeScene (
            snapshot, focusedNoteId);
        if (! scene.ok() || snapshot.totalEditedNotes < snapshot.inspector.editedNotes
            || (! snapshot.joinNoteIds.empty()
                && ! validPair (snapshot, snapshot.joinNoteIds))
            || (! snapshot.sharedBoundaryNoteIds.empty()
                && ! validPair (snapshot, snapshot.sharedBoundaryNoteIds)))
            return invalidState ("Invalid vocal editor action snapshot.");

        State result;
        result.bypassed = snapshot.bypassed;
        result.bypassActionLabel = snapshot.bypassed
            ? "Hear corrected" : "Hear original";
        const auto& selected = snapshot.inspector.noteIds;
        const bool hasSelection = ! selected.empty();
        const bool focusSelected = focusedNoteId > 0
            && std::binary_search (selected.begin(), selected.end(), focusedNoteId)
            && std::binary_search (snapshot.visibleSelectedNoteIds.begin(),
                                   snapshot.visibleSelectedNoteIds.end(),
                                   focusedNoteId);
        const auto selectionReason = "Select a visible vocal note first.";
        result.pitchNudge = focusSelected
            ? enabled (selected) : disabled (selectionReason);
        result.timeNudge = focusSelected
            ? enabled (selected) : disabled (selectionReason);
        result.inspectorControls = hasSelection
            ? enabled (selected) : disabled ("Select one or more vocal notes first.");
        result.resetSelection = snapshot.inspector.editedNotes > 0
            ? enabled (selected) : disabled (hasSelection
                ? "The selection has no correction edits to reset."
                : "Select one or more vocal notes first.");
        result.fitSelection = ! snapshot.visibleSelectedNoteIds.empty()
            ? enabled (snapshot.visibleSelectedNoteIds)
            : disabled (hasSelection
                ? "The selected notes are outside the viewport."
                : "Select one or more vocal notes first.");

        const bool singleVisible = selected.size() == 1 && focusSelected;
        result.resizeOutputEnd = singleVisible
            ? enabled (selected)
            : disabled ("Select and focus one visible vocal note to resize it.");
        bool splittable = false;
        if (singleVisible)
        {
            const auto found = std::find_if (
                snapshot.layout.notes.begin(), snapshot.layout.notes.end(),
                [focusedNoteId] (const auto& note)
                {
                    return note.noteId == focusedNoteId;
                });
            splittable = found != snapshot.layout.notes.end()
                && found->sourceEndSeconds - found->sourceStartSeconds
                    >= 2.0 * vocal_project::minimumStructuredNoteSeconds;
        }
        result.splitNote = splittable
            ? enabled (selected)
            : disabled (singleVisible
                ? "The note is too short to split safely."
                : "Select and focus one visible vocal note to split it.");

        const bool joinable = validPair (snapshot, snapshot.joinNoteIds)
            && allVisible (snapshot, snapshot.joinNoteIds)
            && (focusedNoteId == snapshot.joinNoteIds[0]
                || focusedNoteId == snapshot.joinNoteIds[1]);
        result.joinNotes = joinable
            ? enabled (snapshot.joinNoteIds)
            : disabled (selected.size() == 2
                ? "The selected notes are not adjacent with compatible edits."
                : "Select two adjacent vocal notes to join them.");
        const bool movableBoundary = validPair (
                snapshot, snapshot.sharedBoundaryNoteIds)
            && allVisible (snapshot, snapshot.sharedBoundaryNoteIds)
            && (focusedNoteId == snapshot.sharedBoundaryNoteIds[0]
                || focusedNoteId == snapshot.sharedBoundaryNoteIds[1]);
        result.moveSharedBoundary = movableBoundary
            ? enabled (snapshot.sharedBoundaryNoteIds)
            : disabled (selected.size() == 2
                ? "The selected notes do not share a movable boundary."
                : "Select two neighboring vocal notes to move their boundary.");

        // Bypass belongs to the clip, while the edit count covers only this
        // source window. A trimmed window may contain none of its corrections
        // and must still allow the user to turn the clip's corrections back on.
        result.toggleBypass = snapshot.totalEditedNotes > 0 || snapshot.bypassed
            ? enabled () : disabled ("There are no vocal corrections to audition.");
        result.automaticAudition = snapshot.automaticCorrectionAllowed
                && ! snapshot.bypassed && ! snapshot.layout.notes.empty()
            ? enabled () : disabled (snapshot.bypassed
                ? "Turn corrections on before automatic audition."
                : "Automatic correction is unavailable for this vocal analysis.");

        std::ostringstream text;
        text << (hasSelection ? selected.size() : 0) << " selected vocal note"
             << (selected.size() == 1 ? "" : "s") << ", "
             << snapshot.totalEditedNotes << " edited in this window, "
             << (snapshot.bypassed ? "corrections bypassed" : "corrections active");
        result.description = text.str();
        return result;
    }
}
