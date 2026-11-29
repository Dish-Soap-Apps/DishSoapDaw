#pragma once

#include <cmath>
#include <algorithm>

namespace dishsoap::dsp
{
    // Random-access windowed-sinc interpolation — a clear quality step up from
    // linear for sample-rate conversion and pitch/tempo reads. Unlike JUCE's
    // streaming interpolators this reads at an ARBITRARY fractional position, so
    // it suits the clip player (which seeks freely and changes ratio per clip).
    //
    // A Blackman-windowed sinc kernel is precomputed once into a phase table
    // (taps coefficients per fractional phase), normalised to unity DC gain. read()
    // is allocation-free and real-time safe. Designed for ratios at/above unity
    // (upsampling and mild downsampling, e.g. 44.1→48k); heavy downsampling would
    // still benefit from a variable cutoff, which we can add later.
    class SincInterpolator
    {
    public:
        static constexpr int taps   = 8;     // kernel width (even)
        static constexpr int phases = 1024;  // fractional resolution

        SincInterpolator() { build(); }

        // Read channel data[0..len-1] at fractional position `pos`. Indices past
        // either end clamp to the edge sample (so clip ends don't click).
        float read (const float* data, int len, double pos) const noexcept
        {
            if (len <= 0)
                return 0.0f;

            return readWith ((long long) len, pos,
                [data] (long long sample) noexcept { return data[(size_t) sample]; });
        }

        // The same kernel over an arbitrary random-access source. This is used
        // by disk-streamed clips, whose neighbouring samples may live in two
        // immutable cache pages rather than one contiguous AudioBuffer.
        template <typename SampleAt>
        float readWith (long long len, double pos, SampleAt&& sampleAt) const noexcept
        {
            if (len <= 0)
                return 0.0f;

            const long long i0 = (long long) std::floor (pos);
            const double frac = pos - (double) i0;

            int ph = (int) (frac * (double) phases + 0.5);
            if (ph >= phases) ph = phases - 1;
            if (ph < 0)       ph = 0;

            const float* coef = table[ph];
            const long long base = i0 - taps / 2 + 1;

            float acc = 0.0f;
            for (int k = 0; k < taps; ++k)
            {
                const auto s = base + k < 0 ? 0 : (base + k >= len ? len - 1 : base + k);
                acc += coef[k] * sampleAt (s);
            }
            return acc;
        }

    private:
        float table[phases][taps];

        static double sinc (double x) noexcept
        {
            if (std::abs (x) < 1.0e-9) return 1.0;
            const double px = M_PI * x;
            return std::sin (px) / px;
        }

        void build() noexcept
        {
            const double half = (double) taps / 2.0;
            for (int p = 0; p < phases; ++p)
            {
                const double frac = (double) p / (double) phases;
                double sum = 0.0;
                for (int k = 0; k < taps; ++k)
                {
                    // Distance of this tap from the (fractional) read position.
                    const double x = (double) (k - taps / 2 + 1) - frac;
                    // Blackman window across the kernel width, centred on x = 0.
                    const double w = 0.42
                                   - 0.5  * std::cos (M_PI * (x + half) / half)
                                   + 0.08 * std::cos (2.0 * M_PI * (x + half) / half);
                    const double c = sinc (x) * w;
                    table[p][k] = (float) c;
                    sum += c;
                }
                // Normalise to unity DC gain so steady levels are preserved.
                if (std::abs (sum) > 1.0e-9)
                    for (int k = 0; k < taps; ++k)
                        table[p][k] = (float) (table[p][k] / sum);
            }
        }
    };
}
