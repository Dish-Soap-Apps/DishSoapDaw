#pragma once

#include <algorithm>
#include <cmath>

namespace dishsoap::dsp::beatpattern
{
    inline int positiveModulo (long value, int modulus) noexcept
    {
        modulus = std::max (1, modulus);
        const long result = value % (long) modulus;
        return (int) (result < 0 ? result + modulus : result);
    }

    struct RecordedStep
    {
        int index = 0;
        int nudgePercent = 0;
    };

    // Convert a musical hit position into an existing BeatStep. Even with
    // record quantize Off a step owns the event; its signed nudge preserves the
    // original position to one percent of a step. Strength 1 halves that error,
    // and strength 2 places it exactly on the grid.
    inline RecordedStep mapRecordedHit (double ppq, double originPpq,
                                        double stepLengthPpq, int cycleSteps,
                                        int quantizeStrength) noexcept
    {
        stepLengthPpq = std::max (1.0e-9, stepLengthPpq);
        cycleSteps = std::clamp (cycleSteps, 1, 64);
        const double exact = (ppq - originPpq) / stepLengthPpq;
        const long nearest = (long) std::floor (exact + 0.5);
        int nudge = std::clamp ((int) std::round ((exact - (double) nearest) * 100.0),
                               -50, 50);
        if (quantizeStrength == 1) nudge = (int) std::round ((double) nudge * 0.5);
        if (quantizeStrength >= 2) nudge = 0;
        return { positiveModulo (nearest, cycleSteps), nudge };
    }
}
