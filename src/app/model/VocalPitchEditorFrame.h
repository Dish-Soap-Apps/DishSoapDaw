#pragma once

#include "VocalPitchEditorActions.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>

namespace dishsoap::vocal_editor_frame
{
    class RevisionBuilder
    {
    public:
        template <typename Value,
                  std::enable_if_t<std::is_arithmetic_v<Value>
                    || std::is_enum_v<Value>, int> = 0>
        void add (Value value) noexcept
        {
            unsigned char bytes[sizeof (Value)] {};
            std::memcpy (bytes, &value, sizeof (Value));
            for (const auto byte : bytes)
            {
                hash ^= (uint64_t) byte;
                hash *= 1099511628211ULL;
            }
        }

        void add (const std::string& value) noexcept
        {
            add (value.size());
            for (const auto byte : value)
            {
                hash ^= (uint64_t) (unsigned char) byte;
                hash *= 1099511628211ULL;
            }
        }

        uint64_t value() const noexcept { return hash == 0 ? 1 : hash; }

    private:
        uint64_t hash = 1469598103934665603ULL;
    };

    inline uint64_t revisionFor (
        const vocal_editor_snapshot::Snapshot& snapshot, int focusedNoteId)
    {
        RevisionBuilder revision;
        const auto addRectangle = [&revision] (const auto& rectangle)
        {
            revision.add (rectangle.x);
            revision.add (rectangle.y);
            revision.add (rectangle.width);
            revision.add (rectangle.height);
        };
        const auto& viewport = snapshot.layout.viewport;
        revision.add (viewport.startSeconds);
        revision.add (viewport.endSeconds);
        revision.add (viewport.lowestMidi);
        revision.add (viewport.highestMidi);
        revision.add (viewport.widthPixels);
        revision.add (viewport.heightPixels);
        revision.add (snapshot.layout.notes.size());
        for (const auto& note : snapshot.layout.notes)
        {
            revision.add (note.noteId);
            revision.add (note.sourceStartSeconds);
            revision.add (note.sourceEndSeconds);
            revision.add (note.outputStartSeconds);
            revision.add (note.outputEndSeconds);
            revision.add (note.sourceMidi);
            revision.add (note.displayedMidi);
            revision.add (note.pitchEdited);
            revision.add (note.timingEdited);
            addRectangle (note.bounds);
        }
        revision.add (snapshot.layout.curves.size());
        for (const auto& curve : snapshot.layout.curves)
        {
            revision.add (curve.noteId);
            revision.add (curve.edited);
            revision.add (curve.points.size());
            for (const auto& point : curve.points)
            {
                revision.add (point.sourceSeconds);
                revision.add (point.outputSeconds);
                revision.add (point.sourceMidi);
                revision.add (point.displayedMidi);
                revision.add (point.clarity);
                revision.add (point.x);
                revision.add (point.y);
            }
        }
        revision.add (snapshot.layout.protectedRegions.size());
        for (const auto& region : snapshot.layout.protectedRegions)
        {
            revision.add (region.sourceStartSeconds);
            revision.add (region.sourceEndSeconds);
            revision.add (region.outputStartSeconds);
            revision.add (region.outputEndSeconds);
            revision.add (region.kind);
            addRectangle (region.bounds);
        }
        revision.add (snapshot.layout.timeAnchors.size());
        for (const auto& anchor : snapshot.layout.timeAnchors)
        {
            revision.add (anchor.sourceSeconds);
            revision.add (anchor.outputSeconds);
        }
        revision.add (snapshot.grid.timeSnapSeconds);
        revision.add (snapshot.grid.pitchSnapSemitones);
        revision.add (snapshot.grid.timeTicks.size());
        for (const auto& tick : snapshot.grid.timeTicks)
        {
            revision.add (tick.seconds);
            revision.add (tick.x);
            revision.add (tick.major);
            revision.add (tick.label);
        }
        revision.add (snapshot.grid.pitchRows.size());
        for (const auto& row : snapshot.grid.pitchRows)
        {
            revision.add (row.midi);
            revision.add (row.y);
            revision.add (row.inScale);
            revision.add (row.scaleRoot);
            revision.add (row.octaveBoundary);
            revision.add (row.label);
        }
        const auto addIds = [&revision] (const std::vector<int>& ids)
        {
            revision.add (ids.size());
            for (const auto id : ids) revision.add (id);
        };
        addIds (snapshot.inspector.noteIds);
        revision.add (snapshot.inspector.editedNotes);
        const auto addField = [&revision] (const auto& field)
        {
            revision.add (field.value);
            revision.add (field.available);
            revision.add (field.mixed);
        };
        addField (snapshot.inspector.targetEnabled);
        addField (snapshot.inspector.effectiveTargetMidi);
        addField (snapshot.inspector.pitchCenter);
        addField (snapshot.inspector.drift);
        addField (snapshot.inspector.modulation);
        addField (snapshot.inspector.formantSemitones);
        addField (snapshot.inspector.gainDb);
        addField (snapshot.inspector.timingOffsetSeconds);
        addField (snapshot.inspector.timingScale);
        addField (snapshot.inspector.transition);
        addIds (snapshot.visibleSelectedNoteIds);
        addIds (snapshot.joinNoteIds);
        addIds (snapshot.sharedBoundaryNoteIds);
        revision.add (snapshot.hiddenSelectedNotes);
        revision.add (snapshot.totalEditedNotes);
        revision.add (snapshot.bypassed);
        revision.add (snapshot.automaticCorrectionAllowed);
        revision.add (focusedNoteId);
        return revision.value();
    }

    struct Frame
    {
        vocal_editor_snapshot::Snapshot snapshot;
        vocal_editor_presentation::Scene scene;
        vocal_editor_actions::State actions;
        int focusedNoteId = 0;
        uint64_t revision = 0;
        std::string focusedDescription;
        std::string description;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline Frame invalidFrame (std::string error)
    {
        Frame result;
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline Frame makeFrame (vocal_editor_snapshot::Snapshot snapshot,
                            int focusedNoteId)
    {
        if (! snapshot.ok()) return invalidFrame (snapshot.error);
        auto scene = vocal_editor_presentation::makeScene (
            snapshot, focusedNoteId);
        if (! scene.ok()) return invalidFrame (scene.error);
        auto actions = vocal_editor_actions::makeState (
            snapshot, focusedNoteId);
        if (! actions.ok()) return invalidFrame (actions.error);

        Frame result;
        result.snapshot = std::move (snapshot);
        result.scene = std::move (scene);
        result.actions = std::move (actions);
        result.focusedNoteId = focusedNoteId;
        result.revision = revisionFor (result.snapshot, focusedNoteId);
        if (focusedNoteId > 0)
        {
            const auto found = std::find_if (
                result.scene.accessibilityOrder.begin(),
                result.scene.accessibilityOrder.end(),
                [focusedNoteId] (const auto& item)
                {
                    return item.noteId == focusedNoteId;
                });
            if (found == result.scene.accessibilityOrder.end())
                return invalidFrame ("Unresolved vocal editor frame focus.");
            result.focusedDescription = found->description;
        }
        std::ostringstream text;
        text << result.snapshot.description << ". "
             << result.actions.description;
        if (! result.focusedDescription.empty())
            text << ". Focused: " << result.focusedDescription;
        result.description = text.str();
        return result;
    }
}
