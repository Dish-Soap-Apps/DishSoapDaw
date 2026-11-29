#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace dishsoap::dsp
{
    // ── Monophonic pitch detection (McLeod / NSDF) ───────────────────────────
    //
    // For a tuner. NOT for the audio thread: this is O(n * lags) and runs on the
    // message thread over a buffer copied out of the engine's analysis ring.
    //
    // Why NSDF rather than plain autocorrelation: autocorrelation's peak height
    // falls off with lag, so it reliably picks the OCTAVE ABOVE the real note on
    // anything with a strong second harmonic - a guitar, in other words, which
    // is the one instrument a tuner must not be wrong about. The normalised
    // square difference function divides that bias out, and the "first peak
    // above a fraction of the highest peak" rule then lands on the fundamental.
    //
    //   n'(tau) = 2 * SUM x[i]x[i+tau] / SUM (x[i]^2 + x[i+tau]^2)
    //
    // Returns 0 when nothing convincing is there (silence, noise, a chord), so
    // the caller can show "--" instead of a confident wrong answer.

    struct PitchEstimate
    {
        float hz      = 0.0f;   // 0 = no confident pitch
        float clarity = 0.0f;   // 0..1, the NSDF peak height
        float ambiguity = 0.0f; // strongest non-harmonic peak / selected peak
    };

    inline PitchEstimate detectPitch (const float* x, int n, double sampleRate,
                                      float minHz = 35.0f, float maxHz = 1600.0f,
                                      float clarityThreshold = 0.7f,
                                      float peakThresholdRatio = 0.9f)
    {
        PitchEstimate out;
        if (x == nullptr || n < 64 || sampleRate <= 0.0)
            return out;

        // Bail on silence before doing any work - a tuner pointed at nothing
        // should say nothing, not chase the noise floor.
        double energy = 0.0;
        for (int i = 0; i < n; ++i)
            energy += (double) x[i] * x[i];
        if (energy / n < 1.0e-7)
            return out;

        const int minLag = (int) (sampleRate / (double) maxHz);
        const int maxLag = (int) (sampleRate / (double) minHz);
        if (maxLag >= n || minLag < 2)
            return out;

        std::vector<float> nsdf ((size_t) maxLag + 1, 0.0f);
        for (int tau = minLag; tau <= maxLag; ++tau)
        {
            double acf = 0.0, norm = 0.0;
            const int count = n - tau;
            for (int i = 0; i < count; ++i)
            {
                const double a = x[i], b = x[i + tau];
                acf  += a * b;
                norm += a * a + b * b;
            }
            nsdf[(size_t) tau] = norm > 0.0 ? (float) (2.0 * acf / norm) : 0.0f;
        }

        // Highest peak sets the bar; the FIRST peak that clears a fraction of it
        // is the fundamental (the later, taller peak is its own octave).
        float highest = 0.0f;
        for (int tau = minLag; tau <= maxLag; ++tau)
            highest = std::max (highest, nsdf[(size_t) tau]);
        if (highest < clarityThreshold)
            return out;

        const float bar = std::clamp (peakThresholdRatio, 0.8f, 0.999f) * highest;
        int best = -1;
        for (int tau = minLag + 1; tau < maxLag; ++tau)
        {
            const float v = nsdf[(size_t) tau];
            if (v > nsdf[(size_t) tau - 1] && v >= nsdf[(size_t) tau + 1] && v >= bar)
            {
                best = tau;
                break;
            }
        }
        if (best < 0)
            return out;

        // Parabolic interpolation around the peak: without it the resolution is
        // one sample of lag, which at 440 Hz / 48 kHz is already ~8 cents - more
        // than the error a tuner exists to show.
        const float y0 = nsdf[(size_t) best - 1];
        const float y1 = nsdf[(size_t) best];
        const float y2 = nsdf[(size_t) best + 1];
        const float denom = y0 - 2.0f * y1 + y2;
        const float shift = std::abs (denom) > 1.0e-12f ? 0.5f * (y0 - y2) / denom : 0.0f;

        out.hz      = (float) (sampleRate / ((double) best + (double) shift));
        out.clarity = y1;
        float strongestAlternative = 0.0f;
        for (int tau = minLag + 1; tau < maxLag; ++tau)
        {
            const float value = nsdf[(size_t) tau];
            if (tau == best || value < clarityThreshold * 0.55f
                || value <= nsdf[(size_t) tau - 1]
                || value < nsdf[(size_t) tau + 1])
                continue;
            const float lagRatio = (float) std::max (tau, best)
                / (float) std::min (tau, best);
            const float nearestHarmonic = std::round (lagRatio);
            const bool harmonicFamily = nearestHarmonic >= 1.0f
                && nearestHarmonic <= 8.0f
                && std::abs (lagRatio - nearestHarmonic) <= 0.04f;
            if (! harmonicFamily)
                strongestAlternative = std::max (strongestAlternative, value);
        }
        out.ambiguity = highest > 0.0f
            ? std::clamp (strongestAlternative / highest, 0.0f, 1.0f) : 0.0f;
        return out;
    }

    // ── Note naming ─────────────────────────────────────────────────────────
    // MIDI note (may be fractional) for a frequency, at a given concert pitch.
    inline double midiNoteForHz (double hz, double concertA = 440.0)
    {
        return hz > 0.0 ? 69.0 + 12.0 * std::log2 (hz / concertA) : 0.0;
    }

    // Cents away from the NEAREST equal-tempered note, in [-50, +50].
    inline double centsOffNearest (double hz, double concertA = 440.0)
    {
        if (hz <= 0.0) return 0.0;
        const double note = midiNoteForHz (hz, concertA);
        return (note - std::round (note)) * 100.0;
    }
}
