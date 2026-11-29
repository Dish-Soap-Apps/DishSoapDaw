#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>

namespace dishsoap::dsp
{
    class FeedbackTail
    {
    public:
        static double estimate (double maximumDelaySeconds, float feedback) noexcept
        {
            const double gain = std::clamp ((double) feedback, 0.0, .999);
            // -100 dB amplitude plus one extra repeat and filter/parameter glide.
            const double repeats = gain < 1.0e-5 ? 1.0 : 1.0 + std::ceil (std::log (1.0e-5) / std::log (gain));
            return maximumDelaySeconds * repeats + .25;
        }

        void reset() noexcept { longest.store (0.0); }
        void observe (double maximumDelaySeconds, float feedback) noexcept
        {
            const double value = estimate (maximumDelaySeconds, feedback);
            if (value > longest.load()) longest.store (value); // audio-thread-only writer
        }
        double seconds (double maximumDelaySeconds, float feedback) const noexcept
        {
            // Lowering feedback must not truncate a tail already in flight.
            return std::max (longest.load(), estimate (maximumDelaySeconds, feedback));
        }
    private:
        std::atomic<double> longest { 0.0 };
    };
}
