#pragma once

#include <algorithm>
#include <cstdint>

namespace dishsoap::dsp
{
    enum class StepLockTarget : std::uint8_t
    {
        gain = 0,
        pan,
        cutoff,
        resonance
    };

    constexpr std::uint8_t stepLockBit (StepLockTarget target) noexcept
    {
        return (std::uint8_t) (1u << (unsigned) target);
    }

    // Compact, trivially-copyable overrides that travel with each scheduled
    // hit. Values are quantised only for storage; the voice receives floats.
    struct StepLocks
    {
        std::uint8_t mask = 0;
        std::int16_t gainDeciDb = 0;       // -240..120 = -24.0..+12.0 dB
        std::int8_t panPercent = 0;         // -100..100
        std::uint16_t cutoffHz = 20000;     // 20..20000 Hz
        std::uint8_t resonancePercent = 0;  // 0..100

        bool enabled (StepLockTarget target) const noexcept
        {
            return (mask & stepLockBit (target)) != 0;
        }

        void setEnabled (StepLockTarget target, bool shouldEnable) noexcept
        {
            const auto bit = stepLockBit (target);
            mask = shouldEnable ? (std::uint8_t) (mask | bit)
                                : (std::uint8_t) (mask & (std::uint8_t) ~bit);
        }

        int count() const noexcept
        {
            int result = 0;
            for (int bit = 0; bit < 4; ++bit)
                if ((mask & (1u << bit)) != 0) ++result;
            return result;
        }
    };

    inline float lockedGainDb (const StepLocks& locks, float fallback) noexcept
    {
        return locks.enabled (StepLockTarget::gain)
            ? (float) std::clamp ((int) locks.gainDeciDb, -240, 120) * 0.1f
            : fallback;
    }

    inline float lockedPan (const StepLocks& locks, float fallback) noexcept
    {
        return locks.enabled (StepLockTarget::pan)
            ? (float) std::clamp ((int) locks.panPercent, -100, 100) * 0.01f
            : fallback;
    }

    inline float lockedCutoff (const StepLocks& locks, float fallback) noexcept
    {
        return locks.enabled (StepLockTarget::cutoff)
            ? (float) std::clamp ((int) locks.cutoffHz, 20, 20000)
            : fallback;
    }

    inline float lockedResonance (const StepLocks& locks, float fallback) noexcept
    {
        return locks.enabled (StepLockTarget::resonance)
            ? (float) std::clamp ((int) locks.resonancePercent, 0, 100) * 0.01f
            : fallback;
    }
}
