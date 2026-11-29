#pragma once

#include <algorithm>
#include <cmath>

namespace dishsoap::dsp
{
    // First-order antiderivative antialiasing (ADAA) for tanh saturation.
    // Unlike block oversampling this is allocation-free, needs no host-reported
    // block latency, and can safely sit inside sample-by-sample feedback engines.
    class AntialiasedTanh
    {
    public:
        void reset() noexcept
        {
            previousInput = 0.0;
            previousAntiderivative = 0.0;
            previousGain = previousScale = 0.0;
            primed = false;
        }

        // The antiderivative is kept in double precision. It is ln(cosh) of
        // the input, about 0.69 plus the signal in the formula below, and in
        // float the difference of two neighbouring values divided by a small
        // step turned rounding into noise near -64 dBFS: inside a feedback
        // loop (Tape Delay) that noise kept itself going and quiet signals
        // never fell silent.
        float process (float input, float gain = 1.0f,
                       float outputScale = 1.0f) noexcept
        {
            const double x = input;
            const double g = std::max (0.0001, std::abs ((double) gain));
            const double scale = outputScale;
            if (! primed)
            {
                previousInput = x;
                previousGain = g;
                previousScale = scale;
                previousAntiderivative = antiderivative (x, g, scale);
                primed = true;
                return (float) (scale * std::tanh (g * x));
            }

            const double delta = x - previousInput;
            if (std::abs (g - previousGain) > 1.0e-9
                || std::abs (scale - previousScale) > 1.0e-9)
                previousAntiderivative = antiderivative (previousInput, g, scale);
            double currentAntiderivative;
            double output;
            if (std::abs (delta) < 1.0e-7)
            {
                output = scale * std::tanh (g * 0.5 * (x + previousInput));
                currentAntiderivative = previousAntiderivative + output * delta;
            }
            else
            {
                currentAntiderivative = antiderivative (x, g, scale);
                output = (currentAntiderivative - previousAntiderivative) / delta;
            }
            previousInput = x;
            previousAntiderivative = currentAntiderivative;
            previousGain = g;
            previousScale = scale;
            return (float) output;
        }

    private:
        static double logCosh (double value) noexcept
        {
            const double magnitude = std::abs (value);
            return magnitude + std::log1p (std::exp (-2.0 * magnitude))
                   - 0.6931471805599453;
        }

        static double antiderivative (double input, double gain,
                                      double outputScale) noexcept
        {
            return outputScale * logCosh (gain * input) / gain;
        }

        double previousInput = 0.0;
        double previousAntiderivative = 0.0;
        double previousGain = 0.0, previousScale = 0.0;
        bool primed = false;
    };
}
