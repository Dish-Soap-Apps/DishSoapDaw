#pragma once

#include "VocalPitchEditorKeyboard.h"

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_accessibility
{
    enum class Role { editor, note, command };
    enum class AnnouncementPriority { none, polite, assertive };

    struct Node
    {
        std::string id;
        Role role = Role::editor;
        std::string label;
        std::string value;
        std::string description;
        vocal_editor_view::Rectangle bounds;
        bool selected = false;
        bool focused = false;
        bool enabled = true;
    };

    struct Tree
    {
        Node root;
        std::vector<Node> notes;
        std::vector<Node> commands;
        std::vector<std::string> traversalOrder;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    struct Announcement
    {
        AnnouncementPriority priority = AnnouncementPriority::none;
        std::string text;
        bool empty() const noexcept { return text.empty(); }
    };

    inline constexpr std::array<vocal_editor_keyboard::Command, 16> commandOrder {
        vocal_editor_keyboard::Command::navigatePrevious,
        vocal_editor_keyboard::Command::navigateNext,
        vocal_editor_keyboard::Command::pitchUp,
        vocal_editor_keyboard::Command::pitchDown,
        vocal_editor_keyboard::Command::timeEarlier,
        vocal_editor_keyboard::Command::timeLater,
        vocal_editor_keyboard::Command::resizeEarlier,
        vocal_editor_keyboard::Command::resizeLater,
        vocal_editor_keyboard::Command::boundaryEarlier,
        vocal_editor_keyboard::Command::boundaryLater,
        vocal_editor_keyboard::Command::splitNote,
        vocal_editor_keyboard::Command::joinNotes,
        vocal_editor_keyboard::Command::resetSelection,
        vocal_editor_keyboard::Command::fitSelection,
        vocal_editor_keyboard::Command::toggleBypass,
        vocal_editor_keyboard::Command::automaticAudition
    };

    inline Tree invalidTree (std::string error)
    {
        Tree result;
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline Tree makeTree (const vocal_editor_frame::Frame& frame)
    {
        if (! frame.ok()) return invalidTree (frame.error);
        Tree result;
        result.root.id = "vocal-editor";
        result.root.role = Role::editor;
        result.root.label = "Vocal pitch editor";
        result.root.value = frame.actions.bypassed
            ? "Corrections bypassed" : "Corrections active";
        result.root.description = frame.description;
        result.root.bounds = { 0.0, 0.0,
            frame.scene.viewport.widthPixels,
            frame.scene.viewport.heightPixels };
        result.root.focused = frame.focusedNoteId == 0;
        result.traversalOrder.push_back (result.root.id);

        result.notes.reserve (frame.scene.accessibilityOrder.size());
        for (const auto& item : frame.scene.accessibilityOrder)
        {
            Node node;
            node.id = "vocal-note-" + std::to_string (item.noteId);
            node.role = Role::note;
            node.label = item.label;
            node.value = "Note " + std::to_string (item.ordinal)
                + " of " + std::to_string (
                    frame.scene.accessibilityOrder.size());
            node.description = item.description;
            node.bounds = item.bounds;
            node.selected = item.selected;
            node.focused = item.focused;
            result.traversalOrder.push_back (node.id);
            result.notes.push_back (std::move (node));
        }

        result.commands.reserve (commandOrder.size());
        for (size_t index = 0; index < commandOrder.size(); ++index)
        {
            const auto command = commandOrder[index];
            const auto request = vocal_editor_keyboard::plan (frame, command);
            Node node;
            node.id = "vocal-command-" + std::to_string (index);
            node.role = Role::command;
            node.label = vocal_editor_keyboard::labelFor (command);
            node.value = vocal_editor_keyboard::shortcutFor (command);
            node.enabled = request.enabled();
            if (! node.enabled)
                node.description = request.invalid
                    ? request.error : request.disabledReason;
            result.traversalOrder.push_back (node.id);
            result.commands.push_back (std::move (node));
        }
        return result;
    }

    inline Announcement announceInitial (
        const vocal_editor_frame::Frame& frame)
    {
        if (! frame.ok())
            return { AnnouncementPriority::assertive, frame.error };
        return { AnnouncementPriority::polite, frame.description };
    }

    inline Announcement announceChange (
        const vocal_editor_frame::Frame& previous,
        const vocal_editor_frame::Frame& current)
    {
        if (! current.ok())
            return { AnnouncementPriority::assertive,
                     current.error.empty()
                        ? "Vocal editor is unavailable." : current.error };
        if (! previous.ok())
            return announceInitial (current);
        if (previous.focusedNoteId != current.focusedNoteId
            && ! current.focusedDescription.empty())
            return { AnnouncementPriority::polite,
                     current.focusedDescription };
        if (previous.snapshot.bypassed != current.snapshot.bypassed)
            return { AnnouncementPriority::polite,
                current.snapshot.bypassed
                    ? "Vocal corrections bypassed."
                    : "Vocal corrections active." };
        if (previous.snapshot.inspector.noteIds
            != current.snapshot.inspector.noteIds)
            return { AnnouncementPriority::polite,
                     current.snapshot.inspector.description };
        return {};
    }
}
