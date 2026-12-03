#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>
#include <utility>   // std::move
#include <vector>

namespace dishsoap::dsp
{
    // ── Wavetable ────────────────────────────────────────────────────────────
    // N morphable frames of one cycle each, MIPMAPPED: mip level k keeps only
    // the harmonics that stay below Nyquist when played high — the classic
    // anti-aliasing scheme (choose the mip from the playback frequency; no
    // runtime cost). Frames are defined as harmonic spectra and rendered
    // additively at build time with a complex-rotation recurrence (fast; no
    // FFT dependency). Tables are immutable after construction and shared.
    struct Wavetable
    {
        static constexpr int frameLen  = 2048;   // power of two (mask wrap)
        static constexpr int numFrames = 8;
        static constexpr int maxHarm   = 512;    // mip 0 harmonic cap
        static constexpr int numMips   = 10;     // 512,256,...,1 harmonics

        juce::String name;
        // data[mip][frame][sample]
        std::vector<std::array<std::array<float, frameLen>, numFrames>> mips;

        const float* frame (int mip, int f) const noexcept
        {
            return mips[(size_t) juce::jlimit (0, numMips - 1, mip)]
                       [(size_t) juce::jlimit (0, numFrames - 1, f)].data();
        }

        // Build from per-frame harmonic spectra: amp[h] (h = 1..maxHarm) and an
        // optional phase per harmonic. Each frame is normalized by its OWN mip-0
        // peak, and the same gain is applied to all its mips — so mip switches
        // never step in level and the morph stays balanced.
        static Wavetable build (juce::String tableName,
                                const std::array<std::vector<float>, numFrames>& amps,
                                const std::array<std::vector<float>, numFrames>* phases = nullptr)
        {
            Wavetable t;
            t.name = std::move (tableName);
            t.mips.resize (numMips);

            for (int f = 0; f < numFrames; ++f)
            {
                const auto& a = amps[(size_t) f];
                float frameGain = 1.0f;

                for (int mip = 0; mip < numMips; ++mip)
                {
                    const int cap = juce::jmax (1, maxHarm >> mip);
                    auto& out = t.mips[(size_t) mip][(size_t) f];
                    out.fill (0.0f);

                    for (int h = 1; h <= cap && h <= (int) a.size(); ++h)
                    {
                        const float amp = a[(size_t) (h - 1)];
                        if (amp == 0.0f)
                            continue;
                        const double ph0 = phases != nullptr
                                               && (size_t) (h - 1) < (*phases)[(size_t) f].size()
                                           ? (double) (*phases)[(size_t) f][(size_t) (h - 1)] : 0.0;

                        // sin(2*pi*h*n/N + ph0) via complex rotation — ~2 mul/add
                        // per sample instead of a sin() call.
                        const double w  = juce::MathConstants<double>::twoPi * h / frameLen;
                        const double cd = std::cos (w), sd = std::sin (w);
                        double c = std::cos (ph0), s = std::sin (ph0);
                        for (int n = 0; n < frameLen; ++n)
                        {
                            out[(size_t) n] += amp * (float) s;
                            const double c2 = c * cd - s * sd;
                            s = s * cd + c * sd;
                            c = c2;
                        }
                    }

                    if (mip == 0)
                    {
                        float peak = 1.0e-9f;
                        for (float v : out) peak = juce::jmax (peak, std::abs (v));
                        frameGain = 1.0f / peak;
                    }
                    for (float& v : out) v *= frameGain;
                }
            }
            return t;
        }
    };

