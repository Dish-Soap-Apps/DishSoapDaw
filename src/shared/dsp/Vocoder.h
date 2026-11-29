#pragma once

#include "Biquad.h"
#include "EnvelopeFollower.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace dishsoap::dsp
{
    // Fixed-capacity channel vocoder. Coefficients may be refreshed once per
    // block, but process() is allocation-free and contains no locks.
    class VocoderBank
    {
    public:
        static constexpr int maxBands = 24;

        struct Frame { float left = 0.0f, right = 0.0f; };

        void prepare (double newSampleRate) noexcept
        {
            sampleRate = std::max (8000.0, newSampleRate);
            for (int b = 0; b < maxBands; ++b)
            {
                modFilters[(size_t) b].reset();
                carrierFilters[0][(size_t) b].reset();
                carrierFilters[1][(size_t) b].reset();
                followers[(size_t) b].prepare (sampleRate);
                centres[(size_t) b] = 0.0f;
                levels[(size_t) b] = 0.0f;
            }
            lastBands = -1;
            configure (16, 100.0f, 8000.0f, 0.0f, 1.0f, 8.0f, 120.0f, 0.0f);
        }

        void configure (int requestedBands, float lowHz, float highHz,
                        float formantSemitones, float bandwidth,
                        float attackMs, float releaseMs, float tiltDb) noexcept
        {
            requestedBands = std::clamp (requestedBands, 4, maxBands);
            const auto same = [] (float a, float b) noexcept { return std::abs (a - b) < 1.0e-5f; };
            if (requestedBands == lastBands && same (lowHz, lastLow) && same (highHz, lastHigh)
                && same (formantSemitones, lastFormant) && same (bandwidth, lastBandwidth)
                && same (attackMs, lastAttack) && same (releaseMs, lastRelease)
                && same (tiltDb, lastTilt))
                return;

            activeBands = requestedBands;
            const float nyquist = (float) sampleRate * 0.47f;
            lowHz = std::clamp (lowHz, 40.0f, nyquist * 0.5f);
            highHz = std::clamp (highHz, lowHz * 1.5f, nyquist);
            const float ratio = std::pow (highHz / lowHz, 1.0f / (float) (activeBands - 1));
            const float baseQ = std::sqrt (ratio) / std::max (0.05f, ratio - 1.0f);
            const float q = std::clamp (baseQ * std::clamp (bandwidth, 0.5f, 2.0f), 0.65f, 12.0f);
            const float shift = std::pow (2.0f, formantSemitones / 12.0f);

            for (int b = 0; b < activeBands; ++b)
            {
                const float modHz = lowHz * std::pow (ratio, (float) b);
                const float carrierHz = std::clamp (modHz * shift, 35.0f, nyquist);
                centres[(size_t) b] = modHz;
                bandGains[(size_t) b] = std::pow (10.0f,
                    tiltDb * std::log2 (std::max (modHz, 40.0f) / 1000.0f) / 20.0f);
                modFilters[(size_t) b].makeBandpass (sampleRate, modHz, q);
                carrierFilters[0][(size_t) b].makeBandpass (sampleRate, carrierHz, q);
                carrierFilters[1][(size_t) b].makeBandpass (sampleRate, carrierHz, q);
                followers[(size_t) b].setTimes (attackMs, releaseMs);
            }
            for (int b = activeBands; b < maxBands; ++b)
                levels[(size_t) b] = 0.0f;

            lastBands = requestedBands; lastLow = lowHz; lastHigh = highHz;
            lastFormant = formantSemitones; lastBandwidth = bandwidth;
            lastAttack = attackMs; lastRelease = releaseMs; lastTilt = tiltDb;
        }

        Frame process (float modLeft, float modRight, float carrierLeft,
                       float carrierRight) noexcept
        {
            const float mod = 0.5f * (modLeft + modRight);
            float left = 0.0f, right = 0.0f;
            for (int b = 0; b < activeBands; ++b)
            {
                const float analysed = modFilters[(size_t) b].process (mod);
                const float envelope = followers[(size_t) b].process (std::abs (analysed));
                levels[(size_t) b] = envelope;
                left += carrierFilters[0][(size_t) b].process (carrierLeft)
                      * envelope * bandGains[(size_t) b];
                right += carrierFilters[1][(size_t) b].process (carrierRight)
                       * envelope * bandGains[(size_t) b];
            }

            // A calibrated makeup factor: bandpass envelopes describe peak
            // amplitude, while the resynthesis sum is intentionally sparse.
            const float makeup = 5.0f / std::sqrt ((float) activeBands);
            return { left * makeup, right * makeup };
        }

        int numBands() const noexcept { return activeBands; }
        float bandLevel (int band) const noexcept
        {
            return band >= 0 && band < activeBands ? levels[(size_t) band] : 0.0f;
        }
        float centreHz (int band) const noexcept
        {
            return band >= 0 && band < activeBands ? centres[(size_t) band] : 0.0f;
        }

    private:
        std::array<Biquad, maxBands> modFilters {};
        std::array<std::array<Biquad, maxBands>, 2> carrierFilters {};
        std::array<EnvelopeFollower, maxBands> followers {};
        std::array<float, maxBands> centres {}, levels {}, bandGains {};
        double sampleRate = 44100.0;
        int activeBands = 16;
        int lastBands = -1;
        float lastLow = 0.0f, lastHigh = 0.0f, lastFormant = 0.0f,
              lastBandwidth = 0.0f, lastAttack = 0.0f, lastRelease = 0.0f,
              lastTilt = 0.0f;
    };
}
