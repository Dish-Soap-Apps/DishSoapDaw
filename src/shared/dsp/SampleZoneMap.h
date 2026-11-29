#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace dishsoap::dsp
{
    // Musical mapping metadata for one sampler buffer. Velocity is stored in
    // MIDI's native 1..127 range; group 0 means a normal zone, while 1..16
    // identifies alternate samples that rotate for matching hits.
    struct SampleZoneSpec
    {
        int keyLow = 0, keyHigh = 127;
        int velocityLow = 1, velocityHigh = 127;
        int rootNote = 60;
        int roundRobinGroup = 0;
        float tuneSemitones = 0.0f;
        float gainDb = 0.0f;

        void normalize() noexcept
        {
            keyLow = std::clamp (keyLow, 0, 127);
            keyHigh = std::clamp (keyHigh, 0, 127);
            if (keyLow > keyHigh) std::swap (keyLow, keyHigh);
            velocityLow = std::clamp (velocityLow, 1, 127);
            velocityHigh = std::clamp (velocityHigh, 1, 127);
            if (velocityLow > velocityHigh) std::swap (velocityLow, velocityHigh);
            rootNote = std::clamp (rootNote, 0, 127);
            roundRobinGroup = std::clamp (roundRobinGroup, 0, 16);
            tuneSemitones = std::clamp (tuneSemitones, -48.0f, 48.0f);
            gainDb = std::clamp (gainDb, -60.0f, 24.0f);
        }

        bool matches (int note, int velocity) const noexcept
        {
            return note >= keyLow && note <= keyHigh
                && velocity >= velocityLow && velocity <= velocityHigh;
        }

        int specificity() const noexcept
        {
            return (keyHigh - keyLow) * 128 + (velocityHigh - velocityLow);
        }
    };

    // Allocation-free selection for the audio thread. Overlaps prefer the most
    // specific mapping. Equal-specificity zones in the same non-zero RR group
    // rotate; ordinary overlaps are deterministic and choose the first zone.
    template <typename ZoneContainer, typename GetSpec>
    inline int selectSampleZoneBy (const ZoneContainer& zones, GetSpec&& getSpec,
                                   int note, int velocity,
                                   std::uint32_t roundRobinCounter) noexcept
    {
        int best = -1;
        int bestSpecificity = 0x7fffffff;
        for (int i = 0; i < (int) zones.size(); ++i)
            if (getSpec (zones[(size_t) i]).matches (note, velocity))
            {
                const int score = getSpec (zones[(size_t) i]).specificity();
                if (score < bestSpecificity)
                {
                    best = i;
                    bestSpecificity = score;
                }
            }

        if (best < 0 || getSpec (zones[(size_t) best]).roundRobinGroup == 0)
            return best;

        const int group = getSpec (zones[(size_t) best]).roundRobinGroup;
        int count = 0;
        for (const auto& zone : zones)
            if (getSpec (zone).roundRobinGroup == group
                && getSpec (zone).matches (note, velocity)
                && getSpec (zone).specificity() == bestSpecificity)
                ++count;
        if (count <= 1)
            return best;

        int wanted = (int) (roundRobinCounter % (std::uint32_t) count);
        for (int i = 0; i < (int) zones.size(); ++i)
            if (getSpec (zones[(size_t) i]).roundRobinGroup == group
                && getSpec (zones[(size_t) i]).matches (note, velocity)
                && getSpec (zones[(size_t) i]).specificity() == bestSpecificity
                && wanted-- == 0)
                return i;
        return best;
    }

    inline int selectSampleZone (const std::vector<SampleZoneSpec>& zones,
                                 int note, int velocity,
                                 std::uint32_t roundRobinCounter) noexcept
    {
        return selectSampleZoneBy (zones,
            [] (const SampleZoneSpec& zone) -> const SampleZoneSpec& { return zone; },
            note, velocity, roundRobinCounter);
    }
}
