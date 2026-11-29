#include "ToneEngine.h"

namespace dishsoap
{
    void ToneEngine::prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        phase = 0.0;

        // Ramp gain over ~20 ms so enabling/disabling the tone or moving the
        // fader never produces a click.
        gain.reset (sampleRate, 0.02);
        gain.setCurrentAndTargetValue (0.0f);
    }

    void ToneEngine::process (juce::AudioBuffer<float>& buffer, float monitorGain)
    {
        const auto numSamples  = buffer.getNumSamples();
        const auto numChannels = buffer.getNumChannels();

        // Target level: the set gain when on, silence when off. Reading atomics
        // (not locking) is what keeps this real-time safe.
        const bool  on        = enabled.load();
        const float linear    = on ? juce::Decibels::decibelsToGain (targetGainDb.load())
                                        * juce::jmax (0.0f, monitorGain)
                                    : 0.0f;
        gain.setTargetValue (linear);

        const double freq      = (double) frequencyHz.load();
        const double increment = freq * juce::MathConstants<double>::twoPi / sampleRate;

        // If fully off and the ramp has settled, skip the maths. (The tone ADDS
        // into the buffer — playback already rendered into it before us.)
        if (! on && gain.getCurrentValue() <= 0.0f)
            return;

        for (int i = 0; i < numSamples; ++i)
        {
            const float g      = gain.getNextValue();
            const float sample = (float) std::sin (phase) * g;

            for (int ch = 0; ch < numChannels; ++ch)
                buffer.addSample (ch, i, sample);

            phase += increment;
            if (phase >= juce::MathConstants<double>::twoPi)
                phase -= juce::MathConstants<double>::twoPi;
        }
    }
}
