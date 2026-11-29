#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>

namespace dishsoap::dsp
{
    // Keep the host-bypass signal on the same timeline as the wet processor.
    // The dry history and wet engine both stay warm; toggling bypass only ramps
    // the final mix. All storage is allocated in prepare(), never in process().
    class LatencyMatchedBypass
    {
    public:
        void prepare (double rate, int blockSize, int latencySamples)
        {
            capacity = juce::jmax (1, blockSize);
            latency = juce::jmax (0, latencySamples);
            history.setSize (2, juce::jmax (1, latency));
            dry.setSize (2, capacity);
            history.clear();
            position = 0;
            firstBlock = true;
            wetMix.reset (rate, 0.005);
        }

        bool isPrepared() const noexcept { return capacity > 0; }

        template <typename WetProcessor>
        void process (juce::AudioBuffer<float>& buffer, bool bypassed, WetProcessor&& wet)
        {
            if (! isPrepared()) { wet (buffer); return; }
            if (firstBlock)
            {
                wetMix.setCurrentAndTargetValue (bypassed ? 0.0f : 1.0f);
                firstBlock = false;
            }
            wetMix.setTargetValue (bypassed ? 0.0f : 1.0f);
            const int channels = juce::jmin (2, buffer.getNumChannels());
            // The supported layouts have at most stereo main + stereo sidechain.
            jassert (buffer.getNumChannels() <= 4);
            if (buffer.getNumChannels() > 4) { wet (buffer); return; }
            for (int offset = 0; offset < buffer.getNumSamples(); offset += capacity)
            {
                const int count = juce::jmin (capacity, buffer.getNumSamples() - offset);
                std::array<float*, 4> pointers {};
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    pointers[(size_t) ch] = buffer.getWritePointer (ch, offset);
                juce::AudioBuffer<float> chunk (pointers.data(), buffer.getNumChannels(), count);
                for (int i = 0; i < count; ++i)
                {
                    for (int ch = 0; ch < channels; ++ch)
                    {
                        const float input = chunk.getSample (ch, i);
                        const float finiteInput = std::isfinite (input) ? input : 0.0f;
                        dry.setSample (ch, i, latency == 0 ? finiteInput : history.getSample (ch, position));
                        history.setSample (ch, position, finiteInput);
                    }
                    if (++position >= juce::jmax (1, latency)) position = 0;
                }
                wet (chunk);
                for (int i = 0; i < count; ++i)
                {
                    const float amount = wetMix.getNextValue();
                    for (int ch = 0; ch < channels; ++ch)
                    {
                        // Preserve the normal wet path bit-for-bit, and avoid
                        // 0 * NaN leaking through a fully bypassed effect.
                        if (amount == 0.0f) chunk.setSample (ch, i, dry.getSample (ch, i));
                        else if (amount < 1.0f)
                            chunk.setSample (ch, i, amount * chunk.getSample (ch, i)
                                                       + (1.0f - amount) * dry.getSample (ch, i));
                    }
                }
            }
        }

    private:
        juce::AudioBuffer<float> history, dry;
        juce::SmoothedValue<float> wetMix;
        int capacity = 0, latency = 0, position = 0;
        bool firstBlock = true;
    };
}
