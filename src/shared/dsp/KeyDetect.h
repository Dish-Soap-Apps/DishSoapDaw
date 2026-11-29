#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <cmath>
#include <vector>

namespace dishsoap::dsp
{
    // ── Musical key detection (chroma + Krumhansl-Schmuckler) ────────────────
    //
    // For the sound browser: "what key is this loop in" is the second question
    // after "what tempo is it", and answering it saves auditioning a folder to
    // find the one that fits.
    //
    // Method, in two steps:
    //   1. CHROMA. FFT the file in overlapping frames; fold every bin's
    //      magnitude onto one of twelve pitch classes. Octave is thrown away on
    //      purpose - a key is about which notes are used, not where they sit.
    //   2. CORRELATE. Compare that twelve-number profile against the
    //      Krumhansl-Schmuckler major and minor profiles, rotated to all twelve
    //      tonics, and take the best of the 24. The profiles come from listening
    //      experiments (how well each note "fits" a key), which is why this
    //      beats "count the notes": the tonic and fifth matter more than the
    //      seventh, and the profile encodes that.
    //
    // MESSAGE THREAD ONLY - it allocates and runs an FFT over the whole input.
    // Relative major/minor pairs share the same notes, so those two are the
    // confusion this cannot fully resolve; `confidence` is the gap between the
    // best and second-best fit, so a caller can stay quiet when it is small.

    struct KeyEstimate
    {
        int   tonic      = -1;      // 0 = C ... 11 = B; -1 = no answer
        bool  minor      = false;
        float confidence = 0.0f;    // 0..1, best-vs-second-best margin
        bool isValid() const { return tonic >= 0; }
    };

    inline juce::String keyName (const KeyEstimate& k)
    {
        if (! k.isValid())
            return {};
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F",
                                       "F#", "G", "G#", "A", "A#", "B" };
        return juce::String (names[k.tonic % 12]) + (k.minor ? "m" : "");
    }

    // `mono` may be any length; only the first `maxSeconds` are analysed, since
    // a key is established in the first few bars and reading a whole track to
    // confirm it is time spent for nothing.
    inline KeyEstimate detectKey (const float* mono, int numSamples, double sampleRate,
                                  double maxSeconds = 30.0)
    {
        KeyEstimate out;
        if (mono == nullptr || sampleRate <= 0.0)
            return out;

        constexpr int order = 12;
        constexpr int size  = 1 << order;         // 4096
        constexpr int hop   = size / 2;
        const int n = juce::jmin (numSamples, (int) (maxSeconds * sampleRate));
        if (n < size)
            return out;

        juce::dsp::FFT fft (order);
        juce::dsp::WindowingFunction<float> window (size, juce::dsp::WindowingFunction<float>::hann);

        std::array<double, 12> chroma {};
        std::vector<float> frame ((size_t) size * 2);

        // Only the musically useful band: below ~60 Hz the bins are too wide to
        // tell semitones apart, and above ~5 kHz there is little but harmonics.
        const int firstBin = juce::jmax (1, (int) (60.0  * size / sampleRate));
        const int lastBin  = juce::jmin (size / 2, (int) (5000.0 * size / sampleRate));

        for (int start = 0; start + size <= n; start += hop)
        {
            std::fill (frame.begin(), frame.end(), 0.0f);
            std::copy (mono + start, mono + start + size, frame.begin());
            window.multiplyWithWindowingTable (frame.data(), (size_t) size);
            fft.performFrequencyOnlyForwardTransform (frame.data());

            for (int bin = firstBin; bin < lastBin; ++bin)
            {
                const double hz = bin * sampleRate / size;
                // MIDI note, then pitch class. Rounding here is what folds a
                // slightly sharp instrument onto the right note.
                const double note = 69.0 + 12.0 * std::log2 (hz / 440.0);
                const int    pc   = ((int) std::lround (note) % 12 + 12) % 12;
                chroma[(size_t) pc] += frame[(size_t) bin];
            }
        }

        double total = 0.0;
        for (double v : chroma) total += v;
        if (total <= 0.0)
            return out;
        for (auto& v : chroma) v /= total;

        // Krumhansl-Kessler key profiles (major, minor), starting on the tonic.
        static const double major[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09,
                                          2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        static const double minor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53,
                                          2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

        auto correlate = [&chroma] (const double* profile, int rotation)
        {
            double sumX = 0.0, sumY = 0.0;
            for (int i = 0; i < 12; ++i) { sumX += chroma[(size_t) i]; sumY += profile[i]; }
            const double mx = sumX / 12.0, my = sumY / 12.0;

            double num = 0.0, dx = 0.0, dy = 0.0;
            for (int i = 0; i < 12; ++i)
            {
                const double a = chroma[(size_t) ((i + rotation) % 12)] - mx;
                const double b = profile[i] - my;
                num += a * b; dx += a * a; dy += b * b;
            }
            return (dx > 0.0 && dy > 0.0) ? num / std::sqrt (dx * dy) : 0.0;
        };

        double best = -2.0, second = -2.0;
        for (int tonic = 0; tonic < 12; ++tonic)
            for (int m = 0; m < 2; ++m)
            {
                const double r = correlate (m == 0 ? major : minor, tonic);
                if (r > best)        { second = best; best = r; out.tonic = tonic; out.minor = m == 1; }
                else if (r > second) { second = r; }
            }

        // A weak or ambiguous answer is worse than none in a file browser, so
        // the caller gets the margin and can decide to say nothing.
        out.confidence = (float) juce::jlimit (0.0, 1.0, (best - second) * 4.0);
        if (best < 0.5)
            out.tonic = -1;
        return out;
    }
}
