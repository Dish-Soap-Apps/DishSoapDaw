#pragma once

#include "MusicXml.h"
#include "../model/ProjectModel.h"

#include <cmath>

namespace dishsoap::musicxml
{
    struct ApplyResult
    {
        int notesAdded = 0;
        double endQuarter = 0.0;
        juce::String error;
        bool ok() const noexcept { return error.isEmpty(); }
    };

    // Validates the entire document before beginning one undoable mutation.
    // A rejected import therefore cannot partially clear or populate a Source.
    inline ApplyResult applyToMidiSource (ProjectModel& model,
                                          juce::ValueTree midiSource,
                                          const Document& document,
                                          double offsetQuarter,
                                          bool replaceExisting,
                                          const juce::String& undoName)
    {
        ApplyResult result;
        if (! midiSource.isValid() || midiSource[ids::type].toString() != "midi")
        {
            result.error = "The destination is not a MIDI source.";
            return result;
        }
        if (document.notes.size() > maxNotes || ! std::isfinite (offsetQuarter))
        {
            result.error = "The MusicXML import exceeds the supported note bounds.";
            return result;
        }
        for (const auto& note : document.notes)
            if (note.midi < 0 || note.midi > 127 || note.channel < 1 || note.channel > 16
                || ! std::isfinite (note.startQuarter)
                || ! std::isfinite (note.lengthQuarters)
                || ! std::isfinite ((double) note.velocity)
                || note.startQuarter + offsetQuarter < 0.0
                || note.lengthQuarters <= 0.0 || note.velocity < 0.0f || note.velocity > 1.0f)
            {
                result.error = "The MusicXML import contains an invalid note.";
                return result;
            }

        model.undo.beginNewTransaction (undoName);
        auto notes = ProjectModel::getNotes (midiSource);
        if (replaceExisting)
            while (notes.getNumChildren() > 0)
                model.removeNote (notes.getChild (notes.getNumChildren() - 1));

        for (const auto& item : document.notes)
        {
            auto note = model.addNoteBeats (midiSource, item.midi,
                item.startQuarter + offsetQuarter, item.lengthQuarters, item.velocity);
            model.setNoteChannel (note, item.channel);
            result.endQuarter = juce::jmax (result.endQuarter,
                item.startQuarter + offsetQuarter + item.lengthQuarters);
            ++result.notesAdded;
        }
        return result;
    }
}
