#pragma once

#include "WavetableOsc.h"
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <memory>

namespace dishsoap::dsp
{
    enum class WavetableImportMode
    {
        autoDetect = 0,
        singleCycle,
        frameStrip
    };

    struct ImportedWavetable
    {
        Wavetable table;
        // Eight normalized source cycles are retained so project state embeds
        // only 64 KiB of floats (or a compact 16-bit WAV), not all ten mips.
        juce::AudioBuffer<float> normalizedFrames;
        int sourceFrameCount = 0;
        int sourceFrameLength = 0;
        WavetableImportMode mode = WavetableImportMode::autoDetect;

        bool valid() const noexcept
        {
            return normalizedFrames.getNumChannels() == 1
                && normalizedFrames.getNumSamples() == Wavetable::numFrames * Wavetable::frameLen
                && (int) table.mips.size() == Wavetable::numMips;
        }
    };

    namespace userwt
    {
        inline float monoSample (const juce::AudioBuffer<float>& source, int sample) noexcept
        {
            float value = 0.0f;
            const int channels = source.getNumChannels();
            for (int channel = 0; channel < channels; ++channel)
                value += source.getSample (channel, sample);
            return channels > 0 ? value / (float) channels : 0.0f;
        }

        inline float cubicSample (const juce::AudioBuffer<float>& source,
                                  double position, int start, int length) noexcept
        {
            const int centre = (int) std::floor (position);
            const float t = (float) (position - std::floor (position));
            auto at = [&] (int index)
            {
                return monoSample (source,
                    start + juce::jlimit (0, length - 1, index));
            };
            const float ym1 = at (centre - 1), y0 = at (centre);
            const float y1 = at (centre + 1), y2 = at (centre + 2);
            const float c1 = 0.5f * (y1 - ym1);
            const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
            const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
            return ((c3 * t + c2) * t + c1) * t + y0;
        }

        inline void readCycle (const juce::AudioBuffer<float>& source,
                               int start, int length,
                               std::array<float, Wavetable::frameLen>& destination) noexcept
        {
            if (length <= 1)
            {
                destination.fill (0.0f);
                return;
            }

            for (int sample = 0; sample < Wavetable::frameLen; ++sample)
            {
                const double position = (double) sample * (double) length
                                      / (double) Wavetable::frameLen;
                destination[(size_t) sample] = cubicSample (source, position, start, length);
            }
        }

        inline void conditionCycle (std::array<float, Wavetable::frameLen>& cycle) noexcept
        {
            double mean = 0.0;
            for (float value : cycle) mean += value;
            mean /= (double) cycle.size();
            for (float& value : cycle) value -= (float) mean;

            // Remove the endpoint step with the smallest possible broadband
            // correction: a straight ramp from the first sample to the last.
            const float seam = cycle.back() - cycle.front();
            for (int sample = 0; sample < Wavetable::frameLen; ++sample)
                cycle[(size_t) sample] -= seam * (float) sample
                                       / (float) (Wavetable::frameLen - 1);

            float peak = 1.0e-9f;
            for (float value : cycle) peak = juce::jmax (peak, std::abs (value));
            const float gain = 0.98f / peak;
            for (float& value : cycle) value *= gain;
        }

        inline int detectFrameLength (int sampleCount) noexcept
        {
            constexpr int candidates[] = { 2048, 1024, 4096, 512, 256, 128 };
            // Prefer a standard size that exposes a full eight-frame morph.
            // Without this pass, a compact 8 x 256 strip also looks like a
            // two-frame 1024 strip and loses most of its motion.
            for (int candidate : candidates)
                if (sampleCount % candidate == 0
                    && sampleCount / candidate >= Wavetable::numFrames)
                    return candidate;
            for (int candidate : candidates)
                if (sampleCount % candidate == 0 && sampleCount / candidate >= 2)
                    return candidate;
            return juce::jmax (2, sampleCount / Wavetable::numFrames);
        }

