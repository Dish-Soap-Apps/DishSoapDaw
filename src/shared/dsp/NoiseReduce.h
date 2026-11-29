#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include <cmath>
#include <algorithm>
#include <utility>

namespace dishsoap::audioedit
{
    // Profile-based noise reduction (spectral subtraction), OFFLINE only.
    //
    //   1. computeNoiseProfile() learns the average magnitude spectrum of a
    //      "room tone" region (a stretch the user knows is just noise).
    //   2. noiseReduce() STFTs the whole clip and, per frequency bin, subtracts
    //      the noise profile's magnitude (scaled by `amount`), keeps the phase,
    //      floors the result so it never inverts, and overlap-adds back.
    //
    // Uses a tiny self-contained radix-2 FFT so it needs no juce_dsp link. This
    // is heavy; callers must run it off the audio thread (and ideally off the
    // message thread for long clips).

    namespace fftdetail
    {
        // In-place radix-2 Cooley-Tukey FFT. size = re.size() must be a power of 2.
        inline void fft (std::vector<float>& re, std::vector<float>& im, bool inverse)
        {
            const int n = (int) re.size();

            for (int i = 1, j = 0; i < n; ++i)   // bit-reversal permutation
            {
                int bit = n >> 1;
                for (; j & bit; bit >>= 1) j ^= bit;
                j ^= bit;
                if (i < j) { std::swap (re[(size_t) i], re[(size_t) j]); std::swap (im[(size_t) i], im[(size_t) j]); }
            }

            for (int len = 2; len <= n; len <<= 1)
            {
                const float ang = (inverse ? 2.0f : -2.0f) * juce::MathConstants<float>::pi / (float) len;
                const float wre = std::cos (ang), wim = std::sin (ang);
                for (int i = 0; i < n; i += len)
                {
                    float cre = 1.0f, cim = 0.0f;
                    for (int k = 0; k < len / 2; ++k)
                    {
                        const int a = i + k, b = i + k + len / 2;
                        const float ure = re[(size_t) a], uim = im[(size_t) a];
                        const float vre = re[(size_t) b] * cre - im[(size_t) b] * cim;
                        const float vim = re[(size_t) b] * cim + im[(size_t) b] * cre;
                        re[(size_t) a] = ure + vre; im[(size_t) a] = uim + vim;
                        re[(size_t) b] = ure - vre; im[(size_t) b] = uim - vim;
                        const float ncre = cre * wre - cim * wim;
                        cim = cre * wim + cim * wre;
                        cre = ncre;
                    }
                }
            }

            if (inverse)
                for (int i = 0; i < n; ++i) { re[(size_t) i] /= (float) n; im[(size_t) i] /= (float) n; }
        }

        inline std::vector<float> hann (int size)
        {
            std::vector<float> w ((size_t) size);
            for (int i = 0; i < size; ++i)
                w[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) (size - 1));
            return w;
        }

