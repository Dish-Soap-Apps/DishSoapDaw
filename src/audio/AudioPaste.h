#pragma once

#include "core/AudioEditOps.h"
#include "dsp/SampleRateConversion.h"

namespace dishsoap::audio_paste
{
    inline bool valid (const juce::AudioBuffer<float>& destination,
                       const juce::AudioBuffer<float>& clipboard, double fromRate, double toRate)
    {
        if (! dsp::BandlimitedResampler::validRate (fromRate)
            || ! dsp::BandlimitedResampler::validRate (toRate)
            || clipboard.getNumSamples() <= 0 || clipboard.getNumChannels() <= 0
            || clipboard.getNumChannels() > 64 || destination.getNumChannels() > 64)
            return false;
        const double convertedFrames = std::ceil (clipboard.getNumSamples() / (fromRate / toRate));
        const double frames = destination.getNumSamples() + convertedFrames;
        const int channels = destination.getNumSamples() > 0 ? destination.getNumChannels()
                                                             : clipboard.getNumChannels();
        return channels > 0 && frames * channels <= 100000000.0
            && (double) clipboard.getNumSamples() * clipboard.getNumChannels() <= 100000000.0
            && convertedFrames * clipboard.getNumChannels() <= 100000000.0;
    }

    inline juce::AudioBuffer<float> insert (const juce::AudioBuffer<float>& destination,
        const juce::AudioBuffer<float>& clipboard, int at, double fromRate, double toRate)
    {
        if (! valid (destination, clipboard, fromRate, toRate)) return {};
        auto converted = dsp::convertSampleRate (clipboard, fromRate, toRate);
        if (converted.getNumSamples() <= 0) return {};
        if (destination.getNumSamples() == 0) return converted;
        if (destination.getNumChannels() == 1 && converted.getNumChannels() > 1)
        {
            // Retain the destination layout without silently discarding right
            // channel content. Mono clips pasted into stereo are duplicated by insertAt.
            juce::AudioBuffer<float> mono (1, converted.getNumSamples());
            mono.clear();
            const float gain = 1.0f / (float) converted.getNumChannels();
            for (int ch = 0; ch < converted.getNumChannels(); ++ch)
                mono.addFrom (0, 0, converted, ch, 0, converted.getNumSamples(), gain);
            converted = std::move (mono);
        }
        return audioedit::insertAt (destination, converted, at);
    }
}
