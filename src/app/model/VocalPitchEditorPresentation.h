#pragma once

#include "VocalPitchEditorSnapshot.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_presentation
{
    enum class PaintLayer
    {
        pitchGrid,
        timeGrid,
        protectedRegions,
        sourceCurves,
        correctedCurves,
        notes,
        selectionOutlines,
        labels
    };

    inline constexpr std::array<PaintLayer, 8> paintOrder {
        PaintLayer::pitchGrid,
        PaintLayer::timeGrid,
        PaintLayer::protectedRegions,
        PaintLayer::sourceCurves,
        PaintLayer::correctedCurves,
        PaintLayer::notes,
        PaintLayer::selectionOutlines,
        PaintLayer::labels
    };

    enum class GridTone { minor, major, scale, root, octave };
    enum class CurveTone { source, corrected };
    enum class NoteTone { detected, pitchEdited, timingEdited, pitchAndTimingEdited };
    enum class ProtectionTone { unvoiced, sibilant };

    struct Point
    {
        double x = 0.0;
        double y = 0.0;
    };

    struct GridLine
    {
        double position = 0.0;
        GridTone tone = GridTone::minor;
        std::string label;
    };

    struct Curve
    {
        int noteId = 0;
        CurveTone tone = CurveTone::source;
        bool selected = false;
        std::vector<Point> points;
    };

    struct ProtectedOverlay
    {
        vocal_editor_view::Rectangle bounds;
        ProtectionTone tone = ProtectionTone::unvoiced;
        std::string description;
    };

    struct Note
    {
        int noteId = 0;
        vocal_editor_view::Rectangle bounds;
        NoteTone tone = NoteTone::detected;
        bool selected = false;
        bool focused = false;
        std::string label;
        std::string description;
    };

    struct SelectionOutline
    {
        int noteId = 0;
        vocal_editor_view::Rectangle bounds;
        bool focused = false;
    };

    struct AccessibilityItem
    {
        int noteId = 0;
        size_t ordinal = 0;
        vocal_editor_view::Rectangle bounds;
        bool selected = false;
        bool focused = false;
        std::string label;
        std::string description;
    };

    struct Scene
    {
        vocal_editor_view::Viewport viewport;
        std::vector<GridLine> pitchGrid;
        std::vector<GridLine> timeGrid;
        std::vector<ProtectedOverlay> protectedRegions;
        std::vector<Curve> sourceCurves;
        std::vector<Curve> correctedCurves;
        std::vector<Note> notes;
        std::vector<SelectionOutline> selectionOutlines;
        std::vector<AccessibilityItem> accessibilityOrder;
        size_t hiddenSelectedNotes = 0;
        std::string description;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline Scene invalidScene (std::string error)
    {
        Scene result;
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline NoteTone noteTone (const vocal_editor_view::NoteBlob& note) noexcept
    {
        if (note.pitchEdited && note.timingEdited)
            return NoteTone::pitchAndTimingEdited;
        if (note.pitchEdited) return NoteTone::pitchEdited;
        if (note.timingEdited) return NoteTone::timingEdited;
        return NoteTone::detected;
    }

    inline GridTone pitchTone (const vocal_editor_grid::PitchRow& row) noexcept
    {
        if (row.scaleRoot) return GridTone::root;
        if (row.octaveBoundary) return GridTone::octave;
        if (row.inScale) return GridTone::scale;
        return GridTone::minor;
    }

    inline std::string protectedDescription (
        const vocal_editor_view::ProtectedRegion& region)
    {
        std::ostringstream text;
        text << (region.kind == dsp::vocal::FrameKind::sibilant
                    ? "Protected sibilant region, "
                    : "Protected unvoiced region, ")
             << region.outputStartSeconds << " to "
             << region.outputEndSeconds << " seconds";
        return text.str();
    }

    inline bool validRectangle (const vocal_editor_view::Rectangle& bounds,
                                const vocal_editor_view::Viewport& viewport) noexcept
    {
        return bounds.valid() && bounds.width > 0.0 && bounds.height > 0.0
            && bounds.x >= 0.0 && bounds.y >= 0.0
            && bounds.x + bounds.width <= viewport.widthPixels + 1.0e-7
            && bounds.y + bounds.height <= viewport.heightPixels + 1.0e-7;
    }

    inline Scene makeScene (const vocal_editor_snapshot::Snapshot& snapshot,
                            int focusedNoteId = 0)
    {
        if (! snapshot.ok() || ! snapshot.layout.ok() || ! snapshot.grid.ok()
            || ! snapshot.inspector.ok() || ! snapshot.layout.viewport.valid()
            || focusedNoteId < 0)
            return invalidScene ("Invalid vocal editor presentation snapshot.");

        const auto& viewport = snapshot.layout.viewport;
        if (! std::is_sorted (snapshot.visibleSelectedNoteIds.begin(),
                              snapshot.visibleSelectedNoteIds.end())
            || std::adjacent_find (snapshot.visibleSelectedNoteIds.begin(),
                                   snapshot.visibleSelectedNoteIds.end())
                != snapshot.visibleSelectedNoteIds.end()
            || snapshot.visibleSelectedNoteIds.size() > snapshot.inspector.noteIds.size()
            || snapshot.hiddenSelectedNotes != snapshot.inspector.noteIds.size()
                - snapshot.visibleSelectedNoteIds.size())
            return invalidScene ("Invalid vocal editor presentation selection.");

        const std::set<int> selected (
            snapshot.visibleSelectedNoteIds.begin(),
            snapshot.visibleSelectedNoteIds.end());
        std::unordered_map<int, const vocal_editor_view::PitchCurve*> curves;
        curves.reserve (snapshot.layout.curves.size());
        for (const auto& curve : snapshot.layout.curves)
            if (curve.noteId <= 0 || ! curves.emplace (curve.noteId, &curve).second)
                return invalidScene ("Invalid vocal editor presentation curves.");

        Scene result;
        result.viewport = viewport;
        result.hiddenSelectedNotes = snapshot.hiddenSelectedNotes;
        result.description = snapshot.description;

        result.pitchGrid.reserve (snapshot.grid.pitchRows.size());
        for (const auto& row : snapshot.grid.pitchRows)
        {
            if (! std::isfinite (row.y) || row.y < -1.0e-7
                || row.y > viewport.heightPixels + 1.0e-7)
                return invalidScene ("Invalid vocal editor pitch-grid geometry.");
            result.pitchGrid.push_back ({ row.y, pitchTone (row), row.label });
        }
        result.timeGrid.reserve (snapshot.grid.timeTicks.size());
        for (const auto& tick : snapshot.grid.timeTicks)
        {
            if (! std::isfinite (tick.x) || tick.x < -1.0e-7
                || tick.x > viewport.widthPixels + 1.0e-7)
                return invalidScene ("Invalid vocal editor time-grid geometry.");
            result.timeGrid.push_back ({ tick.x,
                tick.major ? GridTone::major : GridTone::minor, tick.label });
        }

        result.protectedRegions.reserve (snapshot.layout.protectedRegions.size());
        for (const auto& region : snapshot.layout.protectedRegions)
        {
            if (! validRectangle (region.bounds, viewport)
                || region.kind == dsp::vocal::FrameKind::voiced)
                return invalidScene ("Invalid vocal editor protection geometry.");
            result.protectedRegions.push_back ({
                region.bounds,
                region.kind == dsp::vocal::FrameKind::sibilant
                    ? ProtectionTone::sibilant : ProtectionTone::unvoiced,
                protectedDescription (region)
            });
        }

        std::set<int> visibleIds;
        result.notes.reserve (snapshot.layout.notes.size());
        result.accessibilityOrder.reserve (snapshot.layout.notes.size());
        for (const auto& note : snapshot.layout.notes)
        {
            if (note.noteId <= 0 || ! visibleIds.insert (note.noteId).second
                || ! validRectangle (note.bounds, viewport))
                return invalidScene ("Invalid vocal editor note geometry.");
            const bool isSelected = selected.find (note.noteId) != selected.end();
            const bool isFocused = focusedNoteId == note.noteId;
            const auto description = vocal_editor_view::describe (note, isSelected);
            const auto label = vocal_editor_view::noteName (note.displayedMidi);
            result.notes.push_back ({ note.noteId, note.bounds, noteTone (note),
                                      isSelected, isFocused, label, description });
            if (isSelected)
                result.selectionOutlines.push_back ({
                    note.noteId, note.bounds, isFocused
                });
            result.accessibilityOrder.push_back ({
                note.noteId, result.accessibilityOrder.size() + 1, note.bounds,
                isSelected, isFocused, label, description
            });

            const auto foundCurve = curves.find (note.noteId);
            if (foundCurve == curves.end())
                return invalidScene ("Missing vocal editor presentation curve.");
            Curve source { note.noteId, CurveTone::source, isSelected, {} };
            Curve corrected { note.noteId, CurveTone::corrected, isSelected, {} };
            source.points.reserve (foundCurve->second->points.size());
            corrected.points.reserve (foundCurve->second->points.size());
            for (const auto& point : foundCurve->second->points)
            {
                const double sourceY = viewport.yForMidi (point.sourceMidi);
                if (! std::isfinite (point.x) || ! std::isfinite (point.y)
                    || ! std::isfinite (sourceY))
                    return invalidScene ("Invalid vocal editor curve geometry.");
                source.points.push_back ({ point.x, sourceY });
                corrected.points.push_back ({ point.x, point.y });
            }
            result.sourceCurves.push_back (std::move (source));
            result.correctedCurves.push_back (std::move (corrected));
            curves.erase (foundCurve);
        }

        if (! curves.empty()
            || ! std::includes (snapshot.inspector.noteIds.begin(),
                                snapshot.inspector.noteIds.end(),
                                snapshot.visibleSelectedNoteIds.begin(),
                                snapshot.visibleSelectedNoteIds.end())
            || std::any_of (snapshot.visibleSelectedNoteIds.begin(),
                            snapshot.visibleSelectedNoteIds.end(),
                            [&visibleIds] (int id)
                            {
                                return visibleIds.find (id) == visibleIds.end();
                            })
            || (focusedNoteId != 0
                && visibleIds.find (focusedNoteId) == visibleIds.end()))
            return invalidScene ("Unresolved vocal editor presentation identity.");

        return result;
    }
}