    // ── Factory tables ───────────────────────────────────────────────────────
    // Five mathematically-generated tables, built once per process on first
    // use (function-local static; shared by every synth instance).
    inline const std::vector<Wavetable>& factoryWavetables()
    {
        static const std::vector<Wavetable> tables = []
        {
            using Amps = std::array<std::vector<float>, Wavetable::numFrames>;
            static constexpr int H = Wavetable::maxHarm;
            static constexpr int F = Wavetable::numFrames;

            auto zeros = [] { return std::vector<float> ((size_t) H, 0.0f); };

            // "Basic": morph sine -> triangle -> saw -> square across 8 frames
            // by interpolating between the four classic spectra.
            Amps basic;
            {
                auto sine = zeros(), tri = zeros(), saw = zeros(), sqr = zeros();
                sine[0] = 1.0f;
                for (int h = 1; h <= H; ++h)
                {
                    if (h % 2 == 1)
                    {
                        tri[(size_t) (h - 1)] = ((h - 1) % 4 == 0 ? 1.0f : -1.0f)
                                                / (float) (h * h);
                        sqr[(size_t) (h - 1)] = 1.0f / (float) h;
                    }
                    saw[(size_t) (h - 1)] = 1.0f / (float) h;
                }
                const std::vector<float>* anchors[4] = { &sine, &tri, &saw, &sqr };
                for (int f = 0; f < F; ++f)
                {
                    const float x = (float) f / (F - 1) * 3.0f;      // 0..3 across anchors
                    const int   a = juce::jmin ((int) x, 2);
                    const float t = x - (float) a;
                    auto& out = basic[(size_t) f]; out = zeros();
                    for (int h = 0; h < H; ++h)
                        out[(size_t) h] = (*anchors[a])[(size_t) h] * (1.0f - t)
                                        + (*anchors[a + 1])[(size_t) h] * t;
                }
            }

            // "Harmonics": each frame stacks more partials (1,2,4,...) with a
            // gentle 1/sqrt(h) tilt — organ-like growth across the morph.
            Amps harmonics;
            for (int f = 0; f < F; ++f)
            {
                auto& out = harmonics[(size_t) f]; out = zeros();
                const int count = 1 << f;                            // 1..128 partials
                for (int h = 1; h <= count && h <= H; ++h)
                    out[(size_t) (h - 1)] = 1.0f / std::sqrt ((float) h);
            }

            // "Vocal": two formant peaks (gaussian bumps over a 1/h bed) that
            // sweep a..e..i..o..u-ish positions across the frames.
            Amps vocal;
            {
                const float f1[F] = {  8.0f, 10.0f, 12.0f,  6.0f,  5.0f,  4.0f,  6.0f,  9.0f };
                const float f2[F] = { 22.0f, 30.0f, 40.0f, 18.0f, 14.0f, 10.0f, 24.0f, 34.0f };
                for (int f = 0; f < F; ++f)
                {
                    auto& out = vocal[(size_t) f]; out = zeros();
                    for (int h = 1; h <= 64; ++h)
                    {
                        const float d1 = ((float) h - f1[f]) / 2.5f;
                        const float d2 = ((float) h - f2[f]) / 4.0f;
                        out[(size_t) (h - 1)] = 0.08f / (float) h
                                              + std::exp (-d1 * d1)
                                              + 0.7f * std::exp (-d2 * d2);
                    }
                }
            }

            // "Digital": saw-tilted spectra with deterministic pseudo-random
            // sign/phase scatter that intensifies across frames — harsh/gritty.
            Amps digital;
            std::array<std::vector<float>, F> digitalPhase;
            for (int f = 0; f < F; ++f)
            {
                auto& out = digital[(size_t) f]; out = zeros();
                auto& ph  = digitalPhase[(size_t) f]; ph.assign ((size_t) H, 0.0f);
                juce::uint32 seed = 0x9E3779B9u + (juce::uint32) f * 0x85EBCA6Bu;
                auto rng = [&seed]
                {
                    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                    return (float) (seed & 0xFFFF) / 65535.0f;
                };
                const float chaos = (float) f / (F - 1);
                for (int h = 1; h <= 256; ++h)
                {
                    out[(size_t) (h - 1)] = 1.0f / (float) h;
                    ph[(size_t) (h - 1)]  = chaos * rng() * juce::MathConstants<float>::twoPi;
                }
            }

            // "Bell": sparse quasi-inharmonic partials, thinning/shifting
            // across the morph — struck-metal flavours.
            Amps bell;
            {
                const int partials[] = { 1, 3, 7, 12, 19, 27, 38, 50 };
                for (int f = 0; f < F; ++f)
                {
                    auto& out = bell[(size_t) f]; out = zeros();
                    for (int k = 0; k < 8; ++k)
                    {
                        const int h = partials[k] + (k > 0 ? (f * k) / 3 : 0);
                        if (h <= H)
                            out[(size_t) (h - 1)] += std::pow (0.62f, (float) k)
                                                   * (k == 0 ? 1.0f : 0.9f);
                    }
                }
            }

            std::vector<Wavetable> out;
            out.push_back (Wavetable::build ("Basic",     basic));
            out.push_back (Wavetable::build ("Harmonics", harmonics));
            out.push_back (Wavetable::build ("Vocal",     vocal));
            out.push_back (Wavetable::build ("Digital",   digital, &digitalPhase));
            out.push_back (Wavetable::build ("Bell",      bell));
            return out;
        }();
        return tables;
    }

