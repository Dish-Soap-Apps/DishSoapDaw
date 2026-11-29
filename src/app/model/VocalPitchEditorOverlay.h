#pragma once

#include "VocalPitchEditorFrame.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_editor_overlay
{
    enum class GuideKind { split, sharedBoundary, playhead };

    struct Guide
    {
        GuideKind kind = GuideKind::split;
        double position = 0.0;
        std::string description;
    };

    struct GhostNote
    {
        int noteId = 0;
        vocal_editor_view::Rectangle bounds;
    };

    struct Input
    {
        vocal_editor_interaction::PointerTarget hover;
        vocal_editor_interaction::Intent previewIntent;
        std::optional<vocal_editor_view::Rectangle> lasso;
        std::optional<double> playheadSeconds;
    };

    struct Overlay
    {
        vocal_editor_interaction::PointerTarget hover;
        vocal_editor_view::Rectangle hoverBounds;
        std::optional<vocal_editor_view::Rectangle> hoverHandle;
        std::vector<GhostNote> ghostNotes;
        std::vector<Guide> verticalGuides;
        std::optional<vocal_editor_view::Rectangle> lasso;
        std::string description;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline Overlay invalidOverlay (std::string error)
    {
        Overlay result;
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline const vocal_editor_view::NoteBlob* findNote (
        const vocal_editor_frame::Frame& frame, int noteId) noexcept
    {
        const auto found = std::find_if (
            frame.snapshot.layout.notes.begin(),
            frame.snapshot.layout.notes.end(),
            [noteId] (const auto& note) { return note.noteId == noteId; });
        return found == frame.snapshot.layout.notes.end() ? nullptr : &*found;
    }

    inline bool validIntentIds (
        const vocal_editor_frame::Frame& frame,
        const vocal_editor_interaction::Intent& intent)
    {
        return ! intent.noteIds.empty()
            && std::all_of (intent.noteIds.begin(), intent.noteIds.end(),
                [&frame] (int id) { return findNote (frame, id) != nullptr; });
    }

    inline Overlay makeOverlay (const vocal_editor_frame::Frame& frame,
                                const Input& input)
    {
        if (! frame.ok()) return invalidOverlay (frame.error);
        const auto& viewport = frame.snapshot.layout.viewport;
        if (! viewport.valid())
            return invalidOverlay ("Invalid vocal editor overlay viewport.");
        Overlay result;
        std::ostringstream description;

        if (input.hover.valid())
        {
            const auto* note = findNote (frame, input.hover.noteId);
            if (note == nullptr)
                return invalidOverlay ("Vocal hover targets a missing note.");
            result.hover = input.hover;
            result.hoverBounds = note->bounds;
            if (input.hover.zone == vocal_editor_interaction::HitZone::leftEdge
                || input.hover.zone == vocal_editor_interaction::HitZone::rightEdge)
            {
                constexpr double handleWidth = 6.0;
                const double centre = input.hover.zone
                        == vocal_editor_interaction::HitZone::leftEdge
                    ? note->bounds.x : note->bounds.x + note->bounds.width;
                result.hoverHandle = vocal_editor_view::Rectangle {
                    centre - handleWidth * 0.5, note->bounds.y,
                    handleWidth, note->bounds.height
                };
            }
            description << "Hovering note " << note->noteId;
        }

        if (input.previewIntent.kind
            != vocal_editor_interaction::IntentKind::none)
        {
            const auto& intent = input.previewIntent;
            if (! intent.valid() || ! validIntentIds (frame, intent))
                return invalidOverlay ("Invalid vocal editor preview intent.");
            const double pixelsPerSecond = viewport.widthPixels
                / (viewport.endSeconds - viewport.startSeconds);
            const double pixelsPerSemitone = viewport.heightPixels
                / (viewport.highestMidi - viewport.lowestMidi);
            using Kind = vocal_editor_interaction::IntentKind;
            if (intent.kind == Kind::transposeSelection
                || intent.kind == Kind::moveSelection)
            {
                const double deltaX = intent.kind == Kind::moveSelection
                    ? intent.deltaSeconds * pixelsPerSecond : 0.0;
                const double deltaY = intent.kind == Kind::transposeSelection
                    ? -intent.deltaSemitones * pixelsPerSemitone : 0.0;
                for (int id : intent.noteIds)
                {
                    const auto* note = findNote (frame, id);
                    auto bounds = note->bounds;
                    bounds.x += deltaX;
                    bounds.y += deltaY;
                    result.ghostNotes.push_back ({ id, bounds });
                }
                description << (description.tellp() > 0 ? ", " : "")
                            << result.ghostNotes.size() << " note drag preview";
            }
            else if (intent.kind == Kind::resizeOutputEnd)
            {
                const auto* note = findNote (frame, intent.anchorNoteId);
                auto bounds = note->bounds;
                bounds.width = viewport.xForTime (
                    intent.requestedOutputEndSeconds) - bounds.x;
                if (bounds.width <= 0.0)
                    return invalidOverlay ("Invalid vocal resize preview.");
                result.ghostNotes.push_back ({ note->noteId, bounds });
                description << (description.tellp() > 0 ? ", " : "")
                            << "note resize preview";
            }
            else if (intent.kind == Kind::splitNote
                     || intent.kind == Kind::moveSharedBoundary)
            {
                const double output = vocal_editor_view::outputAtSource (
                    frame.snapshot.layout.timeAnchors,
                    intent.requestedSourceSeconds);
                const auto kind = intent.kind == Kind::splitNote
                    ? GuideKind::split : GuideKind::sharedBoundary;
                result.verticalGuides.push_back ({ kind,
                    viewport.xForTime (output),
                    intent.kind == Kind::splitNote
                        ? "Split position" : "Shared boundary position" });
                description << (description.tellp() > 0 ? ", " : "")
                            << result.verticalGuides.back().description;
            }
            else if (intent.kind == Kind::joinNotes)
            {
                const auto* left = findNote (frame, intent.noteIds[0]);
                result.verticalGuides.push_back ({ GuideKind::sharedBoundary,
                    viewport.xForTime (vocal_editor_view::outputAtSource (
                        frame.snapshot.layout.timeAnchors,
                        left->sourceEndSeconds)), "Join boundary" });
                description << (description.tellp() > 0 ? ", " : "")
                            << "Join boundary";
            }
        }

        if (input.lasso.has_value())
        {
            const auto& requested = *input.lasso;
            if (! requested.valid() || requested.width <= 0.0
                || requested.height <= 0.0)
                return invalidOverlay ("Invalid vocal editor lasso overlay.");
            const double left = std::clamp (
                requested.x, 0.0, viewport.widthPixels);
            const double top = std::clamp (
                requested.y, 0.0, viewport.heightPixels);
            const double right = std::clamp (
                requested.x + requested.width, 0.0, viewport.widthPixels);
            const double bottom = std::clamp (
                requested.y + requested.height, 0.0, viewport.heightPixels);
            if (right <= left || bottom <= top)
                return invalidOverlay ("Vocal editor lasso is outside the viewport.");
            result.lasso = vocal_editor_view::Rectangle {
                left, top, right - left, bottom - top
            };
            description << (description.tellp() > 0 ? ", " : "")
                        << "lasso selection";
        }

        if (input.playheadSeconds.has_value())
        {
            const double seconds = *input.playheadSeconds;
            if (! std::isfinite (seconds))
                return invalidOverlay ("Invalid vocal editor playhead.");
            if (seconds >= viewport.startSeconds
                && seconds <= viewport.endSeconds)
            {
                result.verticalGuides.push_back ({ GuideKind::playhead,
                    viewport.xForTime (seconds), "Playhead" });
                description << (description.tellp() > 0 ? ", " : "")
                            << "playhead";
            }
        }
        result.description = description.str();
        return result;
    }
}
