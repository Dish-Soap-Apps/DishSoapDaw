#pragma once

#include <juce_core/juce_core.h>
#include <cmath>

namespace dishsoap::dsp
{
    // Maps a frequency-selective detector level to a bounded EQ gain change.
    // Threshold is the start of the transition; after transitionDb of
    // overshoot the full bipolar range is applied. Smoothstep avoids a hard
    // derivative at either end, which keeps slow material from chattering.
    inline float dynamicEqGainDb (float levelDb, float thresholdDb,
                                  float rangeDb, float transitionDb = 12.0f) noexcept
    {
        if (std::abs (rangeDb) < 1.0e-5f)
            return 0.0f;
        const float t = juce::jlimit (0.0f, 1.0f,
            (levelDb - thresholdDb) / juce::jmax (0.1f, transitionDb));
        const float smooth = t * t * (3.0f - 2.0f * t);
        return rangeDb * smooth;
    }
}
