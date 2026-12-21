#pragma once

#include "DelayLine.h"
#include <cmath>
#include <vector>
#include <array>

namespace dishsoap::dsp
{
    // An 8x8 Householder feedback-delay-network reverb — the successor to the
    // Freeverb comb bank (which stays untouched for the AmpSim's spring/room).
    //
    // Why an FDN: the Householder matrix H = I - (2/N)*J is orthogonal, so the
    // network is lossless by construction and the decay comes ONLY from the
    // per-line gains g_i = 10^(-3 * len_i / (T60 * sr)) — which makes the decay
    // time exact and frequency-independent before damping. Echo density grows
    // quadratically instead of Freeverb's fixed comb density, so the tail is
    // dense and non-metallic. Three of the eight lines are gently modulated
    // (fractional reads via readCubic) to break up any residual modes.
    //
    // API mirrors dsp::Reverb so the plugin can swap types without rewiring:
    // prepare / setParams / setRoomSize / setModulation / setPredelaySamples /
    // setLowCut / setFreeze / process(l, r). Real-time-safe: all allocation in
    // prepare(); process() is bounded, allocation- and lock-free.
    class FdnReverb
    {
    public:
        void prepare (double newSampleRate)
        {
            sr = newSampleRate;
            const double scale = sr / 44100.0;

            for (int i = 0; i < N; ++i)
            {
                // Mutually-prime base lengths spanning ~25..89 ms at 44.1k.
                baseLen[i] = (float) ((double) kBaseLen[i] * scale);
                lines[i].prepare ((int) (baseLen[i] * 1.3f) + 8);   // size + mod headroom
                lines[i].reset();
                lp[i] = 0.0f;
            }

            // Input diffusion: four short series allpasses (Freeverb's classic
            // lengths), enough to smear the input before it enters the network.
            static constexpr int apLen[4] = { 142, 107, 379, 277 };
            for (int a = 0; a < 4; ++a)
            {
                aps[a].buf.assign ((size_t) ((double) apLen[a] * scale) + 4, 0.0f);
                aps[a].pos = 0;
            }

            pre.prepare ((int) (0.27 * sr) + 8);   // 200 ms predelay + ER taps
            pre.reset();
            for (int k = 0; k < 6; ++k)
                scaledErTap[k] = erTap[k] * (float) scale;

            hpL.reset(); hpR.reset();
            if (lowcutOn) { hpL.set (sr, pLowCut); hpR.set (sr, pLowCut); }
            modPhase = { 0.0, 0.33, 0.66 };
            dirty = true;
        }

        void setParams (float decay01, float damp01, float width01, float mix01)
        {
            if (decay01 != pDecay || damp01 != pDamp) dirty = true;
            pDecay = decay01; pDamp = damp01; width = width01; mix = mix01;
        }
        void setRoomSize (float size01)      { if (size01 != pSize) { pSize = size01; dirty = true; } }
        void setModulation (float depth)     { modDepth = depth * 0.15f; }   // plugin sends 0..10 → up to 1.5 samples
        void setPredelaySamples (int n)      { preSamples = (float) std::max (0, n); }
        void setLowCut (float hz)
        {
            if (std::abs (hz - pLowCut) > 0.5f)
            {
                pLowCut = hz;
                lowcutOn = hz > 24.0f;
                if (lowcutOn) { hpL.set (sr, hz); hpR.set (sr, hz); }
            }
        }
        void setFreeze (bool f)              { frozen = f; }

        void reset() noexcept
        {
            for (int i = 0; i < N; ++i)
            {
                lines[i].reset();
                lp[i] = 0.0f;
            }
            for (auto& ap : aps)
            {
                std::fill (ap.buf.begin(), ap.buf.end(), 0.0f);
                ap.pos = 0;
            }
            pre.reset();
            hpL.reset();
            hpR.reset();
            modPhase = { 0.0, 0.33, 0.66 };
        }

