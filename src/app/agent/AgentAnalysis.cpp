#include "AgentAnalysis.h"
#include "AgentProtocol.h"
#include "io/Loudness.h"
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
        double toDb (double meanSquare) noexcept
        {
            return meanSquare > 1.0e-10 ? 10.0 * std::log10 (meanSquare) : -100.0;
        }
    }

    double integratedLoudness (const juce::AudioBuffer<float>& audio, double sampleRate,
                               double* maxShortTermLufs)
    {
        return dishsoap::integratedLoudnessDb (audio, sampleRate, maxShortTermLufs);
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
