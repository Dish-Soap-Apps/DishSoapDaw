#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/AntialiasedNonlinearity.h"
#include <atomic>
#include <cmath>
#include <cstdint>   // uint32_t/int32_t in the RNG (not from <cmath> on libstdc++)

namespace dishsoap
{
    // ── Dish Soap DrumSynth ──────────────────────────────────────────────────
    // A fully SYNTHESIZED drum machine — no samples. Every voice is an analog-
    // style model in the 808/909 tradition: sine bodies with exponential pitch
    // envelopes, filtered noise, and a six-square metallic bank for the hats.
    // GM note map (36 kick, 38 snare, 42/46 hats, 39 clap, 41/45/48 toms,
    // 37 rim click) so the host's drum grid works out of the box.
    //
    // Real-time rules: every voice is a fixed-size struct; triggering only
    // resets floats and (re)computes biquad coefficients — no allocation, no
    // locks, no I/O anywhere on the audio thread.

    // Tiny xorshift white-noise source. juce::Random is fine off-thread but we
    // want a deterministic, branch-free generator per voice.
    struct DrumNoise
    {
        uint32_t s = 0x9E3779B9u;
        float next() noexcept
        {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            return (float) (int32_t) s * 4.6566129e-10f;   // -1..1
        }
    };

    // ── Kick: sine + exponential pitch drop + attack click ──────────────────
    struct KickVoice
    {
        void prepare (double s) noexcept { sr = s; active = false; saturation.reset(); }

        void trigger (float tuneHz, float punch01, float decayS,
                      float click01, float drive01, float v) noexcept
        {
            tune = tuneHz; punch = punch01; decay = decayS;
            click = click01; drive = drive01; vel = v;
            t = 0.0; phase = 0.0; saturation.reset(); active = true;
        }

        float render() noexcept
        {
            const double ts = t / sr;
            // Pitch envelope: sweep from up to ~12x the base pitch down to it.
            // More punch = wider sweep AND faster settle (the "knock").
            const double bendAmt = 2.0 + 10.0 * (double) punch;
            const double bendTc  = 0.020 - 0.012 * (double) punch;
            const double f = (double) tune * (1.0 + bendAmt * std::exp (-ts / bendTc));
            phase += juce::MathConstants<double>::twoPi * f / sr;

            const float amp = (float) std::exp (-ts / (double) decay);
            float x = (float) std::sin (phase) * amp;
            if (ts < 0.004)   // attack click: a 1.2 ms burst of the 6th harmonic
                x += click * (float) (std::sin (phase * 6.0) * std::exp (-ts / 0.0012));

            t += 1.0;
            if (amp < 1.0e-4f) active = false;
            const float saturationGain = 0.8f + 4.0f * drive;
            return saturation.process (
                x, saturationGain, 1.0f / std::tanh (saturationGain)) * vel;
        }

        double sr = 44100.0, t = 0.0, phase = 0.0;
        float tune = 48, punch = 0.6f, decay = 0.4f, click = 0.35f, drive = 0.2f, vel = 1;
        dsp::AntialiasedTanh saturation;
        bool active = false;
    };

    // ── Snare: two-oscillator body + bandpassed "snappy" noise ──────────────
    struct SnareVoice
    {
        void prepare (double s) noexcept { sr = s; active = false; }

        void trigger (float tuneHz, float snap01, float toneHz, float decayS, float v) noexcept
        {
            tune = tuneHz; snap = snap01; decay = decayS; vel = v;
            t = 0.0; p1 = p2 = 0.0; active = true;
            noiseBp.makeBandpass (sr, (float) juce::jmin ((double) toneHz, sr * 0.45), 0.85f);
            noiseHp.makeHighpass (sr, 320.0f, 0.707f);
            noiseBp.reset(); noiseHp.reset();
        }

