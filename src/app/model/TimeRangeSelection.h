#pragma once

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    // View-local edit range. It deliberately owns no clips and has no loop
    // state: object selection and transport cycling can change independently.
    struct TimeRangeSelection
    {
        double start = 0.0, end = 0.0;

        bool isValid() const noexcept { return end - start >= 0.02; }
        double length() const noexcept { return isValid() ? end - start : 0.0; }
        bool contains (double time) const noexcept
        {
            return isValid() && time >= start && time <= end;
        }
        void clear() noexcept { start = end = 0.0; }
        void setFromDrag (double anchor, double current) noexcept
        {
            anchor = std::max (0.0, anchor);
            current = std::max (0.0, current);
            start = std::min (anchor, current);
            end = std::max (anchor, current);
        }
        void moveEdge (int edge, double time) noexcept
        {
            time = std::max (0.0, time);
            if (edge == 1) start = std::min (time, end - 0.02);
            else if (edge == 2) end = std::max (time, start + 0.02);
        }
        int edgeNear (double time, double tolerance) const noexcept
        {
            if (! isValid()) return 0;
            if (std::abs (time - start) <= tolerance) return 1;
            if (std::abs (time - end) <= tolerance) return 2;
            return 0;
        }
    };
}
