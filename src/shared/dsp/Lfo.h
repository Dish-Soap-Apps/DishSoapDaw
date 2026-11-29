#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace dishsoap::dsp
{
    // A low-frequency oscillator for the modulation matrix.
    //
    // The value is a PURE function of an absolute phase (in whole cycles) — no
    // internal state. That buys us two things at once:
    //   • offline-testable (deterministic, no setup), and
    //   • audio-thread safe (no allocation, no locks, no per-sample carry that
    //     could drift between blocks). The engine derives the cycle count from
    //     the transport position, so an LFO stays phase-locked to the song and
    //     reproduces identically on every playback / offline render.
    enum class LfoShape { sine, triangle, saw, square, random };

    inline LfoShape lfoShapeFromString (const char* s) noexcept
    {
        if (s == nullptr)                 return LfoShape::sine;
        if (std::strcmp (s, "triangle") == 0) return LfoShape::triangle;
        if (std::strcmp (s, "saw")      == 0) return LfoShape::saw;
        if (std::strcmp (s, "square")   == 0) return LfoShape::square;
        if (std::strcmp (s, "random")   == 0) return LfoShape::random;
        return LfoShape::sine;
    }

    // Bipolar LFO value in [-1, 1] for a given absolute phase, where `cycles` is
    // how many full cycles have elapsed (fractional, grows with time). All shapes
    // share the same phase convention as a sine that starts at 0 rising, so
    // switching shape mid-note doesn't jump the polarity.
    inline float lfoValueBipolar (LfoShape shape, double cycles) noexcept
    {
        const double phase = cycles - std::floor (cycles);   // 0..1

        switch (shape)
        {
            case LfoShape::sine:
                return (float) std::sin (phase * 2.0 * 3.14159265358979323846);

            case LfoShape::triangle:
                // 0→0, ¼→+1, ½→0, ¾→−1, 1→0  (matches the sine's path)
                if (phase < 0.25) return (float) ( 4.0 * phase);
                if (phase < 0.75) return (float) ( 2.0 - 4.0 * phase);
                return                   (float) (-4.0 + 4.0 * phase);

            case LfoShape::saw:
                return (float) (2.0 * phase - 1.0);          // ramp up −1→+1

            case LfoShape::square:
                return phase < 0.5 ? 1.0f : -1.0f;

            case LfoShape::random:
            {
                // Sample & hold: one held value per cycle. Hash the integer cycle
                // index so it's deterministic (no RNG state on the audio thread).
                std::uint32_t n = (std::uint32_t) (std::int64_t) std::floor (cycles);
                n ^= n >> 16; n *= 0x7feb352dU;
                n ^= n >> 15; n *= 0x846ca68bU;
                n ^= n >> 16;
                return (float) ((double) n / (double) 0xFFFFFFFFu) * 2.0f - 1.0f;
            }
        }
        return 0.0f;
    }

    // Convenience: map the bipolar value to the chosen polarity.
    //   bipolar  → [-1, 1]   (good for pan, pitch, anything centred)
    //   unipolar → [ 0, 1]   (good for level, cutoff — only ever adds)
    inline float lfoValue (LfoShape shape, double cycles, bool bipolar) noexcept
    {
        const float v = lfoValueBipolar (shape, cycles);
        return bipolar ? v : v * 0.5f + 0.5f;
    }
}
