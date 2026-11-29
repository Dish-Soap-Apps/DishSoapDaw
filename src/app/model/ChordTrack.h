#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <vector>

namespace dishsoap::chord_track
{
    enum class Quality
    {
        major = 0, minor, dominant7, major7, minor7,
        diminished, augmented, suspended2, suspended4, power
    };

    inline constexpr int qualityCount = 10;

    inline const char* qualityId (Quality quality) noexcept
    {
        static constexpr const char* ids[] {
            "major", "minor", "7", "maj7", "min7",
            "dim", "aug", "sus2", "sus4", "power" };
        return ids[std::clamp ((int) quality, 0, qualityCount - 1)];
    }

    inline const char* qualityName (Quality quality) noexcept
    {
        static constexpr const char* names[] {
            "Major", "Minor", "Dominant 7", "Major 7", "Minor 7",
            "Diminished", "Augmented", "Suspended 2", "Suspended 4", "Power" };
        return names[std::clamp ((int) quality, 0, qualityCount - 1)];
    }

    inline Quality qualityFromId (std::string_view id) noexcept
    {
        for (int i = 0; i < qualityCount; ++i)
            if (id == qualityId (static_cast<Quality> (i)))
                return static_cast<Quality> (i);
        return Quality::major;
    }

    inline const std::vector<int>& intervals (Quality quality)
    {
        static const std::array<std::vector<int>, qualityCount> values {{
            { 0, 4, 7 }, { 0, 3, 7 }, { 0, 4, 7, 10 }, { 0, 4, 7, 11 },
            { 0, 3, 7, 10 }, { 0, 3, 6 }, { 0, 4, 8 }, { 0, 2, 7 },
            { 0, 5, 7 }, { 0, 7 }
        }};
        return values[(size_t) std::clamp ((int) quality, 0, qualityCount - 1)];
    }

    inline int pitchClass (int note) noexcept
    {
        const int pc = note % 12;
        return pc < 0 ? pc + 12 : pc;
    }

    inline const char* rootName (int root) noexcept
    {
        static constexpr const char* names[] {
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        return names[pitchClass (root)];
    }

    inline std::vector<int> pitchClasses (int root, Quality quality)
    {
        std::vector<int> result;
        for (int interval : intervals (quality))
            result.push_back (pitchClass (root + interval));
        return result;
    }

    inline int bassPitchClass (int root, Quality quality, int inversion) noexcept
    {
        const auto& tones = intervals (quality);
        if (tones.empty()) return pitchClass (root);
        return pitchClass (root + tones[(size_t) std::clamp (
            inversion, 0, (int) tones.size() - 1)]);
    }

    inline const char* qualitySuffix (Quality quality) noexcept
    {
        static constexpr const char* suffixes[] {
            "", "m", "7", "maj7", "m7", "dim", "aug", "sus2", "sus4", "5" };
        return suffixes[std::clamp ((int) quality, 0, qualityCount - 1)];
    }

    inline std::string displayName (int root, Quality quality, int inversion)
    {
        std::string result = rootName (root);
        result += qualitySuffix (quality);
        const int bass = bassPitchClass (root, quality, inversion);
        if (bass != pitchClass (root))
        {
            result += "/";
            result += rootName (bass);
        }
        return result;
    }

    inline int nearestPitch (int midiNote, int root, Quality quality) noexcept
    {
        const auto pcs = pitchClasses (root, quality);
        int best = std::clamp (midiNote, 0, 127);
        int bestDistance = 128;
        for (int candidate = 0; candidate <= 127; ++candidate)
        {
            if (std::find (pcs.begin(), pcs.end(), pitchClass (candidate)) == pcs.end())
                continue;
            const int distance = std::abs (candidate - midiNote);
            // Equal distances prefer the lower tone, which avoids an upward
            // bias when conforming a whole melody.
            if (distance < bestDistance || (distance == bestDistance && candidate < best))
            {
                best = candidate;
                bestDistance = distance;
            }
        }
        return best;
    }

    struct Detection
    {
        int root = 0;
        Quality quality = Quality::major;
        double confidence = 0.0;
        bool valid = false;
    };

    inline Detection detect (const std::vector<int>& midiNotes)
    {
        std::vector<int> observed;
        for (int note : midiNotes)
        {
            const int pc = pitchClass (note);
            if (std::find (observed.begin(), observed.end(), pc) == observed.end())
                observed.push_back (pc);
        }
        if (observed.size() < 2) return {};

        Detection best;
        double bestScore = -1.0e9;
        for (int root = 0; root < 12; ++root)
            for (int q = 0; q < qualityCount; ++q)
            {
                const auto quality = static_cast<Quality> (q);
                const auto expected = pitchClasses (root, quality);
                int common = 0;
                for (int pc : observed)
                    if (std::find (expected.begin(), expected.end(), pc) != expected.end())
                        ++common;
                const int missing = (int) expected.size() - common;
                const int extra = (int) observed.size() - common;
                double score = common * 3.0 - missing * 1.5 - extra * 2.0;
                if (std::find (observed.begin(), observed.end(), root) != observed.end())
                    score += 0.35;
                // Prefer the simpler interpretation on a true tie.
                score -= 0.02 * (double) expected.size();
                if (score > bestScore)
                {
                    bestScore = score;
                    best = { root, quality,
                             (double) common / (double) std::max (observed.size(), expected.size()),
                             common >= 2 };
                }
            }
        return best;
    }

    inline double clampedMoveStart (double proposedStart, double length,
                                    double previousEnd, double nextStart) noexcept
    {
        const double low = std::max (0.0, previousEnd);
        const double high = nextStart >= 0.0
            ? std::max (low, nextStart - std::max (0.01, length))
            : std::max (low, proposedStart);
        return nextStart >= 0.0 ? std::clamp (proposedStart, low, high)
                                : std::max (low, proposedStart);
    }
}