        void process (float& l, float& r) noexcept
        {
            if (dirty) refresh();

            const float dryL = l, dryR = r;

            // Predelay (mono into the network).
            pre.write (0.5f * (l + r));
            const float preOut = pre.read (preSamples);

            // Early reflections: sparse taps off the predelay line, alternating
            // signs, split between the ears — the "room shape" before the tail.
            float erL = 0.0f, erR = 0.0f;
            for (int k = 0; k < 6; ++k)
            {
                const float tap = pre.read (preSamples + scaledErTap[k]) * erGain[k];
                if ((k & 1) == 0) erL += tap; else erR += tap;
            }

            // Input diffusion.
            float dif = preOut;
            for (auto& ap : aps)
                dif = ap.process (dif);

            // The network: read (three lines gently modulated), damp, decay,
            // then Householder-mix back in. H = I - (2/N)*J applies in O(N).
            float y[N], d[N], sum = 0.0f;
            const float scaledMod = modDepth * (float) (sr / 44100.0);
            for (int i = 0; i < N; ++i)
            {
                float delay = curLen[i];
                if (scaledMod > 0.0001f)
                {
                    if (i == 0)      delay += scaledMod * (float) std::sin (modPhase[0] * kTwoPi);
                    else if (i == 3) delay += scaledMod * (float) std::sin (modPhase[1] * kTwoPi);
                    else if (i == 6) delay += scaledMod * (float) std::sin (modPhase[2] * kTwoPi);
                }
                y[i] = lines[i].readCubic (delay);
            }
            for (int i = 0; i < N; ++i)
            {
                lp[i] += dampK * (y[i] - lp[i]);                       // per-line HF damping
                d[i]   = (frozen ? y[i] : lp[i]) * (frozen ? 1.0f : g[i]);
                sum   += d[i];
            }
            const float h   = (2.0f / (float) N) * sum;
            const float inj = frozen ? 0.0f : dif * 0.4f;
            for (int i = 0; i < N; ++i)
                lines[i].write (((i & 1) != 0 ? -inj : inj) + d[i] - h);

            // Stereo taps: independent alternating-sign halves decorrelate L/R.
            float wetL = 0.35f * (y[0] - y[1] + y[2] - y[3]) + erL;
            float wetR = 0.35f * (y[4] - y[5] + y[6] - y[7]) + erR;

            // Width via mid/side on the wet signal.
            const float m = 0.5f * (wetL + wetR);
            const float s = 0.5f * (wetL - wetR) * width;
            wetL = m + s; wetR = m - s;

            if (lowcutOn)
            {
                wetL = hpL.process (wetL);
                wetR = hpR.process (wetR);
            }

            l = dryL * (1.0f - mix) + wetL * mix;
            r = dryR * (1.0f - mix) + wetR * mix;

            for (int p = 0; p < 3; ++p)
            {
                modPhase[p] += kModRate[p] / sr;
                if (modPhase[p] >= 1.0) modPhase[p] -= 1.0;
            }
        }

    private:
        static constexpr int    N       = 8;
        static constexpr double kTwoPi  = 6.283185307179586;
        // Mutually prime, ~25..89 ms at 44.1 kHz.
        static constexpr int    kBaseLen[N] = { 1123, 1559, 1907, 2251, 2683, 3079, 3469, 3907 };
        static constexpr double kModRate[3] = { 0.31, 0.53, 0.71 };   // Hz, offset phases

        // Recompute lengths / decay gains / damping when a control changed
        // (cheap: eight pows, only on actual change).
        void refresh() noexcept
        {
            dirty = false;
            const float t60 = 0.2f * std::pow (60.0f, pDecay);        // 0.2 s .. 12 s
            const float sizeScale = 0.45f + 0.80f * pSize;            // lines shrink for small rooms
            for (int i = 0; i < N; ++i)
            {
                curLen[i] = baseLen[i] * sizeScale;
                g[i] = std::pow (10.0f, -3.0f * curLen[i] / (t60 * (float) sr));
            }
            // Damping cutoff: 12 kHz (open) down to ~1.5 kHz (dark).
            const float fc = 12000.0f * std::pow (1500.0f / 12000.0f, pDamp);
            dampK = 1.0f - std::exp (-2.0f * 3.14159265f * fc / (float) sr);
        }

        // A minimal Schroeder allpass (feedback 0.5) for input diffusion.
        struct Allpass
        {
            std::vector<float> buf;
            int pos = 0;
            float process (float x) noexcept
            {
                const float bufOut = buf[(size_t) pos];
                const float v = x - 0.5f * bufOut;
                buf[(size_t) pos] = v;
                if (++pos >= (int) buf.size()) pos = 0;
                return bufOut + 0.5f * v;
            }
        };

        // A one-pole highpass for the wet low-cut.
        struct OnePoleHp
        {
            float k = 0.0f, state = 0.0f;
            void set (double sr_, float hz) noexcept { k = 1.0f - std::exp (-2.0f * 3.14159265f * hz / (float) sr_); }
            void reset() noexcept                    { state = 0.0f; }
            float process (float x) noexcept         { state += k * (x - state); return x - state; }
        };

        double sr = 44100.0;
        DelayLine lines[N];
        DelayLine pre;
        Allpass   aps[4];
        OnePoleHp hpL, hpR;

        float baseLen[N] {}, curLen[N] {}, g[N] {}, lp[N] {};
        float dampK = 0.5f;
        std::array<double, 3> modPhase { 0.0, 0.33, 0.66 };

        // Early-reflection taps (samples at 44.1k, scaled in prepare()).
        const float erTap[6]  { 309.0f, 573.0f, 838.0f, 1279.0f, 1632.0f, 2073.0f };
        float scaledErTap[6]  { 309.0f, 573.0f, 838.0f, 1279.0f, 1632.0f, 2073.0f };
        const float erGain[6] { 0.28f, -0.24f, 0.20f, -0.16f, 0.12f, -0.09f };

        float pDecay = 0.6f, pDamp = 0.3f, pSize = 0.7f, pLowCut = 20.0f;
        float width = 1.0f, mix = 0.3f, modDepth = 0.0f, preSamples = 0.0f;
        bool  frozen = false, lowcutOn = false, dirty = true;
    };
}
