#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include <cmath>
#include <algorithm>

namespace dishsoap::audioedit
{
    // Pure, in-place audio buffer edits for the clip editor (offline / message
    // thread). Destructive ops are applied to a COPY that's then written to a
    // new file and registered as a new Source — the original is never touched.

    inline void reverse (juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            b.reverse (ch, 0, b.getNumSamples());
    }

    // Scale so the loudest peak hits targetDb (no-op on silence).
    inline void normalize (juce::AudioBuffer<float>& b, float targetDb = -0.3f)
    {
        float peak = 0.0f;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            peak = juce::jmax (peak, b.getMagnitude (ch, 0, b.getNumSamples()));
        if (peak > 0.0f)
            b.applyGain (juce::Decibels::decibelsToGain (targetDb) / peak);
    }

    inline void applyGainDb (juce::AudioBuffer<float>& b, float dB)
    {
        b.applyGain (juce::Decibels::decibelsToGain (dB));
    }

    // Re-centre the waveform: subtract each channel's mean (DC offset removal).
    inline void removeDcOffset (juce::AudioBuffer<float>& b)
    {
        const int n = b.getNumSamples();
        if (n <= 0)
            return;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            double sum = 0.0;
            const float* d = b.getReadPointer (ch);
            for (int i = 0; i < n; ++i)
                sum += (double) d[i];
            const float mean = (float) (sum / (double) n);
            if (mean != 0.0f)
            {
                float* w = b.getWritePointer (ch);
                for (int i = 0; i < n; ++i)
                    w[i] -= mean;
            }
        }
    }

    // Flip polarity (× -1) — fixes phase cancellation between multiple mics.
    inline void invertPhase (juce::AudioBuffer<float>& b)
    {
        b.applyGain (-1.0f);
    }

    inline void silence (juce::AudioBuffer<float>& b, int start, int num)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            b.clear (ch, start, juce::jmin (num, b.getNumSamples() - start));
    }

    // A fresh buffer holding [start, start+num) of src (clamped, zero-padded).
    inline juce::AudioBuffer<float> extract (const juce::AudioBuffer<float>& src,
                                             int start, int num)
    {
        start = juce::jlimit (0, src.getNumSamples(), start);
        num   = juce::jlimit (0, src.getNumSamples() - start, num);
        juce::AudioBuffer<float> out (juce::jmax (1, src.getNumChannels()),
                                      juce::jmax (1, num));
        out.clear();
        for (int ch = 0; ch < src.getNumChannels() && num > 0; ++ch)
            out.copyFrom (ch, 0, src, ch, start, num);
        return out;
    }

    // ── Tempo estimation ─────────────────────────────────────────────────────
    // Best-guess BPM for a loop, from the length alone.
    //
    // This deliberately does NOT do onset detection and autocorrelation. Most
    // material in a sample folder is a loop cut to a whole number of bars, and
    // for those the length IS the tempo - exactly, not approximately. Beat
    // tracking on a two-bar drum loop is a worse answer arrived at more slowly,
    // and it fails silently on the sparse loops where a human still knows the
    // tempo instantly.
    //
    // So: try every plausible bar count, keep the one whose implied tempo lands
    // nearest the middle of the musical range, and report how good the fit is.
    // Returns 0 when nothing plausible fits (a one-shot, a field recording).
    struct TempoGuess
    {
        double bpm = 0.0;
        int    bars = 0;
        bool   isConfident = false;   // the length is a clean multiple of a bar
    };

    inline TempoGuess guessTempoFromLength (double seconds, int beatsPerBar = 4,
                                            double minBpm = 70.0, double maxBpm = 190.0)
    {
        TempoGuess best;
        if (seconds <= 0.05 || beatsPerBar <= 0)
            return best;

        double bestDistance = 1.0e18;
        // 1, 2, 4, 8, 16 bars covers essentially every loop anyone ships;
        // 3 and 6 catch waltz-time and 6/8 material.
        for (int bars : { 1, 2, 3, 4, 6, 8, 16 })
        {
            const double bpm = (double) (bars * beatsPerBar) * 60.0 / seconds;
            if (bpm < minBpm || bpm > maxBpm)
                continue;

            // Prefer tempos near the middle of the range: a 4-bar reading at
            // 128 beats a 1-bar reading at 32 even though both "fit", because
            // one of them is a tempo people actually use.
            const double centre = std::sqrt (minBpm * maxBpm);
            const double distance = std::abs (std::log (bpm / centre));
            if (distance < bestDistance)
            {
                bestDistance = distance;
                best.bpm = bpm;
                best.bars = bars;
            }
        }

        // Confident when the implied tempo is close to a whole number - a loop
        // cut on the grid gives 120.000, a chopped one gives 118.7.
        if (best.bpm > 0.0)
            best.isConfident = std::abs (best.bpm - std::round (best.bpm)) < 0.15;

        return best;
    }

    // ── Region cut / paste ───────────────────────────────────────────────────
    // Remove [start, start+num) and close the gap. The result is shorter, which
    // is what "cut" means in a waveform editor - `silence` is the other thing
    // (leave a hole), and confusing the two is a classic editor bug.
    inline juce::AudioBuffer<float> removeRange (const juce::AudioBuffer<float>& src,
                                                 int start, int num)
    {
        const int n = src.getNumSamples();
        start = juce::jlimit (0, n, start);
        num   = juce::jlimit (0, n - start, num);
        if (num <= 0)
            return src;

        const int outLen = n - num;
        juce::AudioBuffer<float> out (juce::jmax (1, src.getNumChannels()),
                                      juce::jmax (1, outLen));
        out.clear();
        for (int ch = 0; ch < src.getNumChannels(); ++ch)
        {
            if (start > 0)             out.copyFrom (ch, 0, src, ch, 0, start);
            if (outLen - start > 0)    out.copyFrom (ch, start, src, ch, start + num, outLen - start);
        }
        return out;
    }

    // Splice `clip` in at `at`, pushing everything after it later. Channel
    // counts can differ (a mono clipboard pasted into a stereo file, say), so
    // missing channels take the clipboard's LAST channel rather than silence -
    // pasting mono into stereo should be centred, not one-sided.
    inline juce::AudioBuffer<float> insertAt (const juce::AudioBuffer<float>& src,
                                              const juce::AudioBuffer<float>& clip, int at)
    {
        const int n = src.getNumSamples(), m = clip.getNumSamples();
        if (m <= 0)
            return src;
        at = juce::jlimit (0, n, at);

        const int chans = juce::jmax (1, src.getNumChannels());
        juce::AudioBuffer<float> out (chans, n + m);
        out.clear();

        for (int ch = 0; ch < chans; ++ch)
        {
            if (at > 0)      out.copyFrom (ch, 0, src, ch, 0, at);
            if (n - at > 0)  out.copyFrom (ch, at + m, src, ch, at, n - at);

            const int srcCh = juce::jmin (ch, clip.getNumChannels() - 1);
            if (srcCh >= 0)  out.copyFrom (ch, at, clip, srcCh, 0, m);
        }
        return out;
    }

    // De-click / de-pop: flag samples that jump sharply away from a linear
    // prediction of their neighbours (relative to the local level), then bridge
    // each flagged run with linear interpolation between clean anchors. `sensitivity`
    // is the outlier threshold (lower = more aggressive). Returns runs repaired.
    inline int deClick (juce::AudioBuffer<float>& b, float sensitivity)
    {
        const int n = b.getNumSamples();
        if (n < 5)
            return 0;
        int repaired = 0;
        std::vector<char>   bad ((size_t) n);
        std::vector<float>  dev ((size_t) n);        // |sample - linear prediction of neighbours|
        std::vector<double> pre ((size_t) n + 1);    // prefix sums of dev for a windowed mean
        const int W = 48;
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            float* d = b.getWritePointer (c);
            std::fill (bad.begin(), bad.end(), (char) 0);
            dev[0] = dev[(size_t) (n - 1)] = 0.0f;
            for (int i = 1; i < n - 1; ++i) dev[(size_t) i] = std::abs (d[i] - 0.5f * (d[i - 1] + d[i + 1]));
            pre[0] = 0.0;
            for (int i = 0; i < n; ++i) pre[(size_t) (i + 1)] = pre[(size_t) i] + dev[(size_t) i];
            auto meanDev = [&] (int i)
            {
                const int lo = juce::jmax (0, i - W), hi = juce::jmin (n, i + W + 1);
                return (float) ((pre[(size_t) hi] - pre[(size_t) lo]) / (double) (hi - lo));
            };
            // A click = a deviation far above the TYPICAL local deviation (≈0 for
            // smooth audio; large where transients live, so those are spared).
            for (int i = 2; i < n - 2; ++i)
                if (dev[(size_t) i] > sensitivity * (meanDev (i) + 1.0e-6f) && dev[(size_t) i] > 0.02f)
                    bad[(size_t) i] = 1;
            for (int i = 0; i < n; )
            {
                if (! bad[(size_t) i]) { ++i; continue; }
                int a = i, e = i;
                while (e + 1 < n && (bad[(size_t) (e + 1)] || (e + 2 < n && bad[(size_t) (e + 2)])))
                    ++e;                                   // extend over the run (tolerate tiny gaps)
                const int p0 = juce::jmax (0, a - 1), p1 = juce::jmin (n - 1, e + 1);
                const float y0 = d[p0], y1 = d[p1];
                const int span = juce::jmax (1, p1 - p0);
                for (int k = a; k <= e; ++k)
                    d[k] = y0 + (y1 - y0) * (float) (k - p0) / (float) span;
                ++repaired;
                i = e + 1;
            }
        }
        return repaired;
    }

    // De-clip: find runs pinned at/over the ceiling and rebuild a rounded peak
    // with a cubic-Hermite curve using the slopes just outside the run (so it
    // bulges back past the clip level). Returns runs reconstructed.
    inline int deClip (juce::AudioBuffer<float>& b, float clipThresh = 0.98f)
    {
        const int n = b.getNumSamples();
        if (n < 4)
            return 0;
        int repaired = 0;
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            float* d = b.getWritePointer (c);
            for (int i = 0; i < n; )
            {
                if (std::abs (d[i]) < clipThresh) { ++i; continue; }
                int a = i, e = i;
                while (e + 1 < n && std::abs (d[e + 1]) >= clipThresh) ++e;   // clipped run [a,e]

                const int p0 = a - 1, p1 = e + 1;
                if (p0 >= 1 && p1 <= n - 2)                 // need anchors + slopes on both sides
                {
                    const float y0 = d[p0], y1 = d[p1];
                    const float m0 = d[p0] - d[p0 - 1];     // incoming slope (per sample)
                    const float m1 = d[p1 + 1] - d[p1];     // outgoing slope
                    const int span = p1 - p0;
                    for (int k = a; k <= e; ++k)
                    {
                        const float t  = (float) (k - p0) / (float) span;
                        const float t2 = t * t, t3 = t2 * t;
                        const float h00 =  2.0f * t3 - 3.0f * t2 + 1.0f;
                        const float h10 =         t3 - 2.0f * t2 + t;
                        const float h01 = -2.0f * t3 + 3.0f * t2;
                        const float h11 =         t3 -        t2;
                        d[k] = h00 * y0 + h10 * (m0 * (float) span) + h01 * y1 + h11 * (m1 * (float) span);
                    }
                    ++repaired;
                }
                i = e + 1;
            }
        }
        return repaired;
    }

    // ── Strip silence ────────────────────────────────────────────────────────
    // Spans (in seconds, relative to the buffer) that are quiet enough and long
    // enough to be worth cutting out. Returns the spans to REMOVE.
    //
    // Three controls, because all three matter and no single one is enough:
    //   thresholdDb  what counts as silence (a noise floor, not zero)
    //   minSeconds   how long silence must last before it is worth cutting -
    //                without it, every inter-syllable gap becomes an edit
    //   padSeconds   how much quiet to KEEP either side, so a breath before a
    //                phrase and the tail of a note survive the cut
    struct SilentSpan { double start, end; };

    inline std::vector<SilentSpan> findSilentSpans (const juce::AudioBuffer<float>& b,
                                                    double sampleRate,
                                                    float thresholdDb = -48.0f,
                                                    double minSeconds = 0.4,
                                                    double padSeconds = 0.02)
    {
        std::vector<SilentSpan> spans;
        const int n = b.getNumSamples();
        if (n < 2 || sampleRate <= 0.0)
            return spans;

        const float threshold = juce::Decibels::decibelsToGain (thresholdDb);
        const int   minLen    = (int) (minSeconds * sampleRate);
        const int   pad       = (int) (padSeconds * sampleRate);

        int runStart = -1;
        for (int i = 0; i <= n; ++i)
        {
            // Loudest channel decides: a stereo file with signal on one side
            // only is not silent, and cutting it would be a data-losing bug.
            float peak = 0.0f;
            if (i < n)
                for (int ch = 0; ch < b.getNumChannels(); ++ch)
                    peak = juce::jmax (peak, std::abs (b.getSample (ch, i)));

            const bool quiet = (i < n) && peak <= threshold;

            if (quiet && runStart < 0)
                runStart = i;
            else if (! quiet && runStart >= 0)
            {
                const int runEnd = i;
                if (runEnd - runStart >= minLen)
                {
                    // Shrink by the padding, and drop the span if padding ate
                    // it - a span shorter than its own padding is not a cut.
                    const int from = runStart + pad;
                    const int to   = runEnd - pad;
                    if (to > from)
                        spans.push_back ({ (double) from / sampleRate, (double) to / sampleRate });
                }
                runStart = -1;
            }
        }
        return spans;
    }

    // Nearest sample index to `idx` (within maxSearch) where the waveform crosses
    // zero — snapping cut/trim edges here avoids click artifacts. Returns idx if
    // none is found in range.
    inline int nearestZeroCrossing (const juce::AudioBuffer<float>& b, int ch, int idx,
                                    int maxSearch = 2000)
    {
        const int n = b.getNumSamples();
        if (n < 2)
            return juce::jlimit (0, juce::jmax (0, n - 1), idx);
        ch  = juce::jlimit (0, b.getNumChannels() - 1, ch);
        idx = juce::jlimit (0, n - 1, idx);
        const float* d = b.getReadPointer (ch);
        auto isCross = [&] (int i)
        {
            return i >= 1 && i < n
                && ((d[i - 1] <= 0.0f && d[i] >= 0.0f) || (d[i - 1] >= 0.0f && d[i] <= 0.0f));
        };
        if (isCross (idx))
            return idx;
        for (int o = 1; o <= maxSearch; ++o)
        {
            if (idx - o >= 1 && isCross (idx - o)) return idx - o;
            if (idx + o <  n && isCross (idx + o)) return idx + o;
        }
        return idx;
    }

    // Crop leading/trailing silence: return the span between the first and last
    // sample (across all channels) whose level exceeds thresholdDb. Returns a
    // single silent sample if the whole buffer is below threshold.
    inline juce::AudioBuffer<float> trimSilence (const juce::AudioBuffer<float>& in, float thresholdDb)
    {
        const float thr = juce::Decibels::decibelsToGain (thresholdDb);
        const int n  = in.getNumSamples();
        const int ch = juce::jmax (1, in.getNumChannels());
        int first = n, last = -1;
        for (int c = 0; c < in.getNumChannels(); ++c)
        {
            const float* d = in.getReadPointer (c);
            for (int i = 0; i < n; ++i)            if (std::abs (d[i]) > thr) { first = juce::jmin (first, i); break; }
            for (int i = n - 1; i >= 0; --i)       if (std::abs (d[i]) > thr) { last  = juce::jmax (last,  i); break; }
        }
        if (last < first)
        {
            juce::AudioBuffer<float> q (ch, 1);
            q.clear();
            return q;
        }
        return extract (in, first, last - first + 1);
    }

    // Linear-resample `in` to `outLen` samples.
    inline juce::AudioBuffer<float> resampleTo (const juce::AudioBuffer<float>& in, int outLen)
    {
        const int ch    = juce::jmax (1, in.getNumChannels());
        const int inLen = in.getNumSamples();
        juce::AudioBuffer<float> out (ch, juce::jmax (1, outLen));
        out.clear();
        if (inLen < 2 || outLen < 1)
            return out;

        const double step = (double) inLen / (double) outLen;
        for (int c = 0; c < ch; ++c)
            for (int i = 0; i < outLen; ++i)
            {
                const double p = i * step;
                const int idx = (int) p;
                const float f = (float) (p - idx);
                const float a = in.getSample (c, juce::jmin (idx, inLen - 1));
                const float b = in.getSample (c, juce::jmin (idx + 1, inLen - 1));
                out.setSample (c, i, a + f * (b - a));
            }
        return out;
    }

    // Overlap-add (OLA) time-stretch: output length = input × factor, pitch
    // preserved. Basic quality (no pitch-synchronous alignment) — fine for
    // modest stretches; artifacts grow toward the extremes.
    inline juce::AudioBuffer<float> timeStretch (const juce::AudioBuffer<float>& in,
                                                 double factor, double rate)
    {
        factor = juce::jlimit (0.25, 4.0, factor);
        const int ch     = juce::jmax (1, in.getNumChannels());
        const int inLen  = in.getNumSamples();
        const int outLen = juce::jmax (1, (int) (inLen * factor));
        juce::AudioBuffer<float> out (ch, outLen);
        out.clear();
        if (inLen < 4)
            return out;

        const int grain  = juce::jmax (256, (int) (rate * 0.05));     // ~50 ms grains
        const int synHop = grain / 2;                                 // 50% overlap (output)
        const int anaHop = juce::jmax (1, (int) (synHop / factor));   // input advance

        std::vector<float> win ((size_t) grain);
        for (int i = 0; i < grain; ++i)
            win[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi
                                                      * (float) i / (float) (grain - 1));

        int inPos = 0, outPos = 0;
        while (outPos + grain <= outLen && inPos + grain <= inLen)
        {
            for (int c = 0; c < ch; ++c)
                for (int i = 0; i < grain; ++i)
                    out.addSample (c, outPos + i, in.getSample (c, inPos + i) * win[(size_t) i]);
            outPos += synHop;
            inPos  += anaHop;
        }
        return out;
    }

    // Pitch-shift by semitones, length preserved (stretch then resample back).
    inline juce::AudioBuffer<float> pitchShift (const juce::AudioBuffer<float>& in,
                                                double semitones, double rate)
    {
        const double ratio = std::pow (2.0, semitones / 12.0);
        auto stretched = timeStretch (in, ratio, rate);
        return resampleTo (stretched, in.getNumSamples());
    }
}