    // ── Oscillator ───────────────────────────────────────────────────────────
    // Phase-accumulator playback with frame-position morphing (linear blend
    // between adjacent frames) and cubic sample interpolation. The mip level
    // follows the playback frequency so the top harmonic stays below Nyquist.
    class WavetableOscillator
    {
    public:
        void setSampleRate (double sr) noexcept { sampleRate = sr; updateMip(); }
        void setTable (const Wavetable* t) noexcept { table = t; }
        void reset (double phase01 = 0.0) noexcept { phase = phase01; }

        void setFrequency (float hz) noexcept
        {
            freq = juce::jmax (0.01f, hz);
            inc  = (double) freq / juce::jmax (1.0, sampleRate);
            updateMip();
        }

        // position: 0..1 morph across the table's frames.
        float next (float position01) noexcept
        {
            if (table == nullptr)
                return 0.0f;

            const float fpos  = juce::jlimit (0.0f, 1.0f, position01)
                                * (float) (Wavetable::numFrames - 1);
            const int   f0    = juce::jmin ((int) fpos, Wavetable::numFrames - 2);
            const float ffrac = fpos - (float) f0;

            const double idx = phase * Wavetable::frameLen;
            const float  s0  = readCubic (table->frame (mip, f0),     idx);
            const float  s1  = readCubic (table->frame (mip, f0 + 1), idx);

            phase += inc;
            if (phase >= 1.0) phase -= 1.0;

            return s0 + ffrac * (s1 - s0);
        }

    private:
        void updateMip() noexcept
        {
            // Highest allowed harmonic so h*f0 < Nyquist (with a soft margin).
            const double allowed = sampleRate > 0.0 ? sampleRate * 0.5 / juce::jmax (1.0, (double) freq)
                                                    : Wavetable::maxHarm;
            int m = 0;
            while (m < Wavetable::numMips - 1 && (Wavetable::maxHarm >> m) > allowed)
                ++m;
            mip = m;
        }

        static float readCubic (const float* d, double idx) noexcept
        {
            constexpr int mask = Wavetable::frameLen - 1;
            const int    i1 = (int) idx & mask;
            const int    i0 = (i1 - 1) & mask;
            const int    i2 = (i1 + 1) & mask;
            const int    i3 = (i1 + 2) & mask;
            const float  t  = (float) (idx - std::floor (idx));

            // 4-point Catmull-Rom.
            const float y0 = d[i0], y1 = d[i1], y2 = d[i2], y3 = d[i3];
            const float a = 0.5f * (3.0f * (y1 - y2) - y0 + y3);
            const float b = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c = 0.5f * (y2 - y0);
            return ((a * t + b) * t + c) * t + y1;
        }

        const Wavetable* table = nullptr;
        double sampleRate = 44100.0, phase = 0.0, inc = 0.0;
        float  freq = 440.0f;
        int    mip  = 0;
    };
}
