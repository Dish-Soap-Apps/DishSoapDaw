#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <cmath>

namespace dishsoap::dsp
{
    enum class Scale : int { chromatic, major, minor, majorPentatonic, minorPentatonic, blues };
    enum class ScalePolicy : int { block, nearest, down, up };
    enum class VelocityCurve : int { natural, soft, hard, fixed, compress, expand };

    inline bool scaleContains (int note, int root, Scale scale) noexcept
    {
        static constexpr std::array<std::uint16_t, 6> masks {
            0x0fff, 0x0ab5, 0x05ad, 0x0295, 0x04a9, 0x04e9
        };
        const int pitchClass = ((note - root) % 12 + 12) % 12;
        const auto index = (size_t) juce::jlimit (0, 5, (int) scale);
        return (masks[index] & (std::uint16_t) (1u << pitchClass)) != 0;
    }

    inline int conformToScale (int note, int root, Scale scale, ScalePolicy policy) noexcept
    {
        note = juce::jlimit (0, 127, note);
        if (scale == Scale::chromatic || scaleContains (note, root, scale)) return note;
        if (policy == ScalePolicy::block) return -1;
        for (int distance = 1; distance < 12; ++distance)
        {
            const int down = note - distance, up = note + distance;
            if (policy != ScalePolicy::up && down >= 0 && scaleContains (down, root, scale)) return down;
            if (policy != ScalePolicy::down && up <= 127 && scaleContains (up, root, scale)) return up;
        }
        return -1;
    }

    inline float shapeVelocity (float input, VelocityCurve curve, float amount,
                                float fixedTarget = 100.0f / 127.0f) noexcept
    {
        input = juce::jlimit (1.0f / 127.0f, 1.0f, input);
        amount = juce::jlimit (0.0f, 1.0f, amount);
        float shaped = input;
        switch (curve)
        {
            case VelocityCurve::natural:  break;
            case VelocityCurve::soft:     shaped = std::sqrt (input); break;
            case VelocityCurve::hard:     shaped = input * input; break;
            case VelocityCurve::fixed:    shaped = fixedTarget; break;
            case VelocityCurve::compress: shaped = 0.5f + (input - 0.5f) * 0.45f; break;
            case VelocityCurve::expand:   shaped = 0.5f + (input - 0.5f) * 1.7f; break;
        }
        return juce::jlimit (1.0f / 127.0f, 1.0f, input + (shaped - input) * amount);
    }

    inline std::uint32_t xorshift32 (std::uint32_t& state) noexcept
    {
        if (state == 0) state = 0x6d2b79f5u;
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }

    inline float randomBipolar (std::uint32_t& state) noexcept
    {
        const float unit = (float) (xorshift32 (state) & 0x00ffffffu) / 16777215.0f;
        return unit * 2.0f - 1.0f;
    }
}
