#pragma once

#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace dishsoap::tap_tempo
{
    struct Result
    {
        double bpm = 0.0;
        int tapCount = 0;
        bool hasTempo = false;
        bool restarted = false;
    };

    // Message-thread tap-tempo estimator. It keeps a short rolling history so
    // the display responds quickly, while a median-centred outlier pass keeps
    // one early/late tap from throwing the project tempo across the room.
    class Estimator
    {
    public:
        Result tap (double timeSeconds)
        {
            if (! std::isfinite (timeSeconds))
                return currentResult (false);

            if (! hasLastTap)
            {
                beginSequence (timeSeconds);
                return currentResult (true);
            }

            const double interval = timeSeconds - lastTapSeconds;
            if (interval <= 0.0)
                return currentResult (false);

            // Switch/button bounce is not a musical tap. Crucially, it also
            // does not replace lastTapSeconds, so the next real beat still
            // measures from the previous real one.
            if (interval < minimumAcceptedInterval)
                return currentResult (false);

            // A pause (or a tempo below the supported 20 BPM floor) starts a
            // clean sequence. The first tap never changes tempo by itself.
            if (interval > maximumAcceptedInterval)
            {
                beginSequence (timeSeconds);
                return currentResult (true);
            }

            lastTapSeconds = timeSeconds;
            intervals.push_back (interval);
            if (intervals.size() > maximumIntervals)
                intervals.erase (intervals.begin());
            ++sequenceTapCount;

            lastBpm = juce::jlimit (minimumBpm, maximumBpm,
                                    60.0 / robustInterval());
            return currentResult (false);
        }

        void reset()
        {
            intervals.clear();
            hasLastTap = false;
            lastTapSeconds = 0.0;
            lastBpm = 0.0;
            sequenceTapCount = 0;
        }

        int getTapCount() const noexcept { return sequenceTapCount; }

    private:
        Result currentResult (bool restarted) const
        {
            return { lastBpm, sequenceTapCount, ! intervals.empty(), restarted };
        }

        void beginSequence (double timeSeconds)
        {
            intervals.clear();
            hasLastTap = true;
            lastTapSeconds = timeSeconds;
            lastBpm = 0.0;
            sequenceTapCount = 1;
        }

        double robustInterval() const
        {
            jassert (! intervals.empty());
            if (intervals.size() < 3)
            {
                double sum = 0.0;
                for (const auto value : intervals) sum += value;
                return sum / (double) intervals.size();
            }

            auto sorted = intervals;
            std::sort (sorted.begin(), sorted.end());
            const auto middle = sorted.size() / 2;
            const double median = sorted.size() % 2 != 0
                ? sorted[middle]
                : (sorted[middle - 1] + sorted[middle]) * 0.5;

            double sum = 0.0;
            int count = 0;
            for (const auto value : intervals)
                if (std::abs (value - median) <= median * outlierTolerance)
                {
                    sum += value;
                    ++count;
                }
            return count > 0 ? sum / (double) count : median;
        }

        static constexpr double minimumBpm = 20.0;
        static constexpr double maximumBpm = 300.0;
        static constexpr double minimumAcceptedInterval = 0.15; // reject switch bounce
        static constexpr double maximumAcceptedInterval = 3.15; // 20 BPM + tap tolerance
        static constexpr double outlierTolerance = 0.25;
        static constexpr size_t maximumIntervals = 8;

        std::vector<double> intervals;
        double lastTapSeconds = 0.0;
        double lastBpm = 0.0;
        int sequenceTapCount = 0;
        bool hasLastTap = false;
    };
}
