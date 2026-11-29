#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "../model/Automation.h"
#include "core/AudioEditOps.h"
#include "dsp/FadeCurve.h"
#include <cmath>
#include <utility>
#include <vector>

namespace dishsoap::cliprender
{
    // Apply the same clip-level stage as PlaybackEngine, then return exactly
    // [fromSeconds, toSeconds). Track inserts/fader/routing are intentionally
    // outside this helper: its output is safe to place back on the same track.
    inline juce::AudioBuffer<float> applyAndExtract (
        juce::AudioBuffer<float> rendered, double sampleRate,
        double fromSeconds, double toSeconds, float staticGain,
        double fadeInSeconds, double fadeOutSeconds, int fadeCurve,
        double clipLengthSeconds,
        const std::vector<automation::Point>& gainAuto,
        const std::vector<automation::Point>& panAuto)
    {
        if (rendered.getNumSamples() <= 0 || rendered.getNumChannels() <= 0
            || sampleRate <= 0.0 || toSeconds <= fromSeconds)
            return {};

        if (! panAuto.empty() && rendered.getNumChannels() == 1)
        {
            juce::AudioBuffer<float> stereo (2, rendered.getNumSamples());
            stereo.copyFrom (0, 0, rendered, 0, 0, rendered.getNumSamples());
            stereo.copyFrom (1, 0, rendered, 0, 0, rendered.getNumSamples());
            rendered = std::move (stereo);
        }

        for (int sample = 0; sample < rendered.getNumSamples(); ++sample)
        {
            const double local = (double) sample / sampleRate;
            float envelope = 1.0f;
            if (fadeInSeconds > 0.0 && local < fadeInSeconds)
                envelope *= dsp::fadeGain (
                    (float) (local / fadeInSeconds), fadeCurve);
            const double tailStart = clipLengthSeconds - fadeOutSeconds;
            if (fadeOutSeconds > 0.0 && local > tailStart)
                envelope *= dsp::fadeGain (
                    (float) (1.0 - (local - tailStart) / fadeOutSeconds), fadeCurve);

            const float gain = gainAuto.empty()
                ? staticGain
                : juce::Decibels::decibelsToGain (
                    automation::evaluate (gainAuto, local));
            float left = 1.0f, right = 1.0f;
            if (! panAuto.empty())
            {
                const float pan = juce::jlimit (
                    -1.0f, 1.0f, automation::evaluate (panAuto, local));
                left = pan <= 0.0f ? 1.0f : 1.0f - pan;
                right = pan >= 0.0f ? 1.0f : 1.0f + pan;
            }

            for (int channel = 0; channel < rendered.getNumChannels(); ++channel)
                rendered.setSample (
                    channel, sample,
                    rendered.getSample (channel, sample) * gain * envelope
                    * (channel == 0 ? left : channel == 1 ? right : 1.0f));
        }

        const int first = juce::jlimit (
            0, rendered.getNumSamples(),
            (int) std::llround (fromSeconds * sampleRate));
        const int last = juce::jlimit (
            first, rendered.getNumSamples(),
            (int) std::llround (toSeconds * sampleRate));
        return last > first ? audioedit::extract (rendered, first, last - first)
                            : juce::AudioBuffer<float>();
    }
}