        float render() noexcept
        {
            const double ts = t / sr;
            // Body: fundamental + a non-integer partial (the 808 pair), with a
            // slight pitch drop on the attack.
            const double bend = 1.0 + 0.6 * std::exp (-ts / 0.012);
            p1 += juce::MathConstants<double>::twoPi * tune * bend / sr;
            p2 += juce::MathConstants<double>::twoPi * tune * 1.83 * bend / sr;
            const float bodyEnv = (float) std::exp (-ts / (double) (decay * 0.45f));
            const float body = ((float) std::sin (p1) + 0.5f * (float) std::sin (p2)) * bodyEnv;

            const float snapEnv = (float) std::exp (-ts / (double) decay);
            const float n = noiseHp.process (noiseBp.process (noise.next())) * 2.2f * snapEnv;

            t += 1.0;
            if (snapEnv < 1.0e-4f) active = false;
            return (body * (1.0f - 0.75f * snap) * 0.8f + n * snap) * vel;
        }

        double sr = 44100.0, t = 0.0, p1 = 0.0, p2 = 0.0;
        float tune = 185, snap = 0.6f, decay = 0.22f, vel = 1;
        dsp::Biquad noiseBp, noiseHp;
        DrumNoise noise;
        bool active = false;
    };

    // ── Hat: the classic 808 six-square metallic bank -> BP -> HP ───────────
    struct HatVoice
    {
        static constexpr double ratios[6] = { 2.0, 3.0, 4.16, 5.43, 6.79, 8.21 };

        void prepare (double s) noexcept { sr = s; active = false; }

        void trigger (float tuneRatio, float metal01, float decayS, float v) noexcept
        {
            base = 40.0 * (double) tuneRatio; metal = metal01; decay = decayS; vel = v;
            t = 0.0; for (auto& p : ph) p = 0.0;
            bp.makeBandpass (sr, (float) juce::jmin (9000.0 * (double) tuneRatio, sr * 0.42), 1.2f);
            hp.makeHighpass (sr, (float) juce::jmin (7000.0 * std::sqrt ((double) tuneRatio), sr * 0.4), 0.707f);
            bp.reset(); hp.reset();
            chokeFade = 1.0f; choking = false; active = true;
        }

        // Closed hat cuts the open hat (choke group) with a 1 ms fade — never a click.
        void choke() noexcept { if (active) choking = true; }

        float render() noexcept
        {
            const double ts = t / sr;
            float m = 0.0f;
            for (int i = 0; i < 6; ++i)
            {
                ph[i] += juce::MathConstants<double>::twoPi * base * ratios[i] / sr;
                m += (std::sin (ph[i]) > 0.0 ? 1.0f : -1.0f);
            }
            m *= (1.0f / 6.0f);

            float x = m * metal + noise.next() * (1.0f - 0.8f * metal);
            x = hp.process (bp.process (x)) * 2.4f;

            const float env = (float) std::exp (-ts / (double) decay);
            if (choking)
            {
                chokeFade -= 1000.0f / (float) sr;
                if (chokeFade <= 0.0f) { chokeFade = 0.0f; active = false; }
            }

            t += 1.0;
            if (env < 1.0e-4f) active = false;
            return x * env * chokeFade * vel;
        }

        double sr = 44100.0, t = 0.0, base = 40.0;
        double ph[6] { };
        float metal = 0.8f, decay = 0.1f, vel = 1, chokeFade = 1.0f;
        dsp::Biquad bp, hp;
        DrumNoise noise;
        bool active = false, choking = false;
    };

    // ── Tom: tunable sine with pitch bend + a short skin "slap" ─────────────
    struct TomVoice
    {
        void prepare (double s) noexcept { sr = s; active = false; }

        void trigger (float f0Hz, float bend01, float decayS, float v) noexcept
        {
            f0 = f0Hz; bend = bend01; decay = decayS; vel = v;
            t = 0.0; phase = 0.0; active = true;
        }

        float render() noexcept
        {
            const double ts = t / sr;
            const double f = (double) f0 * (1.0 + 1.2 * (double) bend * std::exp (-ts / 0.06));
            phase += juce::MathConstants<double>::twoPi * f / sr;

            const float amp = (float) std::exp (-ts / (double) decay);
            float x = (float) std::sin (phase) * amp;
            if (ts < 0.01)   // stick-on-skin transient
                x += 0.4f * noise.next() * (float) std::exp (-ts / 0.004);

            t += 1.0;
            if (amp < 1.0e-4f) active = false;
            return x * vel;
        }

