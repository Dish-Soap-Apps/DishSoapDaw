#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "effects/tremolo/Tremolo.h"
#include "SongTransport.h"

#include <algorithm>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr juce::int64 beat = 24000;   // samples per beat at 120 BPM

    juce::int64 at (double beats) { return (juce::int64) std::llround (beats * (double) beat); }

    void set (TremoloProcessor& processor, const juce::String& id, float value)
    {
        auto* parameter = processor.getState().getParameter (id);
        REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    // A synced 1/8 sine with no smoothing, so the output is the gain itself
    // and two renders can be compared sample for sample.
    void syncedSine (TremoloProcessor& processor, bool autoPan = false)
    {
        set (processor, "mode", autoPan ? 1.0f : 0.0f);
        set (processor, "sync", 1.0f);
        set (processor, "division", 6.0f);   // 1/8
        set (processor, "shape", 0.0f);
        set (processor, "depth", 0.8f);
        set (processor, "smooth", 0.0f);
        set (processor, "phase", 0.25f);
    }

    struct Frame
    {
        juce::int64 song = 0;
        float left = 0.0f, right = 0.0f;
    };

    // Constant input, so each output sample is that sample's gain.
    std::vector<Frame> render (TremoloProcessor& processor, SongTransport* song,
                               juce::int64 samples, int block = 480)
    {
        processor.setPlayHead (song);
        processor.prepareToPlay (sampleRate, block);
        std::vector<Frame> out;
        juce::MidiBuffer midi;
        for (juce::int64 time = 0; time < samples; time += block)
        {
            const int n = (int) std::min<juce::int64> (block, samples - time);
            if (song != nullptr) song->beginBlock();
            juce::AudioBuffer<float> audio (2, n);
            for (int i = 0; i < n; ++i) { audio.setSample (0, i, 0.5f); audio.setSample (1, i, 0.5f); }
            processor.processBlock (audio, midi);
            for (int i = 0; i < n; ++i)
                out.push_back ({ song != nullptr ? song->position + i : time + i,
                                 audio.getSample (0, i), audio.getSample (1, i) });
            if (song != nullptr) song->endBlock (n);
        }
        processor.setPlayHead (nullptr);
        return out;
    }

    float worstDifference (const std::vector<Frame>& a, const std::vector<Frame>& b)
    {
        REQUIRE (a.size() == b.size());
        float worst = 0.0f;
        for (size_t i = 0; i < a.size(); ++i)
            worst = std::max ({ worst, std::abs (a[i].left - b[i].left), std::abs (a[i].right - b[i].right) });
        return worst;
    }

    std::vector<Frame> fromSong (const std::vector<Frame>& frames, juce::int64 song)
    {
        std::vector<Frame> result;
        for (const auto& frame : frames)
            if (frame.song >= song) result.push_back (frame);
        return result;
    }
}

TEST_CASE ("Synced Tremolo dips land on the same song position wherever playback starts")
{
    for (const bool autoPan : { false, true })
    {
        TremoloProcessor fromStart, fromLater;
        syncedSine (fromStart, autoPan);
        syncedSine (fromLater, autoPan);
        SongTransport a, b;
        b.position = at (2.37);
        const auto whole = render (fromStart, &a, at (4.0));
        const auto late = render (fromLater, &b, at (4.0) - at (2.37));

        CHECK (worstDifference (fromSong (whole, at (2.37)), late) < 1.0e-5f);

        if (! autoPan)
        {
            // A 1/8 sine is at its trough three quarters into each eighth:
            // 3.375 beats is one, whenever playback began. Phase moves only
            // the right channel, a quarter cycle later.
            const auto& trough = late[(size_t) (at (3.375) - at (2.37))];
            CHECK (trough.left == Approx (0.5f * (1.0f - 0.8f)).margin (1.0e-4));
            const auto& rightTrough = late[(size_t) (at (3.25) - at (2.37))];
            CHECK (rightTrough.right == Approx (0.5f * (1.0f - 0.8f)).margin (1.0e-4));
        }
    }
}

TEST_CASE ("Synced Tremolo follows a loop jump back to the loop start")
{
    TremoloProcessor straight, looped;
    syncedSine (straight);
    syncedSine (looped);
    SongTransport line, loop;
    loop.loopStart = at (1.0);
    loop.loopEnd = at (3.3);   // 2.3 beats: not a whole number of 1/8 cycles
    const auto reference = render (straight, &line, at (3.3));
    const auto cycled = render (looped, &loop, at (3.3) + 2 * (at (3.3) - at (1.0)));

    // Every looped sample, after either jump too, is the song's at that position.
    int jumpsBack = 0;
    float worst = 0.0f;
    for (size_t i = 0; i < cycled.size(); ++i)
    {
        const auto& frame = cycled[i];
        const auto& expected = reference[(size_t) std::min (frame.song, (juce::int64) reference.size() - 1)];
        worst = std::max ({ worst, std::abs (expected.left - frame.left), std::abs (expected.right - frame.right),
                            expected.song == frame.song ? 0.0f : 1.0f });
        if (i > 0 && frame.song < cycled[i - 1].song) ++jumpsBack;
    }
    CHECK (jumpsBack == 2);
    CHECK (worst < 1.0e-5f);
}

TEST_CASE ("Tremolo runs free from its own start while the transport is stopped")
{
    // Sync on and stopped: the rate still follows the tempo, the phase starts
    // at zero with processing, wherever the stopped song position is.
    TremoloProcessor noHost, stopped, stoppedElsewhere;
    for (auto* processor : { &noHost, &stopped, &stoppedElsewhere }) syncedSine (*processor);
    SongTransport parked, parkedElsewhere;
    parked.playing = parkedElsewhere.playing = false;
    parked.position = at (2.37);
    parkedElsewhere.position = at (7.9);
    const auto free = render (noHost, nullptr, at (2.0));
    CHECK (worstDifference (free, render (stopped, &parked, at (2.0))) < 1.0e-9f);
    CHECK (worstDifference (free, render (stoppedElsewhere, &parkedElsewhere, at (2.0))) < 1.0e-9f);
    // Free phase from zero at 4 Hz (1/8 at 120 BPM): the left channel's first
    // trough is 3/4 of a cycle in.
    CHECK (free[(size_t) (0.75 * sampleRate / 4.0)].left == Approx (0.5f * (1.0f - 0.8f)).margin (1.0e-4));

    // Sync off ignores the song position even while it plays.
    TremoloProcessor freeRate, freeRatePlaying;
    for (auto* processor : { &freeRate, &freeRatePlaying })
    {
        syncedSine (*processor);
        set (*processor, "sync", 0.0f);
        set (*processor, "rate", 3.3f);
    }
    SongTransport playing;
    playing.position = at (2.37);
    CHECK (worstDifference (render (freeRate, nullptr, at (2.0)),
                            render (freeRatePlaying, &playing, at (2.0))) < 1.0e-9f);
}
