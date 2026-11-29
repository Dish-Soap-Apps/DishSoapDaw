#pragma once
#include "NoiseReduce.h"
#include "../core/AudioEditOps.h"

namespace dishsoap::audioedit
{
    // One offline operation shared by both editor menus. Invalid selections
    // never change scope or create an all-zero learned profile.
    struct NoiseReductionOperation
    {
        int mode = 0; // 0: auto/whole, 1: learn selection/whole, 2: auto/selection only
        float amount = 1.3f;
        double selectionStart = 0.0, selectionEnd = 0.0;
        static constexpr int fftSize = 2048;

        juce::Range<int> selection (int total) const
        {
            if (total < 0 || ! std::isfinite (selectionStart) || ! std::isfinite (selectionEnd)
                || selectionStart < 0.0 || selectionEnd > 1.0 || selectionEnd < selectionStart)
                return {};
            return { (int) std::llround (selectionStart * total),
                     (int) std::llround (selectionEnd * total) };
        }

        juce::String error (int total, double rate) const
        {
            if (mode < 0 || mode > 2 || ! std::isfinite (amount) || amount < 0.0f
                || ! std::isfinite (rate) || rate <= 0.0)
                return "Invalid noise reduction settings; audio was unchanged.";
            if (total < fftSize)
                return "Noise reduction needs at least 2048 audio samples; audio was unchanged.";
            if (mode != 0 && selection (total).getLength() < fftSize)
                return "Select at least 2048 samples for noise reduction (about "
                    + juce::String (1000.0 * fftSize / rate, 1) + " ms); audio was unchanged.";
            return {};
        }

        juce::AudioBuffer<float> operator() (juce::AudioBuffer<float> buffer, double rate) const
        {
            const int total = buffer.getNumSamples();
            if (error (total, rate).isNotEmpty() || buffer.getNumChannels() == 0) return buffer;
            const auto range = selection (total);
            const int noiseLength = juce::jmin (total, (int) juce::jlimit (
                (double) fftSize, (double) total, rate * 0.5));
            const int noiseStart = mode == 1 ? range.getStart()
                : findQuietestRegion (buffer, noiseLength);
            const auto profile = computeNoiseProfile (extract (
                buffer, noiseStart, mode == 1 ? range.getLength() : noiseLength), fftSize);
            if (mode != 2) return noiseReduce (buffer, profile, amount);
            const auto cleaned = noiseReduce (
                extract (buffer, range.getStart(), range.getLength()), profile, amount);
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.copyFrom (ch, range.getStart(), cleaned, ch, 0, range.getLength());
            return buffer;
        }
    };
}
