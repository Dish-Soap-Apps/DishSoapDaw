#pragma once

#include <vector>
#include <array>
#include <cmath>
#include <algorithm>
#include "Biquad.h"

namespace dishsoap::dsp
{
    // A Freeverb-style algorithmic reverb: 8 damped comb filters in parallel
    // feeding 4 allpass filters in series, per channel, with a stereo spread.
    //
    // Pro extensions (all default to no-op so the bare setParams()+process()
    // path stays identical to the classic Freeverb — the guitar amp relies on
    // that): a pre-delay, tail Modulation (chorused combs → no metallic ring),
    // an independent room Size (variable comb read length), a wet Low-Cut, and
    // Freeze (infinite sustain). Tunings are the original 44.1 kHz values scaled
    // to the running sample rate.
    class Reverb
    {
    public:
        void prepare (double sr)
        {
            sampleRate = sr;
            auto scaled = [sr] (int n)
            { return std::max (1, (int) (n * sr / 44100.0)); };

            static const int combTuning[8]    { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
            static const int allpassTuning[4] { 556, 441, 341, 225 };
            const int spread = (int) (23 * sr / 44100.0);

            for (int ch = 0; ch < 2; ++ch)
            {
                for (int i = 0; i < 8; ++i)
                    combs[(size_t) ch][(size_t) i].setSize (scaled (combTuning[i]) + ch * spread);
                for (int i = 0; i < 4; ++i)
                    allpasses[(size_t) ch][(size_t) i].setSize (scaled (allpassTuning[i]) + ch * spread);
            }

            predelayBuf.assign ((size_t) std::max (1, (int) (sr * 0.21)), 0.0f);   // up to ~200 ms
            predelayPos = 0;
            lfoInc = 0.7 / sr;
            lastLowCut = -1.0f;
            for (auto& f : lowcut) { f.makeHighpass (sr, 200.0f, 0.707f); f.reset(); }
            reset();
        }

        // Classic API — unchanged behaviour (first arg drives the decay/feedback).
        void setParams (float decay, float damping, float widthAmt, float mixAmt) noexcept
        {
            feedback = 0.70f + 0.28f * std::clamp (decay, 0.0f, 1.0f);   // 0.70..0.98
            damp     = std::clamp (damping, 0.0f, 1.0f);
            width    = std::clamp (widthAmt, 0.0f, 1.0f);
            mix      = std::clamp (mixAmt, 0.0f, 1.0f);
        }

        // --- pro extensions (optional; defaults reproduce the classic sound) ---
        void setRoomSize    (float scale)   noexcept { sizeScale = 0.30f + 0.70f * std::clamp (scale, 0.0f, 1.0f); }
        void setModulation  (float depthSm) noexcept { modDepth  = std::max (0.0f, depthSm); }
        void setPredelaySamples (int n) noexcept
        {
            const int target = std::clamp (n, 0, std::max (0, (int) predelayBuf.size() - 1));
            if (target == predelaySamples) return;
            predelaySamples = target;
            predelayRamp = std::max (1, (int) (sampleRate * 0.02));
            predelayStep = ((float) target - currentPredelay) / (float) predelayRamp;
        }
        void setFreeze      (bool on)       noexcept { frozen = on; }
        void setLowCut (float hz) noexcept
        {
            lowcutOn = hz > 25.0f;
            if (lowcutOn && std::abs (hz - lastLowCut) > 0.5f)
            { for (auto& f : lowcut) f.makeHighpass (sampleRate, hz, 0.707f); lastLowCut = hz; }
        }

        void reset() noexcept
        {
            for (auto& chan : combs)     for (auto& c : chan) c.reset();
            for (auto& chan : allpasses) for (auto& a : chan) a.reset();
            for (auto& f : lowcut) f.reset();
            std::fill (predelayBuf.begin(), predelayBuf.end(), 0.0f);
            predelayPos = 0; lfoPhase = 0.0;
            currentPredelay = (float) std::clamp (predelaySamples, 0, std::max (0, (int) predelayBuf.size() - 1));
            predelayRamp = 0;
            predelayStarted = false;
        }

        void process (float& left, float& right) noexcept
        {
            const float fbUse = frozen ? 0.999f : feedback;
            const float dUse  = frozen ? 0.0f   : damp;

            float input = (left + right) * 0.5f * 0.015f;
            if (frozen) input = 0.0f;                              // hold the current tail

            // Pre-delay (mono, into the tank only).
            // Keep recording at zero delay too: otherwise re-enabling pre-delay
            // resurrects old audio that should have aged out during bypass.
            if (! predelayBuf.empty())
            {
                const int n = (int) predelayBuf.size();
                if (! predelayStarted)
                {
                    currentPredelay = (float) std::clamp (predelaySamples, 0, n - 1);
                    predelayRamp = 0;
                    predelayStarted = true;
                }
                if (predelayRamp > 0)
                    currentPredelay = --predelayRamp == 0 ? (float) predelaySamples : currentPredelay + predelayStep;
                // A short fractional read ramp avoids a discontinuous tap jump.
                // Write first so the zero-delay endpoint is exactly the live input.
                predelayBuf[(size_t) predelayPos] = input;
                float read = (float) predelayPos - currentPredelay;
                if (read < 0) read += (float) n;
                const int first = (int) read;
                const int second = first + 1 == n ? 0 : first + 1;
                const float fraction = read - (float) first;
                input = predelayBuf[(size_t) first] * (1.0f - fraction)
                      + predelayBuf[(size_t) second] * fraction;
                if (++predelayPos >= n) predelayPos = 0;
            }

            const float twoPi = 6.283185307f;
            float wetL = 0.0f, wetR = 0.0f;
            for (int i = 0; i < 8; ++i)
            {
                const float dl = baseLenFrac (0, i);
                const float dr = baseLenFrac (1, i);
                const float mL = modDepth * (0.5f + 0.5f * std::sin (twoPi * ((float) lfoPhase + (float) i * 0.13f)));
                const float mR = modDepth * (0.5f + 0.5f * std::sin (twoPi * ((float) lfoPhase + (float) i * 0.13f + 0.25f)));
                wetL += combs[0][(size_t) i].process (input, fbUse, dUse, dl, mL);
                wetR += combs[1][(size_t) i].process (input, fbUse, dUse, dr, mR);
            }
            for (int i = 0; i < 4; ++i)
            {
                wetL = allpasses[0][(size_t) i].process (wetL);
                wetR = allpasses[1][(size_t) i].process (wetR);
            }

            const float w1 = width * 0.5f + 0.5f;
            const float w2 = (1.0f - width) * 0.5f;
            float outL = wetL * w1 + wetR * w2;
            float outR = wetR * w1 + wetL * w2;

            if (lowcutOn) { outL = lowcut[0].process (outL); outR = lowcut[1].process (outR); }

            left  = left  * (1.0f - mix) + outL * mix;
            right = right * (1.0f - mix) + outR * mix;

            lfoPhase += lfoInc; if (lfoPhase >= 1.0) lfoPhase -= 1.0;
        }

    private:
        // Variable comb read length (room size), with fractional read for modulation.
        struct Comb
        {
            std::vector<float> buffer;
            int writePos = 0, maxLen = 1;
            float store = 0.0f;
            void setSize (int n) { maxLen = std::max (2, n); buffer.assign ((size_t) maxLen, 0.0f); reset(); }
            void reset() { writePos = 0; store = 0.0f; std::fill (buffer.begin(), buffer.end(), 0.0f); }
            float process (float in, float fb, float d, float delayLen, float modSamp) noexcept
            {
                float readPos = (float) writePos - delayLen - modSamp;
                while (readPos < 0.0f) readPos += (float) maxLen;
                const int i0 = (int) readPos % maxLen;
                const int i1 = (i0 + 1) % maxLen;
                const float frac = readPos - std::floor (readPos);
                const float out = buffer[(size_t) i0] * (1.0f - frac) + buffer[(size_t) i1] * frac;
                store = out * (1.0f - d) + store * d;
                buffer[(size_t) writePos] = in + store * fb;
                if (++writePos >= maxLen) writePos = 0;
                return out;
            }
        };

        struct Allpass
        {
            std::vector<float> buffer;
            int index = 0;
            void setSize (int n) { buffer.assign ((size_t) std::max (1, n), 0.0f); reset(); }
            void reset() { index = 0; std::fill (buffer.begin(), buffer.end(), 0.0f); }
            float process (float in) noexcept
            {
                const float bufOut = buffer[(size_t) index];
                const float out = -in + bufOut;
                buffer[(size_t) index] = in + bufOut * 0.5f;
                if (++index >= (int) buffer.size()) index = 0;
                return out;
            }
        };

        float baseLenFrac (int ch, int i) const noexcept
        { return (float) combs[(size_t) ch][(size_t) i].maxLen * sizeScale; }

        std::array<std::array<Comb, 8>, 2>    combs;
        std::array<std::array<Allpass, 4>, 2> allpasses;
        std::array<Biquad, 2> lowcut;

        double sampleRate = 44100.0, lfoPhase = 0.0, lfoInc = 0.0;
        std::vector<float> predelayBuf;
        int   predelayPos = 0, predelaySamples = 0;
        int predelayRamp = 0;
        float currentPredelay = 0, predelayStep = 0;
        bool predelayStarted = false;
        float feedback = 0.84f, damp = 0.2f, width = 1.0f, mix = 0.3f;
        float sizeScale = 1.0f, modDepth = 0.0f, lastLowCut = -1.0f;
        bool  lowcutOn = false, frozen = false;
    };
}
