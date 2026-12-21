#pragma once

#include "AntialiasedNonlinearity.h"
#include "DelayLine.h"
#include <array>
#include <cmath>
#include <algorithm>
#include <vector>

namespace dishsoap::dsp
{
    // A stereo brick-wall limiter with lookahead.
    //
    // The audio is delayed by the lookahead L while the gain is computed from
    // the undelayed ("future") signal:
    //
    //   r[k]  gain sample k needs (ceiling / peak, or 1)
    //   h[k]  minimum of r over the last L+1 samples   (sliding minimum)
    //   g[n]  average of h over the last L+1 samples   (moving average)
    //
    // The output sample at time n is input n-L, and every h[k] averaged into
    // g[n] includes r[n-L] in its window, so g[n] <= r[n-L]: the gain is
    // guaranteed to be low enough when each peak reaches the output, reached by
    // a smooth linear ramp across the lookahead. (The previous one-pole attack
    // only got about 63% of the way there in the lookahead time, so every
    // transient overshot and was then hard-clipped.) Release is a separate,
    // slower one-pole that only ever lets the gain rise, never above g[n].
    //
    // Peaks are detected on a 4x interpolated (true-peak) estimate of the
    // input, so the peaks BETWEEN samples - the ones a DAC, a codec or a
    // true-peak meter sees - are held to the ceiling too. Each sample's
    // requirement covers the intervals on both sides of it, because the peak
    // between two samples is shaped by the gain at both. The interpolator
    // looks `truePeakDelay` samples ahead, which adds to the latency.
    //
    // getLatencySamples() reports lookahead + truePeakDelay so the host's PDC
    // keeps the limited track in sample-lock with the rest of the mix.
    class Limiter
    {
    public:
        static constexpr int truePeakDelay = 6;   // samples the interpolator looks ahead

        Limiter()
        {
            // Windowed-sinc taps for the values at k+0.25, k+0.5 and k+0.75 from
            // x[k-5] .. x[k+6], each phase normalised to unity gain at DC.
            for (int phase = 0; phase < 3; ++phase)
            {
                const double fraction = 0.25 * (phase + 1);
                double sum = 0.0;
                for (int tap = 0; tap < tpTaps; ++tap)
                {
                    const double t = (double) (tap - (tpTaps / 2 - 1)) - fraction;
                    const double sinc = std::abs (t) < 1.0e-9 ? 1.0
                        : std::sin (3.14159265358979323846 * t) / (3.14159265358979323846 * t);
                    const double window = 0.5 * (1.0 + std::cos (3.14159265358979323846 * t / 6.5));
                    tpCoef[(size_t) phase][(size_t) tap] = (float) (sinc * window);
                    sum += sinc * window;
                }
                for (auto& c : tpCoef[(size_t) phase]) c = (float) (c / sum);
            }
        }

        void prepare (double newSampleRate, float lookaheadMs = 5.0f)
        {
            sampleRate = newSampleRate;
            lookahead = std::max (1, (int) (lookaheadMs * 0.001f * (float) sampleRate));
            for (auto& l : lines) { l.prepare (lookahead + truePeakDelay + 4); l.reset(); }
            window = lookahead + 1;
            slowGrAlpha = 1.0f - std::exp (-1.0f / std::max (1.0f, 0.35f * (float) sampleRate));
            required.assign ((size_t) window, 1.0f);
            held.assign ((size_t) window, 1.0f);
            minQueue.assign ((size_t) window, 0);
            reset();
        }

        void setParams (float ceilingDb, float releaseMs,
                        bool autoRelease = false,
                        bool truePeak = true,
                        float softClipAmount = 0.0f) noexcept
        {
            ceilingLin         = std::pow (10.0f, ceilingDb * 0.05f);
            const float relSamples = std::max (1.0f, releaseMs * 0.001f * (float) sampleRate);
            releaseCoef        = std::exp (-1.0f / relSamples);
            releaseSlowCoef    = std::exp (-1.0f / (relSamples * 4.0f));
            autoReleaseEnabled = autoRelease;
            truePeakEnabled    = truePeak;
            softClip           = std::clamp (softClipAmount, 0.0f, 1.0f);
        }

        int getLatencySamples() const noexcept { return lookahead + truePeakDelay; }

        // Current gain applied (linear, <= 1) - for a UI gain-reduction meter.
        float getGainReduction() const noexcept { return gainReduction; }

        void reset() noexcept
        {
            for (auto& l : lines) l.reset();
            std::fill (required.begin(), required.end(), 1.0f);
            std::fill (held.begin(), held.end(), 1.0f);
            heldSum = (double) window;
            for (auto& h : history) h.fill (0.0f);
            historyPos = 0;
            previousInterval = 0.0f;
            queueHead = queueSize = 0;
            position = 0;
            sinceRecompute = 0;
            gainReduction = 1.0f;
            slowGr = 0.0f;
            for (auto& sat : clipSat) sat.reset();
            clipWasActive = false;
        }

