#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace dishsoap::arrangement_snap
{
    enum class Kind { none, grid, clipEdge, transient };

    struct Candidate
    {
        double time = 0.0;
        Kind kind = Kind::none;
    };

    struct Result
    {
        double time = 0.0;
        Kind kind = Kind::none;
    };

    inline int priority (Kind kind) noexcept
    {
        switch (kind)
        {
            case Kind::transient: return 3;
            case Kind::clipEdge:  return 2;
            case Kind::grid:      return 1;
            case Kind::none:      return 0;
        }
        return 0;
    }

    // The grid is the broad quantisation candidate. Magnets only take over
    // inside the supplied pixel-derived threshold; at an exact tie the more
    // informative landmark wins (transient > clip edge > grid).
    inline Result choose (double rawTime, double gridTime, double magnetThreshold,
                          const std::vector<Candidate>& magnets, bool enabled = true) noexcept
    {
        rawTime = std::max (0.0, rawTime);
        if (! enabled)
            return { rawTime, Kind::none };

        Result best { std::max (0.0, gridTime), Kind::grid };
        double bestDistance = std::abs (best.time - rawTime);
        const double threshold = std::max (0.0, magnetThreshold);

        for (const auto& candidate : magnets)
        {
            if (! std::isfinite (candidate.time) || candidate.time < 0.0)
                continue;
            const double distance = std::abs (candidate.time - rawTime);
            const bool closer = distance + 1.0e-9 < bestDistance;
            const bool preferredTie = std::abs (distance - bestDistance) <= 1.0e-9
                                   && priority (candidate.kind) > priority (best.kind);
            if (distance <= threshold && (closer || preferredTie))
            {
                best = { candidate.time, candidate.kind };
                bestDistance = distance;
            }
        }
        return best;
    }

    inline double startForSnappedAnchor (double snappedAnchor, double anchorOffset) noexcept
    {
        return std::max (0.0, snappedAnchor - std::max (0.0, anchorOffset));
    }
}
