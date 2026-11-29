#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace dishsoap::dsp
{
    struct TempoEstimate
    {
        double bpm = 0.0;
        float confidence = 0.0f;
        double firstBeatSeconds = 0.0;
        int onsetCount = 0;

        bool isValid() const noexcept { return bpm >= 20.0 && confidence >= 0.08f; }
    };

    // Offline onset-envelope autocorrelation. It intentionally returns a
    // confidence instead of pretending every field recording has a tempo.
    // Octave-equivalent answers are folded toward the common 80..160 BPM range;
    // the UI keeps the result editable for genuine half/double-time material.
    inline TempoEstimate detectTempo (const juce::AudioBuffer<float>& audio,
                                      double sampleRate,
                                      double minBpm = 60.0,
                                      double maxBpm = 200.0)
    {
        TempoEstimate result;
        if (sampleRate <= 0.0 || audio.getNumChannels() <= 0
            || audio.getNumSamples() < (int) (sampleRate * 1.5))
            return result;

        const int hop = juce::jmax (64, (int) std::round (sampleRate / 100.0));
        const int frames = audio.getNumSamples() / hop;
        if (frames < 32) return result;

        std::vector<float> energy ((size_t) frames);
        for (int frame = 0; frame < frames; ++frame)
        {
            const int start = frame * hop;
            const int count = juce::jmin (hop, audio.getNumSamples() - start);
            double sum = 0.0;
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            {
                const auto* samples = audio.getReadPointer (ch, start);
                for (int i = 0; i < count; ++i)
                    sum += (double) samples[i] * samples[i];
            }
            energy[(size_t) frame] = (float) std::sqrt (
                sum / (double) juce::jmax (1, count * audio.getNumChannels()));
        }

        std::vector<float> onset ((size_t) frames);
        float previous = energy.front();
        for (int i = 1; i < frames; ++i)
        {
            const float current = std::log1p (energy[(size_t) i] * 20.0f);
            const float prior = std::log1p (previous * 20.0f);
            onset[(size_t) i] = juce::jmax (0.0f, current - prior);
            previous = energy[(size_t) i];
        }

        const float mean = std::accumulate (onset.begin(), onset.end(), 0.0f)
                         / (float) onset.size();
        double variance = 0.0;
        for (const auto value : onset)
            variance += (value - mean) * (value - mean);
        const float deviation = (float) std::sqrt (variance / (double) onset.size());
        if (deviation < 1.0e-5f) return result;

        const float threshold = mean + deviation * 0.75f;
        int firstOnset = -1;
        for (int i = 1; i < frames; ++i)
            if (onset[(size_t) i] > threshold)
            {
                if (firstOnset < 0) firstOnset = i;
                ++result.onsetCount;
            }
        if (result.onsetCount < 4) return result;

        const double frameRate = sampleRate / (double) hop;
        const int minLag = juce::jmax (2, (int) std::floor (frameRate * 60.0 / maxBpm));
        const int maxLag = juce::jmin (frames / 2,
            (int) std::ceil (frameRate * 60.0 / minBpm));
        if (maxLag <= minLag) return result;

        std::vector<double> correlations ((size_t) (maxLag + 1));
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            double dot = 0.0, a2 = 0.0, b2 = 0.0;
            for (int i = lag; i < frames; ++i)
            {
                const double a = onset[(size_t) i];
                const double b = onset[(size_t) (i - lag)];
                dot += a * b; a2 += a * a; b2 += b * b;
            }
            correlations[(size_t) lag] = dot / std::sqrt (a2 * b2 + 1.0e-18);
        }

        int bestLag = minLag;
        double bestScore = -1.0;
        std::vector<double> scores;
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            const double bpm = 60.0 * frameRate / (double) lag;
            const double centreBias = std::exp (-0.08 * std::abs (std::log2 (bpm / 120.0)));
            const double score = correlations[(size_t) lag] * centreBias;
            scores.push_back (score);
            if (score > bestScore)
            {
                bestScore = score;
                bestLag = lag;
            }
        }

        double refinedLag = (double) bestLag;
        if (bestLag > minLag && bestLag < maxLag)
        {
            const double left = correlations[(size_t) (bestLag - 1)];
            const double mid = correlations[(size_t) bestLag];
            const double right = correlations[(size_t) (bestLag + 1)];
            const double denominator = left - 2.0 * mid + right;
            if (std::abs (denominator) > 1.0e-9)
                refinedLag += juce::jlimit (-0.5, 0.5, 0.5 * (left - right) / denominator);
        }

        result.bpm = 60.0 * frameRate / refinedLag;
        while (result.bpm < 80.0 && result.bpm * 2.0 <= maxBpm) result.bpm *= 2.0;
        while (result.bpm > 160.0 && result.bpm * 0.5 >= minBpm) result.bpm *= 0.5;

        auto sortedScores = scores;
        std::sort (sortedScores.begin(), sortedScores.end());
        const double median = sortedScores[sortedScores.size() / 2];
        result.confidence = (float) juce::jlimit (
            0.0, 1.0, (bestScore - median) / juce::jmax (0.05, 1.0 - median));
        result.firstBeatSeconds = firstOnset >= 0 ? (double) firstOnset / frameRate : 0.0;
        return result;
    }
}