        double sr = 44100.0, t = 0.0, phase = 0.0;
        float f0 = 105, bend = 0.45f, decay = 0.35f, vel = 1;
        DrumNoise noise;
        bool active = false;
    };

    // ── Clap: bandpassed noise with the classic 3-burst + tail envelope ─────
    struct ClapVoice
    {
        void prepare (double s) noexcept { sr = s; active = false; }

        void trigger (float toneHz, float spread01, float decayS, float v) noexcept
        {
            gap = 0.006 + 0.018 * (double) spread01;   // 6..24 ms between pre-hits
            decay = decayS; vel = v;
            bp.makeBandpass (sr, (float) juce::jmin ((double) toneHz, sr * 0.45), 1.9f);
            bp.reset();
            t = 0.0; active = true;
        }

        float render() noexcept
        {
            const double ts  = t / sr;
            const double pre = 3.0 * gap;
            // Three fast retriggered bursts (many hands, slightly apart), then
            // the room tail.
            const float env = ts < pre
                ? (float) std::exp (-std::fmod (ts, gap) / 0.0045)
                : (float) std::exp (-(ts - pre) / (double) decay);

            const float x = bp.process (noise.next()) * env * 2.6f;
            t += 1.0;
            if (ts > pre && env < 1.0e-4f) active = false;
            return x * vel;
        }

        double sr = 44100.0, t = 0.0, gap = 0.015;
        float decay = 0.25f, vel = 1;
        dsp::Biquad bp;
        DrumNoise noise;
        bool active = false;
    };

    // ── Click / rim: a very short tuned tick with a noise edge ──────────────
    struct ClickVoice
    {
        void prepare (double s) noexcept { sr = s; active = false; }

        void trigger (float tuneHz, float decayS, float v) noexcept
        {
            tune = tuneHz; decay = decayS; vel = v;
            t = 0.0; phase = 0.0; active = true;
        }

        float render() noexcept
        {
            const double ts = t / sr;
            phase += juce::MathConstants<double>::twoPi * (double) tune / sr;
            const float amp = (float) std::exp (-ts / (double) decay);
            float x = (float) std::sin (phase) * amp
                    + 0.5f * noise.next() * (float) std::exp (-ts / 0.0008);
            t += 1.0;
            if (amp < 1.0e-4f) active = false;
            return x * vel;
        }

        double sr = 44100.0, t = 0.0, phase = 0.0;
        float tune = 1700, decay = 0.018f, vel = 1;
        DrumNoise noise;
        bool active = false;
    };

    // ── The processor ────────────────────────────────────────────────────────
    class DrumSynthProcessor : public PluginBase
    {
    public:
        using APVTS = juce::AudioProcessorValueTreeState;

        DrumSynthProcessor();

        void prepareToPlay (double sampleRate, int samplesPerBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;

        static APVTS::ParameterLayout layout();

        // Editor audition: queue a note; the audio thread fires it at the top
        // of the next block (atomic hand-over, no locks).
        void preview (int note) noexcept { previewNote.store (note); }

        // Per-voice trigger counters so the editor can flash pads.
        // Order: kick, snare, chat, ohat, tom, clap, click.
        std::atomic<int> uiTrig[7] { };

    private:
        void triggerNote (int note, float vel01) noexcept;
        void renderSegment (float* l, float* r, int start, int end) noexcept;
        std::atomic<float>* P (const char* id) { return apvts.getRawParameterValue (id); }

        double sr = 44100.0;
        KickVoice  kick;
        SnareVoice snare;
        HatVoice   chat, ohat;
        TomVoice   toms[3];        // low / mid / high
        ClapVoice  clap;
        ClickVoice click;

        std::atomic<int> previewNote { -1 };
        juce::SmoothedValue<float> masterGain;

        // Per-segment mix state (level+pan resolved once per MIDI segment).
        struct Mix { float l = 0.7f, r = 0.7f; };
        Mix mKick, mSnare, mChat, mOhat, mTom, mClap, mClick;
        float driveAmt = 0.15f;
        dsp::AntialiasedTanh masterSaturation[2];

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DrumSynthProcessor)
    };
}
