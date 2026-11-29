#pragma once

#include <juce_core/juce_core.h>

namespace dishsoap::outputrouting
{
    inline int compactChannelOffset (const juce::BigInteger& activeChannels,
                                     int physicalChannel) noexcept
    {
        if (physicalChannel < 0 || ! activeChannels[physicalChannel])
            return -1;

        int compact = 0;
        for (int physical = activeChannels.findNextSetBit (0);
             physical >= 0 && physical < physicalChannel;
             physical = activeChannels.findNextSetBit (physical + 1))
            ++compact;
        return compact;
    }

    // JUCE presents enabled device channels as a compact callback array. Map a
    // saved physical stereo pair into that array; reject missing/non-adjacent
    // halves so callers can safely fall back to another monitor target.
    inline int compactPairOffset (const juce::BigInteger& activeChannels,
                                  int physicalFirstChannel) noexcept
    {
        if (physicalFirstChannel < 0)
            return -1;

        int compact = 0;
        int leftOffset = -1;
        int rightOffset = -1;
        for (int physical = activeChannels.findNextSetBit (0);
             physical >= 0;
             physical = activeChannels.findNextSetBit (physical + 1), ++compact)
        {
            if (physical == physicalFirstChannel)     leftOffset = compact;
            if (physical == physicalFirstChannel + 1) rightOffset = compact;
        }

        return leftOffset >= 0 && rightOffset == leftOffset + 1 ? leftOffset : -1;
    }

    inline bool pairsOverlap (int firstOffset, int secondOffset) noexcept
    {
        return firstOffset >= 0 && secondOffset >= 0
            && firstOffset <= secondOffset + 1
            && secondOffset <= firstOffset + 1;
    }
}
