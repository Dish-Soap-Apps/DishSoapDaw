#pragma once

#include "MusicMath.h"
#include "VocalPitchEditorViewState.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace dishsoap::vocal_editor_grid
{
    struct Options
    {
        double minimumTickPixels = 48.0;
        double minimumMajorPixels = 180.0;
        int scaleRoot = 0;
        int scaleMode = 0;

        bool valid() const noexcept
        {
            return std::isfinite (minimumTickPixels)
                && std::isfinite (minimumMajorPixels)
                && minimumTickPixels >= 4.0 && minimumTickPixels <= 500.0
                && minimumMajorPixels >= minimumTickPixels
                && minimumMajorPixels <= 2000.0;
        }
    };

    struct TimeTick
    {
        double seconds = 0.0;
        double x = 0.0;
        bool major = false;
        std::string label;
    };

    struct PitchRow
    {
        int midi = 60;
        double y = 0.0;
        bool inScale = false;
        bool scaleRoot = false;
        bool octaveBoundary = false;
        std::string label;
    };

    struct Grid
    {
        double timeSnapSeconds = 0.0;
        float pitchSnapSemitones = 1.0f;
        std::vector<TimeTick> timeTicks;
        std::vector<PitchRow> pitchRows;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline double niceInterval (double minimumSeconds) noexcept
    {
        if (! std::isfinite (minimumSeconds) || minimumSeconds <= 0.0)
            return 0.0;
        const double magnitude = std::pow (
            10.0, std::floor (std::log10 (minimumSeconds)));
        const double normalised = minimumSeconds / magnitude;
        const double multiplier = normalised <= 1.0 ? 1.0
            : normalised <= 2.0 ? 2.0
            : normalised <= 5.0 ? 5.0 : 10.0;
        return multiplier * magnitude;
    }

    inline std::string timeLabel (double seconds, double interval)
    {
        int decimals = 0;
        if (interval < 1.0)
            decimals = std::clamp (
                (int) std::ceil (-std::log10 (interval) - 1.0e-9), 0, 6);
        std::ostringstream text;
        text << std::fixed << std::setprecision (decimals) << seconds << " s";
        return text.str();
    }

    inline Grid makeGrid (const vocal_editor_view::Viewport& viewport,
                           Options options = {})
    {
        Grid result;
        if (! viewport.valid() || ! options.valid()
            || viewport.startSeconds < 0.0
            || viewport.lowestMidi < 0.0f || viewport.highestMidi > 127.0f)
        {
            result.invalid = true;
            result.error = "Invalid vocal editor grid request.";
            return result;
        }

        const double secondsPerPixel = (viewport.endSeconds - viewport.startSeconds)
            / viewport.widthPixels;
        result.timeSnapSeconds = niceInterval (
            secondsPerPixel * options.minimumTickPixels);
        if (! std::isfinite (result.timeSnapSeconds)
            || result.timeSnapSeconds <= 0.0)
        {
            result.invalid = true;
            result.error = "Vocal editor time grid is out of range.";
            return result;
        }
        const double tickPixels = result.timeSnapSeconds / secondsPerPixel;
        const int majorEvery = std::max (1,
            (int) std::ceil (options.minimumMajorPixels / tickPixels));
        const double firstIndexValue = std::ceil (
            viewport.startSeconds / result.timeSnapSeconds - 1.0e-9);
        const double lastIndexValue = std::floor (
            viewport.endSeconds / result.timeSnapSeconds + 1.0e-9);
        if (! std::isfinite (firstIndexValue) || ! std::isfinite (lastIndexValue)
            || lastIndexValue < firstIndexValue
            || lastIndexValue - firstIndexValue > 4096.0
            || firstIndexValue < (double) std::numeric_limits<long long>::lowest()
            || lastIndexValue >= (double) std::numeric_limits<long long>::max())
        {
            result.invalid = true;
            result.error = "Vocal editor time grid has too many ticks.";
            return result;
        }
        const auto firstIndex = (long long) firstIndexValue;
        const auto lastIndex = (long long) lastIndexValue;
        result.timeTicks.reserve ((size_t) (lastIndex - firstIndex + 1));
        for (long long index = firstIndex; index <= lastIndex; ++index)
        {
            const double seconds = (double) index * result.timeSnapSeconds;
            const bool major = index % majorEvery == 0;
            result.timeTicks.push_back ({
                seconds, viewport.xForTime (seconds), major,
                major ? timeLabel (seconds, result.timeSnapSeconds) : std::string {}
            });
        }

        const auto key = music::KeySignatureMap::sanitise ({
            options.scaleRoot, options.scaleMode
        });
        const int firstMidi = std::max (0, (int) std::ceil (viewport.lowestMidi));
        const int lastMidi = std::min (127, (int) std::floor (viewport.highestMidi));
        if (lastMidi >= firstMidi)
        {
            result.pitchRows.reserve ((size_t) (lastMidi - firstMidi + 1));
            for (int midi = firstMidi; midi <= lastMidi; ++midi)
            {
                const int pitchClass = midi % 12;
                result.pitchRows.push_back ({
                    midi, viewport.yForMidi ((float) midi),
                    music::isInScale (midi, key.root, key.mode),
                    pitchClass == key.root, pitchClass == 0,
                    vocal_editor_view::noteName ((float) midi)
                });
            }
        }
        return result;
    }
}
