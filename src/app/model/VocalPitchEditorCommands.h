#pragma once

#include "VocalPitchEditorInteraction.h"
#include "VocalPitchProjectState.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace dishsoap::vocal_editor_commands
{
    struct Options
    {
        double clipDurationSeconds = 0.0;
        vocal_project::PitchSnapMode pitchSnap =
            vocal_project::PitchSnapMode::none;
        int scaleRoot = 0;
        int scaleMode = 0;
    };

    struct Result
    {
        bool accepted = false;
        bool changed = false;
        bool renderPlanRejected = false;
        bool bypassed = false;
        size_t changedNotes = 0;
        int createdNoteId = 0;
    };

    inline bool validSelectionIntent (
        const vocal_editor_interaction::Intent& intent) noexcept
    {
        return ! intent.noteIds.empty()
            && std::all_of (intent.noteIds.begin(), intent.noteIds.end(),
                [] (int id) { return id > 0; })
            && std::is_sorted (intent.noteIds.begin(), intent.noteIds.end())
            && std::adjacent_find (intent.noteIds.begin(), intent.noteIds.end())
                == intent.noteIds.end()
            && std::binary_search (intent.noteIds.begin(), intent.noteIds.end(),
                                   intent.anchorNoteId);
    }

    inline Result applyIntent (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis,
        const vocal_editor_interaction::Intent& intent,
        const Options& options, juce::UndoManager* undo)
    {
        using vocal_editor_interaction::IntentKind;
        Result result;
        if (! intent.valid() || ! clip.hasType (ids::Clip)
            || fingerprint.isEmpty())
            return result;

        switch (intent.kind)
        {
            case IntentKind::transposeSelection:
            {
                if (! validSelectionIntent (intent)
                    || std::abs (intent.deltaSemitones)
                        > std::numeric_limits<float>::max())
                    return result;
                const auto applied = vocal_project::transposeClipNotes (
                    clip, fingerprint, analysis, intent.noteIds,
                    (float) intent.deltaSemitones, options.pitchSnap,
                    options.scaleRoot, options.scaleMode, undo);
                result.accepted = applied.applied;
                result.changedNotes = applied.changedNotes;
                result.changed = applied.changedNotes > 0;
                return result;
            }

            case IntentKind::moveSelection:
            {
                if (! validSelectionIntent (intent)
                    || ! std::isfinite (options.clipDurationSeconds)
                    || options.clipDurationSeconds <= 0.0)
                    return result;
                const auto applied = vocal_project::moveClipNotesTiming (
                    clip, fingerprint, analysis, intent.noteIds,
                    intent.deltaSeconds, options.clipDurationSeconds,
                    0.0, undo);
                result.accepted = applied.applied;
                result.renderPlanRejected = applied.renderPlanRejected;
                result.changedNotes = applied.changedNotes;
                result.changed = applied.changedNotes > 0;
                return result;
            }

            case IntentKind::resizeOutputEnd:
            {
                if (intent.noteIds != std::vector<int> { intent.anchorNoteId }
                    || ! std::isfinite (options.clipDurationSeconds)
                    || options.clipDurationSeconds <= 0.0)
                    return result;
                const auto applied = vocal_project::resizeClipNoteTiming (
                    clip, fingerprint, analysis, intent.anchorNoteId,
                    intent.requestedOutputEndSeconds,
                    options.clipDurationSeconds, 0.0, undo);
                result.accepted = applied.applied;
                result.renderPlanRejected = applied.renderPlanRejected;
                result.changed = applied.changed;
                result.changedNotes = applied.changed ? 1 : 0;
                return result;
            }

            case IntentKind::splitNote:
            {
                if (intent.noteIds != std::vector<int> { intent.anchorNoteId })
                    return result;
                result.createdNoteId = vocal_project::splitClipNote (
                    clip, fingerprint, analysis, intent.anchorNoteId,
                    intent.requestedSourceSeconds, undo);
                result.accepted = result.createdNoteId > 0;
                result.changed = result.accepted;
                result.changedNotes = result.accepted ? 1 : 0;
                return result;
            }

            case IntentKind::joinNotes:
            {
                if (intent.noteIds.size() != 2
                    || intent.noteIds[0] != intent.anchorNoteId
                    || intent.noteIds[1] <= 0
                    || intent.noteIds[1] == intent.anchorNoteId)
                    return result;
                result.accepted = vocal_project::joinClipNotes (
                    clip, fingerprint, analysis, intent.noteIds[0],
                    intent.noteIds[1], undo);
                result.changed = result.accepted;
                result.changedNotes = result.accepted ? 2 : 0;
                return result;
            }

            case IntentKind::moveSharedBoundary:
            {
                if (intent.noteIds.size() != 2
                    || intent.noteIds[0] != intent.anchorNoteId
                    || intent.noteIds[1] <= 0
                    || intent.noteIds[1] == intent.anchorNoteId)
                    return result;
                result.accepted = vocal_project::resizeClipNoteBoundary (
                    clip, fingerprint, analysis, intent.noteIds[0],
                    intent.noteIds[1], intent.requestedSourceSeconds, undo);
                result.changed = result.accepted;
                result.changedNotes = result.accepted ? 2 : 0;
                return result;
            }

            case IntentKind::none:
                return result;
        }
        return result;
    }

    inline Result applyControlPatch (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, std::vector<int> noteIds,
        const vocal_project::NoteControlPatch& patch, juce::UndoManager* undo)
    {
        Result result;
        const auto applied = vocal_project::updateClipNotesControls (
            clip, fingerprint, analysis, std::move (noteIds), patch, undo);
        result.accepted = applied.applied;
        result.changedNotes = applied.changedNotes;
        result.changed = applied.changedNotes > 0;
        return result;
    }

    inline Result resetSelection (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, std::vector<int> noteIds,
        juce::UndoManager* undo)
    {
        Result result;
        const auto applied = vocal_project::removeClipNoteEdits (
            clip, fingerprint, analysis, std::move (noteIds), undo);
        result.accepted = applied.applied;
        result.changedNotes = applied.changedNotes;
        result.changed = applied.changedNotes > 0;
        return result;
    }

    inline Result setBypassed (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, bool bypassed,
        juce::UndoManager* undo)
    {
        Result result;
        const auto before = vocal_project::resolveClipRenderState (
            clip, fingerprint, analysis);
        if (! before.ok()) return result;
        if (! vocal_project::setClipVocalEditsEnabled (
                clip, fingerprint, ! bypassed, undo))
            return result;
        const auto after = vocal_project::resolveClipRenderState (
            clip, fingerprint, analysis);
        if (! after.ok()) return result;
        result.accepted = true;
        result.bypassed = after.bypassed;
        result.changed = before.bypassed != after.bypassed;
        return result;
    }
}
