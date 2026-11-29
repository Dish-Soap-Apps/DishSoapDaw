#include "AgentAnalysis.h"
#include "AgentProtocol.h"
#include "io/TruePeak.h"

#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace dishsoap::agent
{
    namespace
    {
        constexpr double pi = 3.14159265358979323846;

        // A direct-form-I biquad in double precision (loudness sums are long).
        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
            double x1 = 0, x2 = 0, y1 = 0, y2 = 0;

            double process (double x) noexcept
            {
                const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
                x2 = x1; x1 = x;
                y2 = y1; y1 = y;
                return y;
            }
        };

        // BS.1770 K-weighting at any sample rate: the published 48 kHz
        // stages re-derived from their analogue prototypes (high shelf
        // +4 dB @ ~1.68 kHz, then the RLB high-pass @ ~38 Hz).
        std::array<Biquad, 2> kWeighting (double sampleRate)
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

        double energyToLufs (double energy) noexcept
        {
            return energy > 0.0 ? -0.691 + 10.0 * std::log10 (energy)
                                : -std::numeric_limits<double>::infinity();
        }

        double toDb (double meanSquare) noexcept
        {
            return meanSquare > 1.0e-10 ? 10.0 * std::log10 (meanSquare) : -100.0;
        }
    }

    double integratedLoudness (const juce::AudioBuffer<float>& audio, double sampleRate,
                               double* maxShortTermLufs)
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
            auto filters = kWeighting (sampleRate);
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
            *maxShortTermLufs = energyToLufs (loudest);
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

        const double relativeGate = std::pow (10.0, (energyToLufs (sum / count) - 10.0 + 0.691) / 10.0);
        double gatedSum = 0.0;
        int gatedCount = 0;
        for (double z : blocks)
            if (z > absoluteGate && z > relativeGate) { gatedSum += z; ++gatedCount; }
        return gatedCount > 0 ? energyToLufs (gatedSum / gatedCount) : negInf;
    }

    MixAnalysis analyseMix (const juce::AudioBuffer<float>& audio, double sampleRate)
    {
        MixAnalysis result;
        const int channels = juce::jmin (2, audio.getNumChannels());
        const int length = audio.getNumSamples();
        if (channels <= 0 || length <= 0 || sampleRate <= 0.0)
            return result;

        result.integratedLufs = integratedLoudness (audio, sampleRate, &result.maxShortTermLufs);
        result.truePeakDb = truePeakDb (audio);

        // Sample peak, RMS and runs of samples beyond full scale. Overs less
        // than 2 ms apart are one region: a peak that flickers across full
        // scale sample by sample was counted many times and listed the same
        // start time over and over.
        double sumSquares = 0.0;
        float peak = 0.0f;
        const int mergeGap = std::max (1, (int) std::lround (0.002 * sampleRate));
        int lastOver = -mergeGap - 1;
        for (int i = 0; i < length; ++i)
        {
            bool over = false;
            for (int ch = 0; ch < channels; ++ch)
            {
                const float x = std::abs (audio.getSample (ch, i));
                peak = std::max (peak, x);
                sumSquares += (double) x * x;
                if (x > 1.0f)
                {
                    ++result.samplesOverFullScale;
                    over = true;
                }
            }
            if (over)
            {
                if (i - lastOver > mergeGap)
                {
                    ++result.overFullScaleRegions;
                    if (result.overFullScaleAtSeconds.size() < 10)
                        result.overFullScaleAtSeconds.push_back ((double) i / sampleRate);
                }
                lastOver = i;
            }
        }
        result.samplePeakDb = juce::Decibels::gainToDecibels ((double) peak);
        result.rmsDb = toDb (sumSquares / ((double) length * channels));

        // Averaged power spectrum of the mid (L+R)/2 signal: Hann-windowed
        // 8192-point frames, 50 % overlap.
        constexpr int order = 13, size = 1 << order, hop = size / 2;
        juce::dsp::FFT fft (order);
        juce::dsp::WindowingFunction<float> window (size, juce::dsp::WindowingFunction<float>::hann, false);
        std::vector<double> power (size / 2 + 1, 0.0);
        std::vector<float> frame (2 * size, 0.0f);
        int frames = 0;
        for (int start = 0; start == 0 || start + size <= length; start += hop)
        {
            std::fill (frame.begin(), frame.end(), 0.0f);
            const int available = std::min (size, length - start);
            for (int i = 0; i < available; ++i)
            {
                float mid = 0.0f;
                for (int ch = 0; ch < channels; ++ch)
                    mid += audio.getSample (ch, start + i);
                frame[(size_t) i] = mid / (float) channels;
            }
            window.multiplyWithWindowingTable (frame.data(), size);
            fft.performFrequencyOnlyForwardTransform (frame.data(), true);
            for (int k = 0; k <= size / 2; ++k)
                power[(size_t) k] += (double) frame[(size_t) k] * frame[(size_t) k];
            ++frames;
            if (start + size >= length) break;
        }

        // One-sided bin power → mean square, compensating the Hann window's
        // 0.375 power loss, so a full-scale sine reads about -3 dB.
        const double scale = 2.0 / ((double) size * size * 0.375 * std::max (1, frames));
        const double binHz = sampleRate / size;
        const double nyquist = sampleRate * 0.5;

        double total = 0.0, low = 0.0, mid = 0.0, high = 0.0, weighted = 0.0;
        for (int k = 1; k <= size / 2; ++k)
        {
            const double hz = k * binHz;
            if (hz < 20.0 || hz > 20000.0) continue;
            const double p = power[(size_t) k] * scale;
            total += p;
            weighted += p * hz;
            (hz < 250.0 ? low : hz < 4000.0 ? mid : high) += p;
        }
        if (total > 0.0)
        {
            result.spectralCentroidHz = weighted / total;
            result.lowShare = low / total;
            result.midShare = mid / total;
            result.highShare = high / total;
        }

        for (double centre : { 31.5, 63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0 })
        {
            const double lo = centre / std::sqrt (2.0), hi = centre * std::sqrt (2.0);
            if (lo >= nyquist) break;
            double bandPower = 0.0;
            for (int k = 1; k <= size / 2; ++k)
            {
                const double hz = k * binHz;
                if (hz >= lo && hz < hi)
                    bandPower += power[(size_t) k] * scale;
            }
            result.octaveBands.push_back ({ centre, toDb (bandPower) });
        }
        return result;
    }

    juce::var analysisToJson (const MixAnalysis& a, double startSeconds, double lengthSeconds,
                              double sampleRate)
    {
        // Nothing above the -70 LUFS gate: loudness, spectrum shape and the
        // short-term maximum have no meaningful value, so they are null rather
        // than numbers computed from near-silence.
        const bool silent = ! std::isfinite (a.integratedLufs);
        const bool shortTermValid = std::isfinite (a.maxShortTermLufs) && a.maxShortTermLufs > -70.0;

        juce::Array<juce::var> regions;
        for (double t : a.overFullScaleAtSeconds)
            regions.add (rounded (startSeconds + t, 3));

        double loudestBand = -100.0;
        for (const auto& band : a.octaveBands)
            loudestBand = std::max (loudestBand, band.levelDb);
        juce::Array<juce::var> bands;
        for (const auto& band : a.octaveBands)
            bands.add (Json()
                .set ("centreHz", band.centreHz)
                .set ("levelDb", rounded (band.levelDb, 1))
                .set ("relativeDb", rounded (band.levelDb - loudestBand, 1)));

        juce::StringArray notes;
        if (silent)
            notes.add ("The range is silent (nothing above the -70 LUFS gate) or shorter than 400 ms, "
                       "so loudness and spectrum values are null.");
        else if (! shortTermValid)
            notes.add (lengthSeconds < 3.0
                           ? "maxShortTermLufs is null: the range is shorter than the 3 s short-term window."
                           : "maxShortTermLufs is null: no 3 s stretch of the range rises above the "
                             "-70 LUFS gate (only short bursts do).");
        if (a.samplesOverFullScale > 0)
            notes.add ("Samples exceed 0 dBFS; a fixed-point export of this range would clip.");
        else if (a.truePeakDb > 0.0)
            notes.add ("True peak exceeds 0 dBTP: inter-sample peaks can clip after conversion or encoding.");
        else if (a.truePeakDb > -1.0)
            notes.add ("True peak is above -1 dBTP, the ceiling most streaming loudness guidelines suggest.");

        return Json()
            .set ("startSeconds", rounded (startSeconds, 3))
            .set ("lengthSeconds", rounded (lengthSeconds, 3))
            .set ("sampleRate", sampleRate)
            .set ("integratedLufs", rounded (a.integratedLufs, 1))
            .set ("maxShortTermLufs", shortTermValid ? rounded (a.maxShortTermLufs, 1) : juce::var())
            .set ("truePeakDbtp", rounded (a.truePeakDb, 2))
            .set ("samplePeakDbfs", rounded (a.samplePeakDb, 2))
            .set ("rmsDbfs", rounded (a.rmsDb, 1))
            .set ("overFullScale", Json()
                .set ("samples", (juce::int64) a.samplesOverFullScale)
                .set ("regions", a.overFullScaleRegions)
                .set ("firstRegionsAtSeconds", regions))
            .set ("spectrum", silent ? juce::var() : juce::var (Json()
                .set ("octaveBands", bands)
                .set ("centroidHz", rounded (a.spectralCentroidHz, 0))
                .set ("energyShare", Json()
                    .set ("below250Hz", rounded (a.lowShare, 3))
                    .set ("from250HzTo4kHz", rounded (a.midShare, 3))
                    .set ("above4kHz", rounded (a.highShare, 3)))))
            .set ("notes", notes);
    }
}
