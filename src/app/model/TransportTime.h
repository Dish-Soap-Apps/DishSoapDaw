#pragma once

#include <juce_core/juce_core.h>
#include <cmath>

namespace dishsoap::transport_time
{
    enum class Mode
    {
        barsBeats,
        elapsed,
        samples,
        smpte
    };

    enum class FrameRate
    {
        fps24,
        fps25,
        fps2997Drop,
        fps30
    };

    struct Timecode
    {
        int hours = 0;
        int minutes = 0;
        int seconds = 0;
        int frames = 0;
    };

    inline int nominalFramesPerSecond (FrameRate rate) noexcept
    {
        return rate == FrameRate::fps24 ? 24
             : rate == FrameRate::fps25 ? 25 : 30;
    }

    inline double exactFramesPerSecond (FrameRate rate) noexcept
    {
        return rate == FrameRate::fps2997Drop ? 30000.0 / 1001.0
                                               : (double) nominalFramesPerSecond (rate);
    }

    inline Timecode timecodeFromSeconds (double seconds, FrameRate rate) noexcept
    {
        const bool dropFrame = rate == FrameRate::fps2997Drop;
        const int nominalFps = nominalFramesPerSecond (rate);
        auto frameNumber = (juce::int64) std::floor (
            juce::jmax (0.0, seconds) * exactFramesPerSecond (rate) + 1.0e-7);

        if (dropFrame)
        {
            constexpr juce::int64 framesPerTenMinutes = 17982;
            constexpr juce::int64 framesPerDropMinute = 1798;
            const auto tenMinuteBlocks = frameNumber / framesPerTenMinutes;
            const auto remaining = frameNumber % framesPerTenMinutes;
            frameNumber += 18 * tenMinuteBlocks
                         + 2 * ((remaining - 2) / framesPerDropMinute);
        }

        const auto framesPerHour = (juce::int64) nominalFps * 60 * 60;
        const auto framesPerMinute = (juce::int64) nominalFps * 60;
        return { (int) (frameNumber / framesPerHour),
                 (int) ((frameNumber / framesPerMinute) % 60),
                 (int) ((frameNumber / nominalFps) % 60),
                 (int) (frameNumber % nominalFps) };
    }

    inline double secondsFromTimecode (Timecode tc, FrameRate rate) noexcept
    {
        const int nominalFps = nominalFramesPerSecond (rate);
        tc.hours = juce::jmax (0, tc.hours);
        tc.minutes = juce::jlimit (0, 59, tc.minutes);
        tc.seconds = juce::jlimit (0, 59, tc.seconds);
        tc.frames = juce::jlimit (0, nominalFps - 1, tc.frames);

        juce::int64 frames = ((juce::int64) tc.hours * 3600
                            + (juce::int64) tc.minutes * 60 + tc.seconds) * nominalFps
                           + tc.frames;
        if (rate == FrameRate::fps2997Drop)
        {
            const int totalMinutes = tc.hours * 60 + tc.minutes;
            frames -= 2 * (totalMinutes - totalMinutes / 10);
        }
        return (double) frames / exactFramesPerSecond (rate);
    }

    inline juce::String modeName (Mode mode)
    {
        switch (mode)
        {
            case Mode::barsBeats: return "Bars / beats";
            case Mode::elapsed:   return "Elapsed time";
            case Mode::samples:   return "Samples";
            case Mode::smpte:     return "SMPTE timecode";
        }
        return {};
    }

    inline juce::String frameRateName (FrameRate rate)
    {
        switch (rate)
        {
            case FrameRate::fps24:       return "24 fps";
            case FrameRate::fps25:       return "25 fps";
            case FrameRate::fps2997Drop: return "29.97 fps drop-frame";
            case FrameRate::fps30:       return "30 fps";
        }
        return {};
    }

    inline juce::String barsBeats (int bar, int beat, int tick)
    {
        return juce::String (bar) + "." + juce::String (beat) + "."
             + juce::String (tick).paddedLeft ('0', 3);
    }

    inline juce::String elapsed (double seconds)
    {
        const auto totalMs = (juce::int64) std::floor (
            juce::jmax (0.0, seconds) * 1000.0 + 1.0e-7);
        const auto hours = totalMs / 3600000;
        const int minutes = (int) ((totalMs / 60000) % 60);
        const int secs = (int) ((totalMs / 1000) % 60);
        const int millis = (int) (totalMs % 1000);

        return juce::String (hours).paddedLeft ('0', 2) + ":"
             + juce::String (minutes).paddedLeft ('0', 2) + ":"
             + juce::String (secs).paddedLeft ('0', 2) + "."
             + juce::String (millis).paddedLeft ('0', 3);
    }

    inline juce::String samples (double seconds, double sampleRate)
    {
        const auto position = (juce::int64) std::floor (
            juce::jmax (0.0, seconds) * juce::jmax (1.0, sampleRate) + 1.0e-7);
        return juce::String (position);
    }

    inline juce::String smpte (double seconds, FrameRate rate)
    {
        const bool dropFrame = rate == FrameRate::fps2997Drop;
        const auto tc = timecodeFromSeconds (seconds, rate);
        const juce::String separator = dropFrame ? ";" : ":";

        return juce::String (tc.hours).paddedLeft ('0', 2) + ":"
             + juce::String (tc.minutes).paddedLeft ('0', 2) + ":"
             + juce::String (tc.seconds).paddedLeft ('0', 2) + separator
             + juce::String (tc.frames).paddedLeft ('0', 2);
    }
}
