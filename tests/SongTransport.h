#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// A host play-head for processor tests, moved the way PlaybackEngine moves
// its own: one song position per block, and a loop that wraps to its start
// at the first block that reaches its end. Positions are counted in samples
// so two renders that start at different song positions agree exactly.
struct SongTransport final : juce::AudioPlayHead
{
    double sampleRate = 48000.0, bpm = 120.0;
    juce::int64 position = 0;                    // song position in samples
    bool playing = true, providePosition = true;
    juce::int64 loopStart = 0, loopEnd = -1;     // off unless loopEnd > loopStart

    double ppq() const { return (double) position * bpm / (60.0 * sampleRate); }

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm (bpm);
        info.setIsPlaying (playing);
        info.setTimeInSamples (position);
        if (providePosition)
            info.setPpqPosition (ppq());
        return info;
    }

    void beginBlock()
    {
        if (playing && loopEnd > loopStart && position >= loopEnd)
            position = loopStart;
    }

    void endBlock (int samples)
    {
        if (playing)
            position += samples;
    }
};