        // In-place on one stereo frame.
        void process (float& left, float& right) noexcept
        {
            if (window <= 1)
                return;

            // Optional pre-limiter ADAA soft-clipper referenced to the ceiling so
            // sharp 1-3 dB micro-transients can be transparently shaved before
            // triggering brickwall lookahead gain reduction.
            if (softClip > 1.0e-4f)
            {
                const float kneeScale = std::max (1.0e-4f, ceilingLin * 1.05f);
                const float invScale  = 1.0f / kneeScale;
                const float clipL = clipSat[0].process (left,  invScale, kneeScale);
                const float clipR = clipSat[1].process (right, invScale, kneeScale);
                left  += softClip * (clipL - left);
                right += softClip * (clipR - right);
                clipWasActive = true;
            }
            else if (clipWasActive)
            {
                for (auto& sat : clipSat) sat.reset();
                clipWasActive = false;
            }

            // True-peak (or sample-peak) estimate for the sample `truePeakDelay`
            // behind this one. Latency stays constant regardless of mode so PDC
            // never glitches when toggling True Peak.
            history[0][(size_t) historyPos] = left;
            history[1][(size_t) historyPos] = right;
            historyPos = (historyPos + 1) & (historySize - 1);
            float samplePeak = 0.0f, intervalPeak = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto& h = history[(size_t) ch];
                auto at = [&] (int offset)   // offset from sample k, -5 .. +6
                {
                    return h[(size_t) ((historyPos - 1 - truePeakDelay + offset) & (historySize - 1))];
                };
                samplePeak = std::max (samplePeak, std::abs (at (0)));
                if (truePeakEnabled)
                {
                    for (int phase = 0; phase < 3; ++phase)
                    {
                        float v = 0.0f;
                        for (int tap = 0; tap < tpTaps; ++tap)
                            v += tpCoef[(size_t) phase][(size_t) tap] * at (tap - (tpTaps / 2 - 1));
                        intervalPeak = std::max (intervalPeak, std::abs (v));
                    }
                }
            }
            const float peak = truePeakEnabled
                ? std::max ({ samplePeak, intervalPeak, previousInterval })
                : samplePeak;
            previousInterval = truePeakEnabled ? intervalPeak : 0.0f;
            const float need = peak > ceilingLin ? ceilingLin / peak : 1.0f;

            // Sliding minimum of r over the last `window` samples: a monotonic
            // queue of positions whose required gains increase from front to back.
            required[(size_t) position] = need;
            while (queueSize > 0 && required[(size_t) back()] >= need)
                --queueSize;
            pushBack (position);
            const int oldest = (position + 1) % window;   // leaves the window next step
            const float minimum = required[(size_t) front()];
            if (front() == oldest)
                popFront();

            // Moving average of the held minimum over the same window.
            heldSum += (double) minimum - (double) held[(size_t) position];
            held[(size_t) position] = minimum;
            if (++sinceRecompute >= 8192)   // keep the running sum from drifting
            {
                heldSum = 0.0;
                for (const float h : held) heldSum += (double) h;
                sinceRecompute = 0;
            }
            const float target = (float) (heldSum / (double) window);

            // Program-dependent dual-stage auto-release: fast release on isolated
            // transients, smoothly lengthening up to 4x on sustained limiting.
            slowGr += slowGrAlpha * ((1.0f - target) - slowGr);
            float activeReleaseCoef = releaseCoef;
            if (autoReleaseEnabled)
            {
                const float sustain = std::clamp (slowGr * 2.0f, 0.0f, 1.0f);
                activeReleaseCoef = releaseCoef + sustain * (releaseSlowCoef - releaseCoef);
            }

            // Attack is already shaped by the average; release rises slowly and
            // is never allowed above the target.
            gainReduction = target < gainReduction
                ? target
                : target + activeReleaseCoef * (gainReduction - target);
            gainReduction = std::min (gainReduction, target);

            position = (position + 1) % window;

            lines[0].write (left);
            lines[1].write (right);
            left  = lines[0].read ((float) (lookahead + truePeakDelay)) * gainReduction;
            right = lines[1].read ((float) (lookahead + truePeakDelay)) * gainReduction;

            // Floating-point safety net only; the gain above already guarantees
            // the ceiling for every sample.
            left  = std::clamp (left,  -ceilingLin, ceilingLin);
            right = std::clamp (right, -ceilingLin, ceilingLin);
        }

    private:
        int front() const noexcept { return minQueue[(size_t) queueHead]; }
        int back() const noexcept  { return minQueue[(size_t) ((queueHead + queueSize - 1) % window)]; }
        void pushBack (int index) noexcept
        {
            minQueue[(size_t) ((queueHead + queueSize) % window)] = index;
            ++queueSize;
        }
        void popFront() noexcept
        {
            queueHead = (queueHead + 1) % window;
            --queueSize;
        }

        static constexpr int tpTaps = 12;
        static constexpr int historySize = 16;   // power of two, > tpTaps
        std::array<std::array<float, tpTaps>, 3> tpCoef {};
        std::array<std::array<float, historySize>, 2> history {};
        int historyPos = 0;
        float previousInterval = 0.0f;

        std::array<DelayLine, 2> lines;
        std::array<AntialiasedTanh, 2> clipSat {};
        double sampleRate = 44100.0;
        int   lookahead = 1, window = 1;
        std::vector<float> required, held;   // ring buffers, `window` long
        std::vector<int> minQueue;           // ring of positions (monotonic queue)
        int queueHead = 0, queueSize = 0, position = 0, sinceRecompute = 0;
        double heldSum = 1.0;
        float ceilingLin = 1.0f, gainReduction = 1.0f;
        float releaseCoef = 0.0f, releaseSlowCoef = 0.0f;
        float slowGr = 0.0f, slowGrAlpha = 0.0001f;
        float softClip = 0.0f;
        bool  autoReleaseEnabled = false;
        bool  truePeakEnabled = true;
        bool  clipWasActive = false;
    };
}
