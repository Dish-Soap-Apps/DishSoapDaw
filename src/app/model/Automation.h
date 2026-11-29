#pragma once

#include <vector>
#include <algorithm>
#include <cmath>

namespace dishsoap::automation
{
    // One automation breakpoint, as plain data. The engine snapshot carries a
    // sorted vector of these (extracted from the Lane's ValueTree on the
    // message thread) — the audio thread never touches ValueTrees.
    struct Point
    {
        double time  = 0.0;     // seconds
        float  value = 0.0f;    // parameter units (dB, pan position, …)
        float  curve = 0.0f;    // bend of the segment LEAVING this point toward
                                // the next: 0 = straight line, ±1 = max ease.
    };

    // Reshape a linear segment fraction t∈[0,1] by a tension `curve`∈[-1,1].
    //   curve = 0  → t            (straight)
    //   curve > 0  → slow start, fast finish (ease-in / convex)
    //   curve < 0  → fast start, slow finish (ease-out / concave)
    // Exponential tension: smooth, strictly monotonic, fixes the endpoints
    // (0→0, 1→1) so the curve always lands exactly on both breakpoints.
    inline float shapeFraction (float t, float curve) noexcept
    {
        if (curve > -1.0e-4f && curve < 1.0e-4f)
            return t;                                   // straight (the common case)

        const double k = (double) curve * 6.0;          // tension strength
        return (float) ((std::exp (k * t) - 1.0) / (std::exp (k) - 1.0));
    }

    // Piecewise evaluation of a SORTED breakpoint list, honouring each segment's
    // curve bend: before the first point → first value; after the last → last
    // value; between two points → curved interpolation.
    //
    // Bounded (binary search), allocation-free: audio-thread safe.
    inline float evaluate (const std::vector<Point>& points, double time) noexcept
    {
        if (points.empty())
            return 0.0f;
        if (time <= points.front().time)
            return points.front().value;
        if (time >= points.back().time)
            return points.back().value;

        // First point with p.time > time; its predecessor starts the segment.
        const auto after = std::upper_bound (points.begin(), points.end(), time,
            [] (double t, const Point& p) { return t < p.time; });
        const auto& b = *after;
        const auto& a = *(after - 1);

        const double span = b.time - a.time;
        if (span <= 0.0)
            return b.value;     // coincident points: take the later one

        const float frac    = (float) ((time - a.time) / span);
        const float shaped  = shapeFraction (frac, a.curve);
        return a.value + shaped * (b.value - a.value);
    }
}
