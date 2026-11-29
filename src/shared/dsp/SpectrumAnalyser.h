#pragma once

#include <juce_dsp/juce_dsp.h>

namespace dishsoap::dsp
{
    // A small real-time spectrum analyser shared by the EQ's spectrum overlay
    // and the Spectrogram plugin. The audio thread feeds samples into a fixed
    // FIFO (no allocation/locks); when a frame fills, it's handed to the message
    // thread via a single atomic flag, which windows + FFTs it and exposes
    // normalised magnitude bins. The `ready` flag gates access so the two
    // threads never touch `fftData` at once.
    class SpectrumAnalyser
    {
    public:
        static constexpr int fftOrder = 11;
        static constexpr int fftSize  = 1 << fftOrder;   // 2048
        static constexpr int numBins  = fftSize / 2;

        SpectrumAnalyser()
            : fft (fftOrder),
              window ((size_t) fftSize, juce::dsp::WindowingFunction<float>::hann)
        {}

        // ── AUDIO THREAD ──────────────────────────────────────────────────────
        void pushSample (float s) noexcept
        {
            if (fifoIndex == fftSize)
            {
                if (! ready.load (std::memory_order_acquire))
                {
                    std::memcpy (fftData, fifo, sizeof (fifo));
                    std::memset (fftData + fftSize, 0, sizeof (float) * fftSize);
                    ready.store (true, std::memory_order_release);
                }
                fifoIndex = 0;
            }
            fifo[fifoIndex++] = s;
        }

        void pushBlock (const juce::AudioBuffer<float>& buf) noexcept
        {
            const int n  = buf.getNumSamples();
            const int ch = juce::jmax (1, buf.getNumChannels());
            for (int i = 0; i < n; ++i)
            {
                float s = 0.0f;
                for (int c = 0; c < buf.getNumChannels(); ++c)
                    s += buf.getSample (c, i);
                pushSample (s / (float) ch);
            }
        }

        // ── MESSAGE THREAD ────────────────────────────────────────────────────
        // Returns true if a new frame was analysed into the magnitude bins.
        bool update() noexcept
        {
            if (! ready.load (std::memory_order_acquire))
                return false;

            window.multiplyWithWindowingTable (fftData, (size_t) fftSize);
            fft.performFrequencyOnlyForwardTransform (fftData);

            for (int i = 0; i < numBins; ++i)
            {
                const float db   = juce::Decibels::gainToDecibels (fftData[i] / (float) fftSize, -100.0f);
                const float norm = juce::jlimit (0.0f, 1.0f, (db + 100.0f) / 100.0f);   // -100..0 dB → 0..1
                mags[i] = mags[i] * 0.55f + norm * 0.45f;                                // light smoothing
            }

            ready.store (false, std::memory_order_release);
            return true;
        }

        float magnitudeAt (int bin) const noexcept { return mags[(size_t) bin]; }

        // Magnitude (0..1) at an arbitrary frequency, linearly interpolated.
        float magnitudeForFreq (double freqHz, double sr) const noexcept
        {
            const double bin = freqHz * fftSize / sr;
            const int i = (int) bin;
            if (i < 0 || i >= numBins - 1)
                return 0.0f;
            const float frac = (float) (bin - i);
            return mags[(size_t) i] * (1.0f - frac) + mags[(size_t) (i + 1)] * frac;
        }

    private:
        juce::dsp::FFT fft;
        juce::dsp::WindowingFunction<float> window;

        float fifo[fftSize] {};
        float fftData[2 * fftSize] {};
        int   fifoIndex = 0;
        std::atomic<bool> ready { false };
        float mags[numBins] {};
    };
}
