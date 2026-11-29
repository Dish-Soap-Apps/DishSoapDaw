#pragma once

namespace dishsoap::plugin_sandbox
{
    constexpr int maximumConsecutiveFailures = 3;
    constexpr double firstRetryDelayMilliseconds = 1000.0;
    constexpr double secondRetryDelayMilliseconds = 4000.0;
    constexpr double stableResetMilliseconds = 30000.0;

    struct RecoveryState
    {
        int consecutiveFailures = 0;
        double retryAtMilliseconds = 0.0;
        bool quarantined = false;
    };

    enum class RecoveryAction { retryScheduled, quarantined };

    constexpr RecoveryAction recordFailure (RecoveryState& state,
                                             double nowMilliseconds) noexcept
    {
        ++state.consecutiveFailures;
        if (state.consecutiveFailures >= maximumConsecutiveFailures)
        {
            state.quarantined = true;
            state.retryAtMilliseconds = 0.0;
            return RecoveryAction::quarantined;
        }

        const auto delay = state.consecutiveFailures == 1
            ? firstRetryDelayMilliseconds : secondRetryDelayMilliseconds;
        state.retryAtMilliseconds = nowMilliseconds + delay;
        return RecoveryAction::retryScheduled;
    }

    constexpr bool retryIsDue (const RecoveryState& state,
                               double nowMilliseconds) noexcept
    {
        return ! state.quarantined
            && state.consecutiveFailures > 0
            && nowMilliseconds >= state.retryAtMilliseconds;
    }

    constexpr bool hasBeenStableLongEnough (double readySinceMilliseconds,
                                             double nowMilliseconds) noexcept
    {
        return nowMilliseconds - readySinceMilliseconds >= stableResetMilliseconds;
    }
}