        inline std::vector<float> monoSum (const juce::AudioBuffer<float>& b)
        {
            const int n = b.getNumSamples(), ch = juce::jmax (1, b.getNumChannels());
            std::vector<float> m ((size_t) juce::jmax (0, n), 0.0f);
            for (int c = 0; c < b.getNumChannels(); ++c)
                for (int i = 0; i < n; ++i) m[(size_t) i] += b.getSample (c, i) / (float) ch;
            return m;
        }
    }

    struct NoiseProfile
    {
        std::vector<float> mag;   // average magnitude per bin (0..fftSize/2)
        int fftSize = 0;
    };

    // Start index of the lowest-energy window of `regionLen` samples — the best
    // automatic room-tone candidate for a noise profile.
    inline int findQuietestRegion (const juce::AudioBuffer<float>& b, int regionLen)
    {
        const int n = b.getNumSamples();
        if (n <= regionLen)
            return 0;
        const int step = juce::jmax (1, regionLen / 4);
        int best = 0;
        double bestEnergy = -1.0;
        for (int pos = 0; pos + regionLen <= n; pos += step)
        {
            double s = 0.0;
            for (int c = 0; c < b.getNumChannels(); ++c)
            {
                const float* d = b.getReadPointer (c);
                for (int i = 0; i < regionLen; ++i) s += (double) d[pos + i] * d[pos + i];
            }
            if (bestEnergy < 0.0 || s < bestEnergy) { bestEnergy = s; best = pos; }
        }
        return best;
    }

    inline NoiseProfile computeNoiseProfile (const juce::AudioBuffer<float>& noise, int fftSize = 2048)
    {
        NoiseProfile prof;
        if (fftSize < 2 || fftSize > 65536 || (fftSize & (fftSize - 1)) != 0
            || noise.getNumChannels() == 0 || noise.getNumSamples() < fftSize)
            return prof;
        prof.fftSize = fftSize;
        prof.mag.assign ((size_t) (fftSize / 2 + 1), 0.0f);

        const int n = noise.getNumSamples();
        const auto win = fftdetail::hann (fftSize);
        const int hop  = fftSize / 2;

        std::vector<float> re ((size_t) fftSize), im ((size_t) fftSize);
        int frames = 0;
        // Average magnitudes, not signed waveforms: wide/anti-phase stereo
        // noise must not cancel out before its spectrum is learned.
        for (int channel = 0; channel < noise.getNumChannels(); ++channel)
            for (int pos = 0; pos + fftSize <= n; pos += hop)
            {
                for (int i = 0; i < fftSize; ++i)
                {
                    re[(size_t) i] = noise.getSample (channel, pos + i) * win[(size_t) i];
                    im[(size_t) i] = 0.0f;
                }
                fftdetail::fft (re, im, false);
                for (int k = 0; k <= fftSize / 2; ++k)
                    prof.mag[(size_t) k] += std::sqrt (re[(size_t) k] * re[(size_t) k] + im[(size_t) k] * im[(size_t) k]);
                ++frames;
            }
        if (frames > 0)
            for (auto& m : prof.mag) m /= (float) frames;
        return prof;
    }

    // amount ~0..2 (1 = subtract the learned noise; >1 over-subtracts). floorGain
    // is the residual kept per bin (avoids "musical noise" and phase inversion).
    inline juce::AudioBuffer<float> noiseReduce (const juce::AudioBuffer<float>& in,
                                                 const NoiseProfile& prof,
                                                 float amount, float floorGain = 0.05f)
    {
        const int ch = juce::jmax (1, in.getNumChannels());
        const int n  = in.getNumSamples();
        const int fftSize = prof.fftSize;

        if (fftSize < 2 || fftSize > 65536 || (fftSize & (fftSize - 1)) != 0
            || n < fftSize || prof.mag.size() != (size_t) (fftSize / 2 + 1)
            || ! std::isfinite (amount) || ! std::isfinite (floorGain)
            || ! std::all_of (prof.mag.begin(), prof.mag.end(), [] (float m)
                { return std::isfinite (m) && m >= 0.0f; }))
            return in;

        juce::AudioBuffer<float> out (ch, juce::jmax (1, n));
        out.clear();

        const auto win = fftdetail::hann (fftSize);
        const int hop  = fftSize / 2;

        // Zero-pad by a full window front and back so every REAL sample sits in
        // fully-overlapped frames — otherwise the first/last partial windows have
        // a near-zero overlap-norm and dividing by it blows the edges up.
        const int pad = fftSize;
        const int N   = n + 2 * pad;

        std::vector<float> norm ((size_t) N, 0.0f);
        for (int pos = 0; pos + fftSize <= N; pos += hop)
            for (int i = 0; i < fftSize; ++i) norm[(size_t) (pos + i)] += win[(size_t) i] * win[(size_t) i];

        std::vector<float> re ((size_t) fftSize), im ((size_t) fftSize);
        std::vector<float> xin ((size_t) N), acc ((size_t) N);
        for (int c = 0; c < in.getNumChannels(); ++c)
        {
            const float* d = in.getReadPointer (c);
            float* o = out.getWritePointer (c);

            std::fill (xin.begin(), xin.end(), 0.0f);
            std::fill (acc.begin(), acc.end(), 0.0f);
            for (int i = 0; i < n; ++i) xin[(size_t) (pad + i)] = d[i];

            for (int pos = 0; pos + fftSize <= N; pos += hop)
            {
                for (int i = 0; i < fftSize; ++i) { re[(size_t) i] = xin[(size_t) (pos + i)] * win[(size_t) i]; im[(size_t) i] = 0.0f; }
                fftdetail::fft (re, im, false);

                for (int k = 0; k <= fftSize / 2; ++k)
                {
                    const float mag  = std::sqrt (re[(size_t) k] * re[(size_t) k] + im[(size_t) k] * im[(size_t) k]);
                    const float keep = juce::jmax (mag - amount * prof.mag[(size_t) k], floorGain * mag);
                    const float g    = mag > 1.0e-9f ? keep / mag : 0.0f;
                    re[(size_t) k] *= g; im[(size_t) k] *= g;
                    if (k > 0 && k < fftSize / 2)   // keep conjugate symmetry → real output
                    {
                        re[(size_t) (fftSize - k)] =  re[(size_t) k];
                        im[(size_t) (fftSize - k)] = -im[(size_t) k];
                    }
                }
                fftdetail::fft (re, im, true);

                for (int i = 0; i < fftSize; ++i) acc[(size_t) (pos + i)] += re[(size_t) i] * win[(size_t) i];
            }

            for (int i = 0; i < n; ++i)
            {
                const float nm = norm[(size_t) (pad + i)];
                o[i] = nm > 1.0e-6f ? acc[(size_t) (pad + i)] / nm : d[i];
            }
        }
        return out;
    }
}
