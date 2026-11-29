#pragma once

#include "VocalPitchEditorGrid.h"
#include "VocalPitchEditorInspector.h"
#include "VocalPitchProjectState.h"

#include <algorithm>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_snapshot
{
    struct Snapshot
    {
        vocal_editor_view::Layout layout;
        vocal_editor_grid::Grid grid;
        vocal_editor_inspector::Inspector inspector;
        std::vector<int> visibleSelectedNoteIds;
        std::vector<int> joinNoteIds;
        std::vector<int> sharedBoundaryNoteIds;
        size_t hiddenSelectedNotes = 0;
        size_t totalEditedNotes = 0;
        bool bypassed = false;
        bool automaticCorrectionAllowed = false;
        std::string description;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline Snapshot invalidSnapshot (std::string error)
    {
        Snapshot result;
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline Snapshot makeSnapshot (
        const dsp::vocal::Analysis& analysis,
        const std::vector<dsp::vocal::NoteRenderEdit>& edits,
        double durationSeconds, vocal_editor_view::Viewport viewport,
        std::vector<int> selectedNoteIds,
        vocal_editor_grid::Options gridOptions = {}, bool bypassed = false)
    {
        Snapshot result;
        result.layout = vocal_editor_view::makeLayout (
            analysis, edits, viewport, durationSeconds);
        if (! result.layout.ok())
            return invalidSnapshot (result.layout.error);
        result.grid = vocal_editor_grid::makeGrid (viewport, gridOptions);
        if (! result.grid.ok())
            return invalidSnapshot (result.grid.error);
        result.inspector = vocal_editor_inspector::makeInspector (
            analysis, edits, std::move (selectedNoteIds));
        if (! result.inspector.ok())
            return invalidSnapshot (result.inspector.error);
        result.totalEditedNotes = edits.size();
        result.bypassed = bypassed;
        result.automaticCorrectionAllowed =
            analysis.suitability.permitsAutomaticEditing();

        for (int id : result.inspector.noteIds)
            if (std::any_of (result.layout.notes.begin(), result.layout.notes.end(),
                [id] (const auto& note) { return note.noteId == id; }))
                result.visibleSelectedNoteIds.push_back (id);
        result.hiddenSelectedNotes = result.inspector.noteIds.size()
            - result.visibleSelectedNoteIds.size();

        if (result.inspector.noteIds.size() == 2)
        {
            const auto selected = [&result] (int id)
            {
                return std::binary_search (result.inspector.noteIds.begin(),
                                           result.inspector.noteIds.end(), id);
            };
            for (size_t index = 1; index < analysis.notes.size(); ++index)
            {
                const auto& left = analysis.notes[index - 1];
                const auto& right = analysis.notes[index];
                if (! selected (left.id) || ! selected (right.id)) continue;
                const auto findEdit = [&edits] (int id)
                {
                    return std::find_if (edits.begin(), edits.end(),
                        [id] (const auto& edit) { return edit.noteId == id; });
                };
                const auto leftEdit = findEdit (left.id);
                const auto rightEdit = findEdit (right.id);
                bool compatible = true;
                if (leftEdit != edits.end() && rightEdit != edits.end())
                {
                    const auto persisted = [] (const auto& edit)
                    {
                        vocal_project::NoteEdit converted;
                        converted.noteId = edit.noteId;
                        converted.useTarget = edit.useTarget;
                        converted.targetMidi = edit.targetMidi;
                        converted.pitchCenter = edit.pitchCenter;
                        converted.drift = edit.drift;
                        converted.modulation = edit.modulation;
                        converted.formantSemitones = edit.formantSemitones;
                        converted.gainDb = edit.gainDb;
                        converted.timingOffsetSeconds = edit.timingOffsetSeconds;
                        converted.timingScale = edit.timingScale;
                        converted.transition = edit.transition;
                        return converted;
                    };
                    compatible = vocal_project::editsCanJoin (
                        persisted (*leftEdit), persisted (*rightEdit),
                        left.startSeconds, right.startSeconds);
                }
                if (compatible) result.joinNoteIds = { left.id, right.id };
                if (std::abs (left.endSeconds - right.startSeconds) <= 1.0e-8)
                    result.sharedBoundaryNoteIds = { left.id, right.id };
                break;
            }
        }

        std::ostringstream text;
        text << "Vocal editor, " << result.layout.notes.size() << " visible note"
             << (result.layout.notes.size() == 1 ? "" : "s") << ", "
             << result.inspector.description;
        if (result.hiddenSelectedNotes > 0)
            text << ", " << result.hiddenSelectedNotes << " selected note"
                 << (result.hiddenSelectedNotes == 1 ? "" : "s")
                 << " outside the viewport";
        if (result.bypassed) text << ", corrections bypassed";
        result.description = text.str();
        return result;
    }
}
