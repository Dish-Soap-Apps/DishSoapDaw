#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>
#include "TruePeak.h"

namespace dishsoap
{
    enum class NormalizeMode
    {
        off = 0,
        truePeak = 1,
        lufs = 2
    };

    namespace loudness_detail
    {
        constexpr double pi = 3.14159265358979323846;

        // Direct-form-I biquad in double precision for long loudness sums.
        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;

            double process (double x) noexcept
            {
                const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
                x2 = x1; x1 = x;
                y2 = y1; y1 = y;
                return y;
            }
        };

        // ITU-R BS.1770 K-weighting at any sample rate: the published 48 kHz
        // stages re-derived from their analogue prototypes (+4 dB high shelf
        // @ ~1.68 kHz followed by the RLB high-pass @ ~38 Hz).
        inline std::array<Biquad, 2> kWeighting (double sampleRate)
        {
            std::array<Biquad, 2> stages;
            {
                const double f0 = 1681.974450955533, gainDb = 3.999843853973347,
                             q = 0.7071752369554196;
                const double k = std::tan (pi * f0 / sampleRate);
                const double vh = std::pow (10.0, gainDb / 20.0);
                const double vb = std::pow (vh, 0.4996667741545416);
                const double a0 = 1.0 + k / q + k * k;
                auto& s = stages[0];
                s.b0 = (vh + vb * k / q + k * k) / a0;
                s.b1 = 2.0 * (k * k - vh) / a0;
                s.b2 = (vh - vb * k / q + k * k) / a0;
                s.a1 = 2.0 * (k * k - 1.0) / a0;
                s.a2 = (1.0 - k / q + k * k) / a0;
            }
            {
                const double f0 = 38.13547087602444, q = 0.5003270373238773;
                const double k = std::tan (pi * f0 / sampleRate);
                const double a0 = 1.0 + k / q + k * k;
                auto& s = stages[1];
                s.b0 = 1.0; s.b1 = -2.0; s.b2 = 1.0;
                s.a1 = 2.0 * (k * k - 1.0) / a0;
                s.a2 = (1.0 - k / q + k * k) / a0;
            }
            return stages;
        }

        inline double energyToLufs (double energy) noexcept
        {
            return energy > 0.0 ? -0.691 + 10.0 * std::log10 (energy)
                                : -std::numeric_limits<double>::infinity();
        }
    }

    // ITU-R BS.1770 integrated loudness (LUFS), with optional 3-second maximum
    // short-term loudness. Kept header-only and free of engine headers so both
    // offline export normalization and agent mix analysis share one implementation.
    inline double integratedLoudnessDb (const juce::AudioBuffer<float>& audio,
                                        double sampleRate,
                                        double* maxShortTermLufs = nullptr)
    {
        const double negInf = -std::numeric_limits<double>::infinity();
        if (maxShortTermLufs != nullptr) *maxShortTermLufs = negInf;

        const int channels = juce::jmin (2, audio.getNumChannels());
        const int subBlock = (int) std::lround (sampleRate * 0.1);   // 100 ms
        if (channels <= 0 || subBlock <= 0 || sampleRate <= 0.0)
            return negInf;
        const int subBlocks = audio.getNumSamples() / subBlock;

        // Energy of each 100 ms sub-block, summed over channels (G = 1 for L/R).
        std::vector<double> energy ((size_t) subBlocks, 0.0);
        for (int ch = 0; ch < channels; ++ch)
        {
            auto filters = loudness_detail::kWeighting (sampleRate);
            const float* data = audio.getReadPointer (ch);
            for (int b = 0; b < subBlocks; ++b)
            {
                double sum = 0.0;
                for (int i = b * subBlock, end = i + subBlock; i < end; ++i)
                {
                    const double y = filters[1].process (filters[0].process (data[i]));
                    sum += y * y;
                }
                energy[(size_t) b] += sum / subBlock;
            }
        }

        auto windowEnergy = [&energy] (int first, int count)
        {
            double sum = 0.0;
            for (int i = first; i < first + count; ++i)
                sum += energy[(size_t) i];
            return sum / count;
        };

        if (maxShortTermLufs != nullptr)
        {
            double loudest = 0.0;
            for (int first = 0; first + 30 <= subBlocks; ++first)
                loudest = std::max (loudest, windowEnergy (first, 30));
            *maxShortTermLufs = loudness_detail::energyToLufs (loudest);
        }

        // 400 ms gating blocks, one every 100 ms.
        std::vector<double> blocks;
        for (int first = 0; first + 4 <= subBlocks; ++first)
            blocks.push_back (windowEnergy (first, 4));

        const double absoluteGate = std::pow (10.0, (-70.0 + 0.691) / 10.0);
        double sum = 0.0;
        int count = 0;
        for (double z : blocks)
            if (z > absoluteGate) { sum += z; ++count; }
        if (count == 0)
            return negInf;

        const double relativeGate = std::pow (
            10.0, (loudness_detail::energyToLufs (sum / count) - 10.0 + 0.691) / 10.0);
        double gatedSum = 0.0;
        int gatedCount = 0;
        for (double z : blocks)
            if (z > absoluteGate && z > relativeGate) { gatedSum += z; ++gatedCount; }
        return gatedCount > 0 ? loudness_detail::energyToLufs (gatedSum / gatedCount) : negInf;
    }

    // Applies delivery normalization in-place:
    //   - truePeak: scales the mix so its 4x true peak lands at truePeakCeilingDb (default -1 dBTP).
    //   - lufs: scales the mix toward targetLufs (BS.1770 integrated), clamped so the
    //           resulting 4x true peak never exceeds truePeakCeilingDb (and boost <= +36 dB).
    // Returns the applied gain in dB (0.0 if off or if audio is silent).
    inline double applyDeliveryNormalization (juce::AudioBuffer<float>& buffer,
                                              double sampleRate,
                                              NormalizeMode mode,
                                              double targetLufs = -14.0,
                                              double truePeakCeilingDb = -1.0)
    {
        if (mode == NormalizeMode::off || buffer.getNumSamples() <= 0 || buffer.getNumChannels() <= 0)
            return 0.0;

        const double ceiling = juce::jlimit (-6.0, 0.0, truePeakCeilingDb);
        const double currentTpDb = truePeakDb (buffer);
        if (! std::isfinite (currentTpDb) || currentTpDb <= -80.0)
            return 0.0;

        double gainDb = 0.0;
        if (mode == NormalizeMode::truePeak)
        {
            gainDb = ceiling - currentTpDb;
        }
        else if (mode == NormalizeMode::lufs)
        {
            const double currentLufs = integratedLoudnessDb (buffer, sampleRate);
            if (! std::isfinite (currentLufs))
                return 0.0;
            const double target = juce::jlimit (-36.0, -5.0, targetLufs);
            gainDb = juce::jmin (target - currentLufs, 36.0);
            if (currentTpDb + gainDb > ceiling)
                gainDb = ceiling - currentTpDb;
        }

        if (std::abs (gainDb) > 1.0e-4)
            buffer.applyGain (juce::Decibels::decibelsToGain (static_cast<float> (gainDb)));
        return gainDb;
    }
}
