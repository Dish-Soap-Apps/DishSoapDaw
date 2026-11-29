#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace dishsoap::sliceplan
{
    struct Segment
    {
        double startSeconds = 0.0;
        double lengthSeconds = 0.0;
        int midiNote = 36;
    };

    struct Plan
    {
        std::vector<Segment> segments;
        bool tooMany = false;
    };

    // Turn editor cut positions into gap-free slices. Near-duplicate boundaries
    // are ignored so transient detection cannot create zero-length sampler zones.
    inline Plan make (double clipLengthSeconds,
                      std::vector<double> boundaries,
                      int firstMidiNote,
                      int maxSlices,
                      double minimumSliceSeconds = 0.02)
    {
        Plan result;
        if (clipLengthSeconds < minimumSliceSeconds || maxSlices < 1)
            return result;

        std::sort (boundaries.begin(), boundaries.end());
        std::vector<double> points { 0.0 };
        for (const double boundary : boundaries)
            if (std::isfinite (boundary)
                && boundary - points.back() >= minimumSliceSeconds
                && clipLengthSeconds - boundary >= minimumSliceSeconds)
                points.push_back (boundary);
        points.push_back (clipLengthSeconds);

        if ((int) points.size() - 1 > maxSlices
            || (firstMidiNote >= 0
                && firstMidiNote + (int) points.size() - 2 > 127))
        {
            result.tooMany = true;
            return result;
        }

        result.segments.reserve (points.size() - 1);
        for (size_t i = 0; i + 1 < points.size(); ++i)
            result.segments.push_back ({ points[i], points[i + 1] - points[i],
                                         firstMidiNote >= 0 ? firstMidiNote + (int) i : 0 });
        return result;
    }
}
