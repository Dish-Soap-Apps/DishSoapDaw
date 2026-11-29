#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>

namespace dishsoap::dsp
{
    // Single message-thread producer, audio-thread consumer. Buffers are built
    // off-thread, then moved into JUCE's wait-free IR loader at a process boundary.
    // No UI call is interleaved with Convolution::process/prepare. Consumed slots
    // own empty buffers, and any old allocation is reclaimed by the producer.
    class ImpulseResponseMailbox
    {
    public:
        bool submit (juce::AudioBuffer<float>&& samples, double rate,
                     juce::dsp::Convolution::Trim trim = juce::dsp::Convolution::Trim::no,
                     juce::dsp::Convolution::Normalise normalise = juce::dsp::Convolution::Normalise::no)
        {
            const auto write = fifo.write (1);
            if (write.blockSize1 == 0) return false;
            auto& entry = entries[(size_t) write.startIndex1];
            entry.samples = std::move (samples);
            entry.rate = rate;
            entry.trim = trim;
            entry.normalise = normalise;
            return true;
        }

        void consume (juce::dsp::Convolution& convolution)
        {
            const auto read = fifo.read (fifo.getNumReady());
            auto load = [&] (int start, int size)
            {
                for (int index = start; index < start + size; ++index)
                {
                    auto& entry = entries[(size_t) index];
                    convolution.loadImpulseResponse (std::move (entry.samples), entry.rate,
                        juce::dsp::Convolution::Stereo::yes, entry.trim, entry.normalise);
                }
            };
            load (read.startIndex1, read.blockSize1);
            load (read.startIndex2, read.blockSize2);
        }

    private:
        struct Entry
        {
            juce::AudioBuffer<float> samples;
            double rate = 48000.0;
            juce::dsp::Convolution::Trim trim = juce::dsp::Convolution::Trim::no;
            juce::dsp::Convolution::Normalise normalise = juce::dsp::Convolution::Normalise::no;
        };
        std::array<Entry, 8> entries;
        juce::AbstractFifo fifo { (int) entries.size() };
    };
}
