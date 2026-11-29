#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <cmath>
#include "dsp/Resampler.h"

namespace dishsoap
{
    // True-peak (dBTP): the peak of the RECONSTRUCTED signal, which can exceed the
    // sample peak between samples. Estimated by 4x windowed-sinc oversampling — so
    // a mix that reads "0 dBFS" but inter-sample-clips is caught. Offline only.
    //
    // Kept free of the engine headers so offline analysis (exports, agent mix
    // analysis, tests) can share one definition.
    inline double truePeakDb (const juce::AudioBuffer<float>& buffer)
    {
        static const dsp::SincInterpolator interp;
        constexpr int os = 4;
        float peak = 0.0f;
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const float* d = buffer.getReadPointer (ch);
            const int    n = buffer.getNumSamples();
            for (int i = 0; i < n; ++i)
            {
                peak = juce::jmax (peak, std::abs (d[i]));        // the sample itself
                for (int s = 1; s < os; ++s)                      // + 3 points between
                    peak = juce::jmax (peak, std::abs (interp.read (d, n, (double) i + (double) s / os)));
            }
        }
        return juce::Decibels::gainToDecibels (peak);
    }
}
