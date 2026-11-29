#pragma once

#include <algorithm>
#include <cmath>

namespace dishsoap::dsp::arp
{
    inline int wrapIndex (int index, int length) noexcept
    {
        if (length <= 0) return 0;
        index %= length;
        return index < 0 ? index + length : index;
    }

    inline int transposedNote (int note, int semitones) noexcept
    {
        return std::clamp (note + semitones, 0, 127);
    }

    inline int scaledVelocity (int velocity, float globalScale, float stepScale) noexcept
    {
        return std::clamp ((int) std::lround ((float) velocity * globalScale * stepScale), 1, 127);
    }

    // Positive strum values play low-to-high; negative values reverse the
    // onset order without changing the chord voicing. The complete strum is
    // capped inside 80% of the subdivision so a late voice is never born on
    // top of the next ratchet or step.
    inline double strumDelaySamples (int voice, int voices, float milliseconds,
                                     double sampleRate, double subdivisionSamples) noexcept
    {
        voices = std::clamp (voices, 1, 4);
        voice = std::clamp (voice, 0, voices - 1);
        if (voices == 1 || std::abs (milliseconds) < 0.001f) return 0.0;

        const int order = milliseconds >= 0.0f ? voice : voices - 1 - voice;
        const double requested = std::abs ((double) milliseconds) * 0.001 * sampleRate;
        const double maximum = std::max (0.0, subdivisionSamples * 0.8 / (double) (voices - 1));
        return (double) order * std::min (requested, maximum);
    }
}
