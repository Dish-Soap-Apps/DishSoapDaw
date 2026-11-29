#pragma once

#include "VocalPitchEditorFrame.h"
#include "VocalPitchEditorViewport.h"

#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace dishsoap::vocal_editor_viewport_input
{
    enum class Kind { none, panPixels, zoomTime, zoomPitch };

    struct Request
    {
        Kind kind = Kind::none;
        uint64_t frameRevision = 0;
        double deltaX = 0.0;
        double deltaY = 0.0;
        double anchor = 0.0;
        double factor = 1.0;
        std::string label;
        bool invalid = false;
        std::string error;

        bool enabled() const noexcept
        {
            return ! invalid && kind != Kind::none;
        }
    };

    struct Result
    {
        std::optional<vocal_editor_view::Viewport> viewport;
        bool accepted = false;
        bool changed = false;
        bool frameNeedsRefresh = false;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline Request invalidRequest (std::string error)
    {
        Request result;
        result.invalid = true;
        result.error = std::move (error);
        return result;
    }

    inline Request panPixels (const vocal_editor_frame::Frame& frame,
                              double deltaX, double deltaY)
    {
        if (! frame.ok()) return invalidRequest (frame.error);
        if (! std::isfinite (deltaX) || ! std::isfinite (deltaY))
            return invalidRequest ("Invalid vocal viewport pan input.");
        Request result;
        result.kind = Kind::panPixels;
        result.frameRevision = frame.revision;
        result.deltaX = deltaX;
        result.deltaY = deltaY;
        result.label = "Pan vocal editor";
        return result;
    }

    inline Request zoomTime (const vocal_editor_frame::Frame& frame,
                             double anchorX, double factor)
    {
        if (! frame.ok()) return invalidRequest (frame.error);
        const auto& viewport = frame.snapshot.layout.viewport;
        if (! std::isfinite (anchorX) || ! std::isfinite (factor)
            || anchorX < 0.0 || anchorX > viewport.widthPixels
            || factor <= 0.0)
            return invalidRequest ("Invalid vocal time-zoom input.");
        Request result;
        result.kind = Kind::zoomTime;
        result.frameRevision = frame.revision;
        result.anchor = anchorX;
        result.factor = factor;
        result.label = "Zoom vocal editor time";
        return result;
    }

    inline Request zoomPitch (const vocal_editor_frame::Frame& frame,
                              double anchorY, double factor)
    {
        if (! frame.ok()) return invalidRequest (frame.error);
        const auto& viewport = frame.snapshot.layout.viewport;
        if (! std::isfinite (anchorY) || ! std::isfinite (factor)
            || anchorY < 0.0 || anchorY > viewport.heightPixels
            || factor <= 0.0)
            return invalidRequest ("Invalid vocal pitch-zoom input.");
        Request result;
        result.kind = Kind::zoomPitch;
        result.frameRevision = frame.revision;
        result.anchor = anchorY;
        result.factor = factor;
        result.label = "Zoom vocal editor pitch";
        return result;
    }

    inline bool sameViewport (const vocal_editor_view::Viewport& left,
                              const vocal_editor_view::Viewport& right) noexcept
    {
        return std::abs (left.startSeconds - right.startSeconds) <= 1.0e-9
            && std::abs (left.endSeconds - right.endSeconds) <= 1.0e-9
            && std::abs (left.lowestMidi - right.lowestMidi) <= 1.0e-6f
            && std::abs (left.highestMidi - right.highestMidi) <= 1.0e-6f
            && std::abs (left.widthPixels - right.widthPixels) <= 1.0e-9
            && std::abs (left.heightPixels - right.heightPixels) <= 1.0e-9;
    }

    inline Result dispatch (const vocal_editor_frame::Frame& frame,
                            const Request& request,
                            const vocal_editor_viewport::Limits& limits)
    {
        if (! frame.ok() || request.invalid || ! request.enabled()
            || request.frameRevision != frame.revision || ! limits.valid())
        {
            Result result;
            result.invalid = true;
            result.error = ! frame.ok() ? frame.error
                : request.invalid ? request.error
                : ! request.enabled() ? "Disabled vocal viewport request."
                : request.frameRevision != frame.revision
                    ? "Vocal viewport request belongs to another frame."
                    : "Invalid vocal viewport limits.";
            return result;
        }

        const auto& current = frame.snapshot.layout.viewport;
        std::optional<vocal_editor_view::Viewport> viewport;
        if (request.kind == Kind::panPixels)
        {
            const double secondsPerPixel =
                (current.endSeconds - current.startSeconds)
                / current.widthPixels;
            const float semitonesPerPixel =
                (current.highestMidi - current.lowestMidi)
                / (float) current.heightPixels;
            const double deltaSeconds = request.deltaX * secondsPerPixel;
            const double deltaSemitones = -request.deltaY
                * (double) semitonesPerPixel;
            if (std::isfinite (deltaSeconds)
                && std::isfinite (deltaSemitones)
                && std::abs (deltaSemitones)
                    <= (double) std::numeric_limits<float>::max())
                viewport = vocal_editor_viewport::pan (
                    current, limits, deltaSeconds, (float) deltaSemitones);
        }
        else if (request.kind == Kind::zoomTime)
            viewport = vocal_editor_viewport::zoomTimeAtX (
                current, limits, request.anchor, request.factor);
        else if (request.kind == Kind::zoomPitch)
            viewport = vocal_editor_viewport::zoomPitchAtY (
                current, limits, request.anchor, request.factor);

        if (! viewport.has_value())
        {
            Result result;
            result.invalid = true;
            result.error = "Vocal viewport input cannot be resolved safely.";
            return result;
        }
        Result result;
        result.viewport = viewport;
        result.accepted = true;
        result.changed = ! sameViewport (current, *viewport);
        result.frameNeedsRefresh = result.changed;
        return result;
    }
}
