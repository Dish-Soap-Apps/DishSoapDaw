#pragma once

#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>
#include "dsp/SpectrumAnalyser.h"

namespace dishsoap
{
    struct OfflineSpectrogram
    {
        int width = 0, height = 0;
        double viewStart = 0.0, viewEnd = 1.0;
        double minFrequency = 20.0, maxFrequency = 20000.0;
        std::vector<float> levels;
        bool cancelled = false;

        bool isValid() const noexcept
        {
            return width > 0 && height > 0
                && levels.size() == (size_t) width * (size_t) height;
        }

        float levelAt (int x, int y) const noexcept
        {
            if (! juce::isPositiveAndBelow (x, width)
                || ! juce::isPositiveAndBelow (y, height))
                return 0.0f;
            return levels[(size_t) y * (size_t) width + (size_t) x];
        }
    };

    inline double spectrogramFrequencyForRow (int row, int height,
                                               double minFrequency,
                                               double maxFrequency) noexcept
    {
        if (height <= 1 || minFrequency <= 0.0 || maxFrequency <= minFrequency)
            return minFrequency;
        const double t = juce::jlimit (0.0, 1.0, (double) row / (double) (height - 1));
        return maxFrequency * std::pow (minFrequency / maxFrequency, t);
    }

    // Static, non-destructive time/frequency analysis for the visible source
    // region. It deliberately shares the bundled SpectrumAnalyser's 2048-point
    // FFT contract, but samples columns from the file instead of an audio FIFO.
    inline OfflineSpectrogram renderOfflineSpectrogram (
        const juce::AudioBuffer<float>& buffer,
        double sampleRate,
        int width,
        int height,
        double viewStart,
        double viewEnd,
        const std::function<bool()>& shouldCancel = {})
    {
        OfflineSpectrogram result;
        result.width = juce::jlimit (1, 4096, width);
        result.height = juce::jlimit (1, 1024, height);
        result.viewStart = juce::jlimit (0.0, 1.0, viewStart);
        result.viewEnd = juce::jlimit (result.viewStart, 1.0, viewEnd);
        result.maxFrequency = juce::jmin (20000.0, sampleRate * 0.49);

        if (buffer.getNumSamples() <= 0 || buffer.getNumChannels() <= 0
            || sampleRate <= 0.0 || result.maxFrequency <= result.minFrequency)
            return result;

        result.levels.assign ((size_t) result.width * (size_t) result.height, 0.0f);
        constexpr int fftOrder = dsp::SpectrumAnalyser::fftOrder;
        constexpr int fftSize = dsp::SpectrumAnalyser::fftSize;
        constexpr int numBins = dsp::SpectrumAnalyser::numBins;
        juce::dsp::FFT fft (fftOrder);
        juce::dsp::WindowingFunction<float> window (
            (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann);
        std::vector<float> fftData ((size_t) fftSize * 2, 0.0f);
        const int samples = buffer.getNumSamples();
        const int channels = buffer.getNumChannels();

        for (int x = 0; x < result.width; ++x)
        {
            if (shouldCancel && shouldCancel())
            {
                result.cancelled = true;
                result.levels.clear();
                return result;
            }

            std::fill (fftData.begin(), fftData.end(), 0.0f);
            const double column = ((double) x + 0.5) / (double) result.width;
            const double sourceFraction = result.viewStart
                + column * (result.viewEnd - result.viewStart);
            const int centre = juce::roundToInt (sourceFraction * (double) (samples - 1));
            const int frameStart = centre - fftSize / 2;
            for (int i = 0; i < fftSize; ++i)
            {
                const int sourceIndex = frameStart + i;
                if (! juce::isPositiveAndBelow (sourceIndex, samples))
                    continue;
                float mono = 0.0f;
                for (int channel = 0; channel < channels; ++channel)
                    mono += buffer.getSample (channel, sourceIndex);
                fftData[(size_t) i] = mono / (float) channels;
            }

            window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
            fft.performFrequencyOnlyForwardTransform (fftData.data());
            for (int y = 0; y < result.height; ++y)
            {
                const double frequency = spectrogramFrequencyForRow (
                    y, result.height, result.minFrequency, result.maxFrequency);
                const double binPosition = frequency * (double) fftSize / sampleRate;
                const int bin = (int) binPosition;
                float magnitude = 0.0f;
                if (bin >= 0 && bin < numBins - 1)
                {
                    const float fraction = (float) (binPosition - (double) bin);
                    magnitude = fftData[(size_t) bin] * (1.0f - fraction)
                              + fftData[(size_t) (bin + 1)] * fraction;
                }
                const float db = juce::Decibels::gainToDecibels (
                    magnitude / (float) fftSize, -100.0f);
                result.levels[(size_t) y * (size_t) result.width + (size_t) x]
                    = juce::jlimit (0.0f, 1.0f, (db + 100.0f) / 90.0f);
            }
        }
        return result;
    }
}
