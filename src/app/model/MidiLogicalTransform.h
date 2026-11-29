#pragma once

#include <algorithm>
#include <cmath>

namespace dishsoap::midi_transform
{
    struct NoteFacts
    {
        int pitch = 60;
        int velocity = 100;       // MIDI 0..127
        int channel = 1;          // MIDI 1..16
        double songStart = 0.0;   // absolute project seconds
        double lengthSteps = 1.0; // current piano-roll grid steps
        double lengthSeconds = 0.25;
    };

    struct Filter
    {
        int pitchLow = 0, pitchHigh = 127;
        int velocityLow = 0, velocityHigh = 127;
        int channel = 0;          // 0 = any; otherwise 1..16
        double songStartMin = -1.0; // negative = unbounded
        double songStartMax = -1.0;
        double lengthStepsMin = 0.0; // zero = unbounded
        double lengthStepsMax = 0.0;

        void normalise() noexcept
        {
            pitchLow = std::clamp (pitchLow, 0, 127);
            pitchHigh = std::clamp (pitchHigh, 0, 127);
            if (pitchLow > pitchHigh) std::swap (pitchLow, pitchHigh);
            velocityLow = std::clamp (velocityLow, 0, 127);
            velocityHigh = std::clamp (velocityHigh, 0, 127);
            if (velocityLow > velocityHigh) std::swap (velocityLow, velocityHigh);
            channel = std::clamp (channel, 0, 16);
            if (songStartMin >= 0.0 && songStartMax >= 0.0
                && songStartMin > songStartMax)
                std::swap (songStartMin, songStartMax);
            lengthStepsMin = std::max (0.0, lengthStepsMin);
            lengthStepsMax = std::max (0.0, lengthStepsMax);
            if (lengthStepsMin > 0.0 && lengthStepsMax > 0.0
                && lengthStepsMin > lengthStepsMax)
                std::swap (lengthStepsMin, lengthStepsMax);
        }
    };

    inline bool matches (const Filter& filter, const NoteFacts& note) noexcept
    {
        if (note.pitch < filter.pitchLow || note.pitch > filter.pitchHigh)
            return false;
        if (note.velocity < filter.velocityLow || note.velocity > filter.velocityHigh)
            return false;
        if (filter.channel > 0 && note.channel != filter.channel)
            return false;
        if (filter.songStartMin >= 0.0 && note.songStart < filter.songStartMin)
            return false;
        if (filter.songStartMax >= 0.0 && note.songStart > filter.songStartMax)
            return false;
        if (filter.lengthStepsMin > 0.0 && note.lengthSteps < filter.lengthStepsMin)
            return false;
        if (filter.lengthStepsMax > 0.0 && note.lengthSteps > filter.lengthStepsMax)
            return false;
        return true;
    }

    enum class Action
    {
        selectMatches = 1,
        deleteMatches,
        transpose,
        addVelocity,
        setVelocity,
        scaleVelocityPercent,
        setLengthSteps,
        setChannel,
        quantizeStarts,
        mirrorPitch,
        reverseTiming
    };

    struct ScalarResult
    {
        int pitch = 60;
        int velocity = 100;
        int channel = 1;
        double lengthSeconds = 0.25;
    };

    inline ScalarResult applyScalar (Action action, const NoteFacts& note,
                                     double amount, double gridSeconds) noexcept
    {
        ScalarResult result { note.pitch, note.velocity, note.channel,
                              note.lengthSeconds };
        switch (action)
        {
            case Action::transpose:
                result.pitch = std::clamp (note.pitch + (int) std::lround (amount), 0, 127);
                break;
            case Action::addVelocity:
                result.velocity = std::clamp (note.velocity + (int) std::lround (amount), 0, 127);
                break;
            case Action::setVelocity:
                result.velocity = std::clamp ((int) std::lround (amount), 0, 127);
                break;
            case Action::scaleVelocityPercent:
                result.velocity = std::clamp (
                    (int) std::lround ((double) note.velocity * amount / 100.0), 0, 127);
                break;
            case Action::setLengthSteps:
                result.lengthSeconds = std::max (0.01, amount * gridSeconds);
                break;
            case Action::setChannel:
                result.channel = std::clamp ((int) std::lround (amount), 1, 16);
                break;
            case Action::mirrorPitch:
                result.pitch = std::clamp (
                    2 * (int) std::lround (amount) - note.pitch, 0, 127);
                break;
            case Action::selectMatches:
            case Action::deleteMatches:
            case Action::quantizeStarts:
            case Action::reverseTiming:
                break;
        }
        return result;
    }

    inline double quantizedStart (double editorStart, double gridSeconds) noexcept
    {
        if (gridSeconds <= 0.0) return editorStart;
        return std::round (editorStart / gridSeconds) * gridSeconds;
    }

    // Reverse onsets inside one Source-owned group. Using the first and last
    // onset (rather than note ends) keeps chord duration and articulation intact.
    inline double reversedStart (double editorStart, double firstEditorStart,
                                 double lastEditorStart) noexcept
    {
        return firstEditorStart + lastEditorStart - editorStart;
    }
}
