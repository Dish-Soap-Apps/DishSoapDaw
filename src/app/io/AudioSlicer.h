#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "core/AudioEditOps.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace dishsoap::audio_slicer
{
    // Chopping one piece of audio into slices. Times are seconds from the
    // start of the audio. A slice set is the audio's length plus its interior
    // cut points; slice i runs from cut i-1 (or 0) to cut i (or the end).

    inline constexpr int maximumSlices = 128;
    inline constexpr double minimumSliceSeconds = 0.01;

    // ── Finding cut points ───────────────────────────────────────────────────

    // Onsets: a jump in short-term level between two neighbouring 512-sample
    // windows, on the full signal or its high end (so hats over a held bass
    // still count). `sensitivity` 0..1 maps to a 15 dB .. 3 dB jump. Each cut
    // lands just before the attack, so the hit itself is never shaved.
    inline std::vector<double> detectTransients (const juce::AudioBuffer<float>& audio,
                                                 double sampleRate,
                                                 float sensitivity = 0.5f,
                                                 double minimumGapSeconds = 0.05)
    {
        const int n = audio.getNumSamples();
        const int channels = audio.getNumChannels();
        if (n < 2048 || channels < 1 || sampleRate <= 0.0)
            return {};

        constexpr int hop = 128;
        constexpr int window = 512;
        constexpr int span = window / hop;   // frames between non-overlapping windows

        std::vector<float> mono ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            float sum = 0.0f;
            for (int c = 0; c < channels; ++c)
                sum += audio.getSample (c, i);
            mono[(size_t) i] = sum / (float) channels;
        }

        const int frames = (n - window) / hop + 1;
        std::vector<float> level ((size_t) frames), high ((size_t) frames);
        for (int f = 0; f < frames; ++f)
        {
            double full = 0.0, edge = 0.0;
            const int first = f * hop;
            for (int i = first; i < first + window; ++i)
            {
                const float x = mono[(size_t) i];
                const float d = i > 0 ? x - mono[(size_t) i - 1] : 0.0f;
                full += (double) x * x;
                edge += (double) d * d;
            }
            level[(size_t) f] = (float) (10.0 * std::log10 (full / window + 1.0e-12));
            high[(size_t) f]  = (float) (10.0 * std::log10 (edge / window + 1.0e-12));
        }

        const float loudest = *std::max_element (level.begin(), level.end());
        const float gate = juce::jmax (-60.0f, loudest - 45.0f);
        const float threshold = 15.0f - 12.0f * juce::jlimit (0.0f, 1.0f, sensitivity);

        std::vector<float> rise ((size_t) frames, 0.0f);
        for (int f = span; f < frames; ++f)
            if (level[(size_t) f] > gate)
                rise[(size_t) f] = juce::jmax (level[(size_t) f] - level[(size_t) (f - span)],
                                               high[(size_t) f] - high[(size_t) (f - span)]);

        struct Candidate { int frame; float strength; };
        std::vector<Candidate> candidates;
        for (int f = span; f < frames; ++f)
        {
            const float r = rise[(size_t) f];
            if (r < threshold)
                continue;
            bool peak = true;
            for (int g = juce::jmax (0, f - span); g <= juce::jmin (frames - 1, f + span) && peak; ++g)
                peak = g == f || rise[(size_t) g] < r || (rise[(size_t) g] == r && g > f);
            if (peak)
                candidates.push_back ({ f, r });
        }

        // The window that jumped holds the attack. Find where the signal first
        // gets near its local peak, then back off a little (pre-roll).
        const int preRoll = juce::jmax (1, (int) std::lround (sampleRate * 0.0015));
        auto attackStart = [&] (int frame)
        {
            const int from = juce::jmax (0, frame * hop - hop);
            const int to = juce::jmin (n, frame * hop + window + window / 2);
            float peak = 0.0f;
            for (int i = from; i < to; ++i)
                peak = juce::jmax (peak, std::abs (mono[(size_t) i]));
            int onset = frame * hop;
            for (int i = from; i < to; ++i)
                if (std::abs (mono[(size_t) i]) >= peak * 0.2f)
                {
                    onset = i;
                    break;
                }
            return juce::jmax (0, onset - preRoll);
        };

        std::sort (candidates.begin(), candidates.end(),
                   [] (const Candidate& a, const Candidate& b) { return a.strength > b.strength; });
        const double length = (double) n / sampleRate;
        std::vector<double> cuts;
        for (const auto& candidate : candidates)
        {
            const double time = (double) attackStart (candidate.frame) / sampleRate;
            if (time < minimumGapSeconds || length - time < minimumGapSeconds)
                continue;
            const bool clear = std::none_of (cuts.begin(), cuts.end(), [&] (double cut)
                { return std::abs (cut - time) < minimumGapSeconds; });
            if (clear)
                cuts.push_back (time);
        }
        std::sort (cuts.begin(), cuts.end());
        return cuts;
    }

    // Cuts every `stepBeats` beats. `secondsAtBeat` maps a beat offset from
    // the start of the audio to seconds, so a tempo map's changes are honoured.
    inline std::vector<double> gridCuts (double lengthSeconds, double stepBeats,
                                         const std::function<double (double)>& secondsAtBeat)
    {
        std::vector<double> cuts;
        if (! (stepBeats > 0.0) || ! (lengthSeconds > 0.0) || secondsAtBeat == nullptr)
            return cuts;
        for (int k = 1; k <= 4096; ++k)
        {
            const double time = secondsAtBeat (stepBeats * k);
            if (! std::isfinite (time) || time >= lengthSeconds - minimumSliceSeconds)
                break;
            if (time > minimumSliceSeconds)
                cuts.push_back (time);
        }
        return cuts;
    }

    inline std::function<double (double)> constantTempo (double bpm)
    {
        const double secondsPerBeat = 60.0 / juce::jlimit (20.0, 999.0, bpm);
        return [secondsPerBeat] (double beat) { return beat * secondsPerBeat; };
    }

    inline std::vector<double> equalCuts (double lengthSeconds, int parts)
    {
        std::vector<double> cuts;
        parts = juce::jlimit (1, maximumSlices, parts);
        for (int i = 1; i < parts; ++i)
            cuts.push_back (lengthSeconds * i / parts);
        return cuts;
    }

    // The nearest zero crossing (first channel) within a couple of milliseconds,
    // so a cut does not start or end a slice with a click.
    inline double snapToZeroCrossing (const juce::AudioBuffer<float>& audio, double sampleRate,
                                      double seconds, double searchSeconds = 0.002)
    {
        if (audio.getNumSamples() < 2 || sampleRate <= 0.0)
            return seconds;
        const int index = (int) std::lround (seconds * sampleRate);
        const int found = audioedit::nearestZeroCrossing (
            audio, 0, index, juce::jmax (1, (int) (searchSeconds * sampleRate)));
        return (double) found / sampleRate;
    }

    // ── An editable set of slices ────────────────────────────────────────────

    class SliceSet
    {
    public:
        SliceSet() = default;
        explicit SliceSet (double lengthSeconds) : length (juce::jmax (0.0, lengthSeconds)) {}

        double getLength() const noexcept { return length; }
        const std::vector<double>& getCuts() const noexcept { return cuts; }
        int numSlices() const noexcept { return (int) cuts.size() + 1; }
        // True when the last setCuts() had to drop cuts past maximumSlices.
        bool wasTruncated() const noexcept { return truncated; }

        double sliceStart (int index) const
        {
            return index <= 0 ? 0.0 : cuts[(size_t) juce::jmin (index, (int) cuts.size()) - 1];
        }
        double sliceEnd (int index) const
        {
            return index >= (int) cuts.size() ? length : cuts[(size_t) juce::jmax (0, index)];
        }

        int sliceAt (double seconds) const
        {
            return (int) (std::upper_bound (cuts.begin(), cuts.end(), seconds) - cuts.begin());
        }

        // The cut closest to `seconds` within `tolerance`, or -1.
        int cutNear (double seconds, double tolerance) const
        {
            int best = -1;
            double bestDistance = tolerance;
            for (size_t i = 0; i < cuts.size(); ++i)
            {
                const double distance = std::abs (cuts[i] - seconds);
                if (distance <= bestDistance)
                {
                    best = (int) i;
                    bestDistance = distance;
                }
            }
            return best;
        }

        // Replace every cut. Out-of-range, non-finite and crowded cuts are
        // dropped; past maximumSlices the rest are dropped and flagged.
        void setCuts (std::vector<double> wanted)
        {
            std::sort (wanted.begin(), wanted.end());
            cuts.clear();
            truncated = false;
            double previous = 0.0;
            for (const double cut : wanted)
            {
                if (! std::isfinite (cut) || cut - previous < minimumSliceSeconds
                    || length - cut < minimumSliceSeconds)
                    continue;
                if ((int) cuts.size() + 1 >= maximumSlices)
                {
                    truncated = true;
                    break;
                }
                cuts.push_back (cut);
                previous = cut;
            }
        }

        // The new cut's index, or -1 when it would make a slice too short or
        // there are already maximumSlices slices.
        int addCut (double seconds)
        {
            if (! std::isfinite (seconds) || numSlices() >= maximumSlices)
                return -1;
            const auto at = std::lower_bound (cuts.begin(), cuts.end(), seconds);
            const double before = at == cuts.begin() ? 0.0 : *(at - 1);
            const double after = at == cuts.end() ? length : *at;
            if (seconds - before < minimumSliceSeconds || after - seconds < minimumSliceSeconds)
                return -1;
            const auto index = (int) (at - cuts.begin());   // before insert moves the storage
            cuts.insert (at, seconds);
            return index;
        }

        // Moves a cut, kept between its neighbours. Returns where it landed.
        double moveCut (int index, double seconds)
        {
            if (! juce::isPositiveAndBelow (index, (int) cuts.size()))
                return 0.0;
            const double low = (index == 0 ? 0.0 : cuts[(size_t) index - 1]) + minimumSliceSeconds;
            const double high = (index + 1 == (int) cuts.size() ? length : cuts[(size_t) index + 1])
                              - minimumSliceSeconds;
            if (low > high)
                return cuts[(size_t) index];
            cuts[(size_t) index] = juce::jlimit (low, high, std::isfinite (seconds) ? seconds
                                                                                 : cuts[(size_t) index]);
            return cuts[(size_t) index];
        }

        bool removeCut (int index)
        {
            if (! juce::isPositiveAndBelow (index, (int) cuts.size()))
                return false;
            cuts.erase (cuts.begin() + index);
            return true;
        }

    private:
        double length = 0.0;
        std::vector<double> cuts;
        bool truncated = false;
    };

    // ── Rendering slices ─────────────────────────────────────────────────────

    // Edge fades short enough to keep the attack but stop the click a hard cut
    // makes: 0.5 ms in, 4 ms out, never more than a quarter of the slice.
    inline constexpr double fadeInSeconds = 0.0005;
    inline constexpr double fadeOutSeconds = 0.004;

    inline juce::AudioBuffer<float> renderSlice (const juce::AudioBuffer<float>& audio, double sampleRate,
                                                 double startSeconds, double endSeconds,
                                                 bool declickEdges = true)
    {
        const int total = audio.getNumSamples();
        const int first = juce::jlimit (0, total, (int) std::lround (startSeconds * sampleRate));
        const int last = juce::jlimit (first, total, (int) std::lround (endSeconds * sampleRate));
        juce::AudioBuffer<float> slice (audio.getNumChannels(), last - first);
        for (int c = 0; c < audio.getNumChannels(); ++c)
            slice.copyFrom (c, 0, audio, c, first, last - first);

        const int length = slice.getNumSamples();
        if (declickEdges && length > 4)
        {
            const int in = juce::jmin (length / 4, (int) std::lround (fadeInSeconds * sampleRate));
            const int out = juce::jmin (length / 4, (int) std::lround (fadeOutSeconds * sampleRate));
            if (in > 0)
                slice.applyGainRamp (0, in, 0.0f, 1.0f);
            if (out > 0)
                slice.applyGainRamp (length - out, out, 1.0f, 0.0f);
        }
        return slice;
    }

    inline std::vector<juce::AudioBuffer<float>> renderSlices (const juce::AudioBuffer<float>& audio,
                                                               double sampleRate, const SliceSet& slices,
                                                               bool declickEdges = true)
    {
        std::vector<juce::AudioBuffer<float>> result;
        result.reserve ((size_t) slices.numSlices());
        for (int i = 0; i < slices.numSlices(); ++i)
            result.push_back (renderSlice (audio, sampleRate, slices.sliceStart (i),
                                           slices.sliceEnd (i), declickEdges));
        return result;
    }
}
