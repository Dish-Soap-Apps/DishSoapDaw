#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace dishsoap::dsp
{
    // Electrical pickup colours, outside the string feedback loop. These are broad, linear
    // response profiles, not replicas of branded hardware. Classic is an exact bypass.
    // Fixed coefficients and continuously warm filters let live selection crossfade safely.
    class GuitarPickupColour
    {
    public:
        void prepare (double rate, int profile = 0) noexcept
        {
            rate = std::max (8000.0, rate);
            filters[0].prepare (rate, 2750.0, 1.32); // Humbucker: warm +3.1 dB midrange RLC hump + rolled top
            filters[1].prepare (rate, 4450.0, 1.48); // Single Coil: glassy +3.9 dB Strat/Tele chime peak
            slew = (float) (1.0 - std::exp (-1.0 / (rate * 0.005)));
            setProfile (profile);
            weights = targets;
        }

        void setProfile (int profile) noexcept
        {
            profile = std::clamp (profile, 0, 2);
            targets = { profile == 1 ? 1.0f : 0.0f, profile == 2 ? 1.0f : 0.0f };
        }

        void reset() noexcept
        {
            for (auto& filter : filters) filter.reset();
        }

        float process (float input) noexcept
        {
            float output = input;
            for (size_t i = 0; i < filters.size(); ++i)
            {
                const float filtered = filters[i].process (input);
                weights[i] += (targets[i] - weights[i]) * slew;
                if (std::abs (targets[i] - weights[i]) < 1.0e-6f) weights[i] = targets[i];
                output += (filtered - input) * weights[i];
            }
            return output;
        }

    private:
        struct LowPass
        {
            void prepare (double rate, double frequency, double q) noexcept
            {
                const double omega = 6.283185307179586 * std::min (frequency, rate * 0.4) / rate;
                const double cosine = std::cos (omega), alpha = std::sin (omega) / (2.0 * q);
                const double scale = 1.0 / (1.0 + alpha);
                b0 = (1.0 - cosine) * 0.5 * scale;
                b1 = 2.0 * b0;
                a1 = -2.0 * cosine * scale;
                a2 = (1.0 - alpha) * scale;
                reset();
            }

            void reset() noexcept { z1 = z2 = 0.0; }
            float process (float input) noexcept
            {
                const double output = b0 * input + z1;
                z1 = b1 * input - a1 * output + z2;
                z2 = b0 * input - a2 * output;
                return (float) output;
            }
            double b0 = 1.0, b1 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
        };
        std::array<LowPass, 2> filters;
        std::array<float, 2> targets {}, weights {};
        float slew = 1.0f;
    };

    struct GuitarDoubleVariation
    {
        float milliseconds = 0.0f, velocity = 0.0f, pickPosition = 0.0f, hardness = 0.0f;
    };

    // Hash per picked note, not per callback. Independent dimensions and no pitch detuning:
    // the second player varies their hand, not the tuning of the instrument.
    inline GuitarDoubleVariation guitarDoubleVariation (std::uint32_t seed, float amount) noexcept
    {
        amount = std::clamp (amount, 0.0f, 1.0f);
        auto random = [&seed]
        {
            seed += 0x9e3779b9u;
            auto bits = seed;
            bits = (bits ^ (bits >> 16)) * 0x85ebca6bu;
            bits = (bits ^ (bits >> 13)) * 0xc2b2ae35u;
            bits ^= bits >> 16;
            return (float) (bits & 0x00ffffffu) * (2.0f / 16777215.0f) - 1.0f;
        };
        return { random() * amount * 4.0f, random() * amount * 0.045f,
                 random() * amount * 0.015f, random() * amount * 0.08f };
    }
}
