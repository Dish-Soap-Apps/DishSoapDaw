#pragma once

#include "ProjectModel.h"
#include <cmath>

namespace dishsoap::midi_multiclip
{
    inline double toEditorTime (const ProjectModel& model,
                                const juce::ValueTree& activeClip,
                                const juce::ValueTree& ownerClip,
                                double ownerSourceSeconds)
    {
        const double song = model.midiSourceSecondsToSongSeconds (
            ownerClip, ownerSourceSeconds);
        return model.songSecondsToMidiSourceSeconds (activeClip, song);
    }

    inline double fromEditorTime (const ProjectModel& model,
                                  const juce::ValueTree& activeClip,
                                  const juce::ValueTree& ownerClip,
                                  double editorSeconds)
    {
        const double song = model.midiSourceSecondsToSongSeconds (
            activeClip, editorSeconds);
        return model.songSecondsToMidiSourceSeconds (ownerClip, song);
    }

    // Active clip first, MIDI only, one occurrence per Source. Linked clones
    // deliberately remain one editable note set because editing their shared
    // Source already changes every occurrence.
    inline juce::Array<juce::ValueTree> uniqueEditableClips (
        const ProjectModel& model, const juce::ValueTree& activeClip,
        const juce::Array<juce::ValueTree>& candidates)
    {
        juce::Array<juce::ValueTree> result;
        juce::StringArray sourceIds;
        auto add = [&] (const juce::ValueTree& candidate)
        {
            // Dumpster cells are LauncherSlot nodes, but otherwise have the
            // same Source-backed MIDI shape as arrangement clips. Excluding
            // them here left the piano roll with an empty editable-note set:
            // drawing wrote to the Source, then the note immediately vanished
            // because painting/hit-testing could not see it.
            if (! candidate.isValid() || ! candidate.isAChildOf (model.state)
                || (! candidate.hasType (ids::Clip)
                    && ! candidate.hasType (ids::LauncherSlot)))
                return;
            const auto source = model.getSourceById (candidate[ids::contentRef]);
            if (! source.isValid() || source[ids::type].toString() != "midi")
                return;
            const auto sourceId = source[ids::id].toString();
            if (sourceIds.contains (sourceId))
                return;
            sourceIds.add (sourceId);
            result.add (candidate);
        };
        add (activeClip);
        for (const auto& candidate : candidates)
            add (candidate);
        return result;
    }

    // Pencil drawing normally finds existing notes through the editor's
    // painted-note hit test. Check the Source as a final backstop too: if the
    // editor ever fails to expose a Source's notes, repeated clicks must not
    // silently stack copies at the same musical position.
    inline juce::ValueTree findNoteAtSourceStart (
        const ProjectModel& model, const juce::ValueTree& source,
        int pitch, double startSeconds, double toleranceSeconds = 1.0e-7)
    {
        if (! source.isValid())
            return {};

        for (const auto note : ProjectModel::getNotes (source))
            if ((int) note[ids::note] == pitch
                && std::abs (model.noteStartSeconds (note) - startSeconds)
                       <= toleranceSeconds)
                return note;

        return {};
    }
}
