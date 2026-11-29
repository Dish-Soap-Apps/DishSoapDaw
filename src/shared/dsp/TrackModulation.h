#pragma once

#include "Lfo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace dishsoap::dsp
{
    enum class TrackModSource { lfo, envelope, follower, step, macro };
    enum class ModResponseCurve { linear, easeIn, easeOut, sCurve };

    inline TrackModSource trackModSourceFromString (const char* text) noexcept
    {
        if (text != nullptr && std::strcmp (text, "envelope") == 0) return TrackModSource::envelope;
        if (text != nullptr && std::strcmp (text, "follower") == 0) return TrackModSource::follower;
        if (text != nullptr && std::strcmp (text, "step") == 0)     return TrackModSource::step;
        if (text != nullptr && std::strcmp (text, "macro") == 0)    return TrackModSource::macro;
        return TrackModSource::lfo;
    }

    inline ModResponseCurve modResponseCurveFromString (const char* text) noexcept
    {
        if (text != nullptr && std::strcmp (text, "easeIn") == 0)  return ModResponseCurve::easeIn;
        if (text != nullptr && std::strcmp (text, "easeOut") == 0) return ModResponseCurve::easeOut;
        if (text != nullptr && std::strcmp (text, "sCurve") == 0)  return ModResponseCurve::sCurve;
        return ModResponseCurve::linear;
    }

    // Curves preserve the sign of bipolar sources. That keeps a centred LFO
    // centred while changing how quickly it approaches either extreme.
    inline float applyModResponseCurve (float value, ModResponseCurve curve) noexcept
    {
        const float sign = value < 0.0f ? -1.0f : 1.0f;
        const float x = std::clamp (std::abs (value), 0.0f, 1.0f);
        float shaped = x;
        switch (curve)
        {
            case ModResponseCurve::linear:  break;
            case ModResponseCurve::easeIn:  shaped = x * x; break;
            case ModResponseCurve::easeOut: shaped = 1.0f - (1.0f - x) * (1.0f - x); break;
            case ModResponseCurve::sCurve:  shaped = x * x * (3.0f - 2.0f * x); break;
        }
        return shaped * sign;
    }

    inline float repeatingEnvelopeValue (double cycles, float attackFraction,
                                         float releaseFraction, bool bipolar) noexcept
    {
        const float phase = (float) (cycles - std::floor (cycles));
        const float attack = std::clamp (attackFraction, 0.001f, 0.499f);
        const float release = std::clamp (releaseFraction, 0.001f, 0.499f);
        float value = 1.0f;
        if (phase < attack)
            value = phase / attack;
        else if (phase > 1.0f - release)
            value = (1.0f - phase) / release;
        value = std::clamp (value, 0.0f, 1.0f);
        return bipolar ? value * 2.0f - 1.0f : value;
    }

    inline float stepModulatorValue (double stepsElapsed, const std::array<float, 8>& steps,
                                     bool bipolar) noexcept
    {
        const auto wholeStep = (long long) std::floor (stepsElapsed);
        const int index = (int) ((wholeStep % 8 + 8) % 8);
        const float value = std::clamp (steps[(size_t) index], 0.0f, 1.0f);
        return bipolar ? value * 2.0f - 1.0f : value;
    }

    inline float macroModulatorValue (float value, bool bipolar) noexcept
    {
        value = std::clamp (value, 0.0f, 1.0f);
        return bipolar ? value * 2.0f - 1.0f : value;
    }

    // One-pole block-rate follower. `blockSamples` makes its time constants
    // independent of the device buffer size and keeps evaluation deterministic.
    inline float followEnvelopeBlock (float previous, float input, double sampleRate,
                                      int blockSamples, float attackMs, float releaseMs) noexcept
    {
        previous = std::clamp (previous, 0.0f, 1.0f);
        input = std::clamp (input, 0.0f, 1.0f);
        const float timeMs = input > previous ? attackMs : releaseMs;
        const double seconds = std::max (0.001, (double) timeMs * 0.001);
        const float coefficient = (float) std::exp (-(double) std::max (1, blockSamples)
                                                    / (seconds * std::max (1.0, sampleRate)));
        return std::clamp (input + coefficient * (previous - input), 0.0f, 1.0f);
    }
}