        inline Wavetable buildMipmappedTable (
            const juce::String& name,
            const juce::AudioBuffer<float>& normalizedFrames)
        {
            std::array<std::vector<float>, Wavetable::numFrames> amplitudes;
            std::array<std::vector<float>, Wavetable::numFrames> phases;
            juce::dsp::FFT fft (11); // 2^11 = 2048

            for (int frame = 0; frame < Wavetable::numFrames; ++frame)
            {
                std::array<float, Wavetable::frameLen * 2> fftData {};
                const auto* source = normalizedFrames.getReadPointer (
                    0, frame * Wavetable::frameLen);
                std::copy (source, source + Wavetable::frameLen, fftData.begin());
                fft.performRealOnlyForwardTransform (fftData.data());

                auto& amps = amplitudes[(size_t) frame];
                auto& phase = phases[(size_t) frame];
                amps.resize (Wavetable::maxHarm);
                phase.resize (Wavetable::maxHarm);
                for (int harmonic = 1; harmonic <= Wavetable::maxHarm; ++harmonic)
                {
                    const float real = fftData[(size_t) (harmonic * 2)];
                    const float imag = fftData[(size_t) (harmonic * 2 + 1)];
                    amps[(size_t) (harmonic - 1)] = std::sqrt (real * real + imag * imag);
                    phase[(size_t) (harmonic - 1)] = std::atan2 (imag, real)
                        + juce::MathConstants<float>::halfPi;
                }
            }
            return Wavetable::build (name, amplitudes, &phases);
        }
    }

    inline std::shared_ptr<ImportedWavetable> importWavetable (
        const juce::AudioBuffer<float>& source, juce::String name,
        WavetableImportMode requestedMode = WavetableImportMode::autoDetect)
    {
        const int sampleCount = source.getNumSamples();
        if (source.getNumChannels() <= 0 || sampleCount < 32)
            return {};

        auto result = std::make_shared<ImportedWavetable>();
        result->mode = requestedMode;
        result->normalizedFrames.setSize (1, Wavetable::numFrames * Wavetable::frameLen);

        const bool singleCycle = requestedMode == WavetableImportMode::singleCycle
            || (requestedMode == WavetableImportMode::autoDetect && sampleCount <= 4096);
        const int sourceFrameLength = singleCycle ? sampleCount
                                                   : userwt::detectFrameLength (sampleCount);
        const int sourceFrameCount = singleCycle ? 1
            : juce::jmax (1, sampleCount / sourceFrameLength);
        result->sourceFrameLength = sourceFrameLength;
        result->sourceFrameCount = sourceFrameCount;

        for (int frame = 0; frame < Wavetable::numFrames; ++frame)
        {
            std::array<float, Wavetable::frameLen> cycle {}, nextCycle {};
            if (singleCycle)
            {
                userwt::readCycle (source, 0, sampleCount, cycle);
            }
            else
            {
                const double sourceFrame = (double) frame * (double) (sourceFrameCount - 1)
                                         / (double) (Wavetable::numFrames - 1);
                const int first = juce::jlimit (0, sourceFrameCount - 1,
                                                (int) std::floor (sourceFrame));
                const int second = juce::jmin (sourceFrameCount - 1, first + 1);
                const float blend = (float) (sourceFrame - (double) first);
                userwt::readCycle (source, first * sourceFrameLength,
                                   sourceFrameLength, cycle);
                if (second != first)
                {
                    userwt::readCycle (source, second * sourceFrameLength,
                                       sourceFrameLength, nextCycle);
                    for (int sample = 0; sample < Wavetable::frameLen; ++sample)
                        cycle[(size_t) sample] += (nextCycle[(size_t) sample]
                            - cycle[(size_t) sample]) * blend;
                }
            }

            userwt::conditionCycle (cycle);
            std::copy (cycle.begin(), cycle.end(),
                result->normalizedFrames.getWritePointer (0, frame * Wavetable::frameLen));
        }

        name = name.trim().substring (0, 48);
        if (name.isEmpty()) name = "User Table";
        result->table = userwt::buildMipmappedTable (name, result->normalizedFrames);
        return result->valid() ? result : std::shared_ptr<ImportedWavetable> {};
    }
}
