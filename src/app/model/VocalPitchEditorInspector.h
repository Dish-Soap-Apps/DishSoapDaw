#pragma once

#include "VocalPitchEditorViewState.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace dishsoap::vocal_editor_inspector
{
    template <typename Value>
    struct Field
    {
        Value value {};
        bool available = false;
        bool mixed = false;
    };

    struct Inspector
    {
        std::vector<int> noteIds;
        size_t editedNotes = 0;
        Field<bool> targetEnabled;
        Field<float> effectiveTargetMidi;
        Field<float> pitchCenter;
        Field<float> drift;
        Field<float> modulation;
        Field<float> formantSemitones;
        Field<float> gainDb;
        Field<double> timingOffsetSeconds;
        Field<float> timingScale;
        Field<float> transition;
        bool invalid = false;
        std::string error;
        std::string description;

        bool ok() const noexcept { return ! invalid; }
    };

    template <typename Value>
    inline void include (Field<Value>& field, Value value, double tolerance = 1.0e-7)
    {
        if (! field.available)
        {
            field.value = value;
            field.available = true;
            return;
        }
        if constexpr (std::is_same_v<Value, bool>)
            field.mixed = field.mixed || field.value != value;
        else
            field.mixed = field.mixed
                || std::abs ((double) field.value - (double) value) > tolerance;
    }

    inline bool validEdit (const dsp::vocal::NoteRenderEdit& edit) noexcept
    {
        return edit.noteId > 0
            && std::isfinite (edit.targetMidi)
            && std::isfinite (edit.pitchCenter)
            && std::isfinite (edit.drift)
            && std::isfinite (edit.modulation)
            && std::isfinite (edit.formantSemitones)
            && std::isfinite (edit.gainDb)
            && std::isfinite (edit.timingOffsetSeconds)
            && std::isfinite (edit.timingScale)
            && std::isfinite (edit.transition)
            && edit.targetMidi >= 0.0f && edit.targetMidi <= 127.0f
            && edit.pitchCenter >= 0.0f && edit.pitchCenter <= 1.0f
            && edit.drift >= 0.0f && edit.drift <= 2.0f
            && edit.modulation >= 0.0f && edit.modulation <= 2.0f
            && edit.formantSemitones >= -12.0f
            && edit.formantSemitones <= 12.0f
            && edit.gainDb >= -60.0f && edit.gainDb <= 24.0f
            && edit.timingOffsetSeconds >= -10.0
            && edit.timingOffsetSeconds <= 10.0
            && edit.timingScale >= 0.25f && edit.timingScale <= 4.0f
            && edit.transition >= 0.0f && edit.transition <= 1.0f;
    }

    inline std::string descriptionFor (const Inspector& inspector)
    {
        if (inspector.noteIds.empty()) return "No vocal notes selected.";
        std::ostringstream text;
        text << inspector.noteIds.size() << " vocal note"
             << (inspector.noteIds.size() == 1 ? "" : "s") << " selected, ";
        if (inspector.editedNotes == 0) text << "none edited";
        else if (inspector.editedNotes == inspector.noteIds.size()) text << "all edited";
        else text << inspector.editedNotes << " edited";
        text << ", ";
        if (inspector.effectiveTargetMidi.mixed)
            text << "mixed target pitch";
        else
            text << "target " << vocal_editor_view::noteName (
                inspector.effectiveTargetMidi.value);
        text << ", ";
        if (inspector.drift.mixed) text << "mixed drift";
        else text << "drift " << (int) std::lround (inspector.drift.value * 100.0f)
                       << " percent";
        text << ", ";
        if (inspector.modulation.mixed) text << "mixed modulation";
        else text << "modulation "
                  << (int) std::lround (inspector.modulation.value * 100.0f)
                  << " percent";
        return text.str();
    }

    inline Inspector makeInspector (
        const dsp::vocal::Analysis& analysis,
        const std::vector<dsp::vocal::NoteRenderEdit>& edits,
        std::vector<int> selectedNoteIds)
    {
        Inspector result;
        if (analysis.cancelled || analysis.notes.size() > 4096
            || selectedNoteIds.size() > 4096)
        {
            result.invalid = true;
            result.error = "Invalid vocal inspector request.";
            return result;
        }
        std::unordered_map<int, const dsp::vocal::Note*> notes;
        notes.reserve (analysis.notes.size());
        for (const auto& note : analysis.notes)
            if (note.id <= 0 || ! std::isfinite (note.startSeconds)
                || ! std::isfinite (note.endSeconds)
                || note.startSeconds < 0.0 || note.endSeconds <= note.startSeconds
                || ! std::isfinite (note.centerMidi)
                || note.centerMidi < 0.0f || note.centerMidi > 127.0f
                || ! notes.emplace (note.id, &note).second)
            {
                result.invalid = true;
                result.error = "Malformed vocal inspector note state.";
                return result;
            }

        std::unordered_map<int, dsp::vocal::NoteRenderEdit> editsById;
        editsById.reserve (edits.size());
        for (const auto& edit : edits)
            if (! validEdit (edit) || ! editsById.emplace (edit.noteId, edit).second
                || notes.find (edit.noteId) == notes.end())
            {
                result.invalid = true;
                result.error = "Malformed vocal inspector edit state.";
                return result;
            }

        std::sort (selectedNoteIds.begin(), selectedNoteIds.end());
        selectedNoteIds.erase (std::unique (
            selectedNoteIds.begin(), selectedNoteIds.end()), selectedNoteIds.end());
        if (! selectedNoteIds.empty() && selectedNoteIds.front() <= 0)
        {
            result.invalid = true;
            result.error = "Invalid vocal inspector selection.";
            return result;
        }
        if (std::any_of (selectedNoteIds.begin(), selectedNoteIds.end(),
            [&notes] (int id) { return notes.find (id) == notes.end(); }))
        {
            result.invalid = true;
            result.error = "Vocal inspector selection targets a missing note.";
            return result;
        }
        result.noteIds = std::move (selectedNoteIds);

        for (int id : result.noteIds)
        {
            const auto found = editsById.find (id);
            const bool edited = found != editsById.end();
            if (edited) ++result.editedNotes;
            const dsp::vocal::NoteRenderEdit defaults;
            const auto& edit = edited ? found->second : defaults;
            const auto* note = notes[id];
            include (result.targetEnabled, edit.useTarget);
            include (result.effectiveTargetMidi,
                     edit.useTarget ? edit.targetMidi : note->centerMidi);
            include (result.pitchCenter, edit.pitchCenter);
            include (result.drift, edit.drift);
            include (result.modulation, edit.modulation);
            include (result.formantSemitones, edit.formantSemitones);
            include (result.gainDb, edit.gainDb);
            include (result.timingOffsetSeconds, edit.timingOffsetSeconds, 1.0e-9);
            include (result.timingScale, edit.timingScale);
            include (result.transition, edit.transition);
        }
        result.description = descriptionFor (result);
        return result;
    }
}
