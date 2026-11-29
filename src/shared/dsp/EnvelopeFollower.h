#pragma once

#include <cmath>
#include <algorithm>

namespace dishsoap::dsp
{
    // Tracks the level of a signal with separate attack/release ballistics —
    // the detector at the heart of a compressor/gate. Feed it a rectified
    // sample (|x| or sqrt of a running mean square); it returns the smoothed
    // envelope. Per-channel (or stereo-linked by the caller).
    class EnvelopeFollower
    {
    public:
        void prepare (double newSampleRate) noexcept
        {
            sampleRate = newSampleRate;
            env = 0.0f;
        }

        void setTimes (float attackMs, float releaseMs) noexcept
        {
            attackCoef  = coefFor (attackMs);
            releaseCoef = coefFor (releaseMs);
        }

        void reset() noexcept { env = 0.0f; }

        float process (float rectified) noexcept
        {
            // Rise fast (attack) when the input exceeds the envelope, fall
            // slowly (release) otherwise — the classic one-pole follower.
            const float coef = rectified > env ? attackCoef : releaseCoef;
            env = rectified + coef * (env - rectified);
            return env;
        }

        float getEnvelope() const noexcept { return env; }

    private:
        float coefFor (float ms) const noexcept
        {
            const float samples = std::max (1.0f, ms * 0.001f * (float) sampleRate);
            return std::exp (-1.0f / samples);
        }

        double sampleRate = 44100.0;
        float env = 0.0f, attackCoef = 0.0f, releaseCoef = 0.0f;
    };
}
