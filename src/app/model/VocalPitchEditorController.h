#pragma once

#include "VocalPitchEditorInteraction.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace dishsoap::vocal_editor_controller
{
    enum class NavigationDirection { previous, next };

    struct PointerDownResult
    {
        vocal_editor_interaction::PointerTarget target;
        std::vector<int> dragNoteIds;
        bool beginLasso = false;
        bool selectionChanged = false;
        bool canDrag() const noexcept
        {
            return target.valid() && ! dragNoteIds.empty();
        }
    };

    inline std::vector<int> navigationOrder (
        const vocal_editor_view::Layout& layout)
    {
        if (! layout.ok()) return {};
        auto notes = layout.notes;
        std::sort (notes.begin(), notes.end(), [] (const auto& left, const auto& right)
        {
            if (std::abs (left.outputStartSeconds - right.outputStartSeconds) > 1.0e-9)
                return left.outputStartSeconds < right.outputStartSeconds;
            if (std::abs (left.displayedMidi - right.displayedMidi) > 1.0e-6f)
                return left.displayedMidi > right.displayedMidi;
            return left.noteId < right.noteId;
        });
        std::vector<int> result;
        result.reserve (notes.size());
        for (const auto& note : notes) result.push_back (note.noteId);
        return result;
    }

    class Controller
    {
    public:
        PointerDownResult pointerDown (
            const vocal_editor_view::Layout& layout, double x, double y,
            vocal_editor_view::SelectionMode mode =
                vocal_editor_view::SelectionMode::replace)
        {
            PointerDownResult result;
            if (! layout.ok() || ! std::isfinite (x) || ! std::isfinite (y))
                return result;
            const auto before = selected.ids();
            result.target = vocal_editor_interaction::targetAt (layout, x, y);
            if (! result.target.valid())
            {
                if (mode == vocal_editor_view::SelectionMode::replace)
                {
                    selected.clear();
                    focused = 0;
                }
                result.beginLasso = true;
                result.selectionChanged = before != selected.ids();
                return result;
            }

            focused = result.target.noteId;
            if (mode == vocal_editor_view::SelectionMode::replace)
            {
                // Pressing an already selected note begins a group drag without
                // collapsing the selection. A plain press on an unselected note
                // starts a new selection.
                if (! selected.contains (result.target.noteId))
                    selected.select (result.target.noteId);
            }
            else
            {
                selected.select (result.target.noteId, mode);
            }
            if (selected.contains (result.target.noteId))
                result.dragNoteIds.assign (selected.ids().begin(), selected.ids().end());
            else
                focused = selected.anchorId();
            result.selectionChanged = before != selected.ids();
            return result;
        }

        std::vector<int> finishLasso (
            const vocal_editor_view::Layout& layout,
            double startX, double startY, double endX, double endY,
            vocal_editor_view::SelectionMode mode =
                vocal_editor_view::SelectionMode::replace)
        {
            if (! layout.ok() || ! std::isfinite (startX)
                || ! std::isfinite (startY) || ! std::isfinite (endX)
                || ! std::isfinite (endY))
                return {};
            const auto hits = vocal_editor_view::notesInLasso (
                layout, vocal_editor_interaction::normalisedLasso (
                    startX, startY, endX, endY));
            if (mode == vocal_editor_view::SelectionMode::replace)
                selected.selectMany (hits, false);
            else if (mode == vocal_editor_view::SelectionMode::add)
                selected.selectMany (hits, true);
            else
                for (int id : hits)
                    selected.select (id, vocal_editor_view::SelectionMode::toggle);
            focused = selected.anchorId();
            return hits;
        }

        bool navigate (const vocal_editor_view::Layout& layout,
                       NavigationDirection direction, bool extendSelection = false)
        {
            if (! layout.ok()) return false;
            const auto order = navigationOrder (layout);
            if (order.empty()) return false;
            const auto found = std::find (order.begin(), order.end(), focused);
            int index = 0;
            if (found == order.end())
                index = direction == NavigationDirection::next
                    ? 0 : (int) order.size() - 1;
            else
            {
                index = (int) std::distance (order.begin(), found)
                    + (direction == NavigationDirection::next ? 1 : -1);
                if (index < 0 || index >= (int) order.size()) return false;
            }
            focused = order[(size_t) index];
            selected.select (focused, extendSelection
                ? vocal_editor_view::SelectionMode::add
                : vocal_editor_view::SelectionMode::replace);
            return true;
        }

        void reconcile (const vocal_editor_view::Layout& layout)
        {
            if (! layout.ok())
            {
                selected.clear();
                focused = 0;
                return;
            }
            selected.retainVisible (layout);
            const auto found = std::find_if (layout.notes.begin(), layout.notes.end(),
                [this] (const auto& note) { return note.noteId == focused; });
            if (found == layout.notes.end()) focused = selected.anchorId();
        }

        std::string focusedDescription (
            const vocal_editor_view::Layout& layout) const
        {
            if (! layout.ok()) return {};
            const auto found = std::find_if (layout.notes.begin(), layout.notes.end(),
                [this] (const auto& note) { return note.noteId == focused; });
            return found == layout.notes.end() ? std::string {}
                : vocal_editor_view::describe (*found, selected.contains (focused));
        }

        const vocal_editor_view::Selection& selection() const noexcept
        {
            return selected;
        }

        int focusedNoteId() const noexcept { return focused; }

        bool restore (const vocal_editor_view::Layout& layout,
                      const std::vector<int>& noteIds, int focusedNoteId)
        {
            if (! layout.ok() || focusedNoteId < 0
                || ! std::is_sorted (noteIds.begin(), noteIds.end())
                || std::adjacent_find (noteIds.begin(), noteIds.end())
                    != noteIds.end())
                return false;
            const auto visible = [&layout] (int id)
            {
                return id > 0 && std::any_of (
                    layout.notes.begin(), layout.notes.end(),
                    [id] (const auto& note) { return note.noteId == id; });
            };
            if (! std::all_of (noteIds.begin(), noteIds.end(), visible)
                || (focusedNoteId != 0 && ! visible (focusedNoteId)))
                return false;
            selected.clear();
            selected.selectMany (noteIds, false);
            focused = focusedNoteId;
            return true;
        }

        void clear() noexcept
        {
            selected.clear();
            focused = 0;
        }

    private:
        vocal_editor_view::Selection selected;
        int focused = 0;
    };
}
