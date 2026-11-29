#pragma once

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    struct PluginChainReorder
    {
        static int insertionIndex (int cardTop, int bucketTop, int step, int count)
        {
            if (count <= 1 || step <= 0)
                return 0;
            const double slot = (double) (cardTop - bucketTop) / (double) step;
            return std::clamp ((int) std::lround (slot), 0, count - 1);
        }

        static int markerY (int bucketTop, int step, int insertion)
        {
            return bucketTop + std::max (0, insertion) * step - 3;
        }

        static int clippedCardTop (int pointerY, int grabOffsetY, int rowHeight,
                                   int visibleTop, int visibleBottom,
                                   int bucketTop, int step, int count)
        {
            const int lastBucketTop = bucketTop + std::max (0, count - 1) * step;
            const int lower = std::max (bucketTop, visibleTop);
            const int upper = std::min (lastBucketTop,
                                        std::max (visibleTop, visibleBottom - rowHeight));
            if (upper < lower)
                return std::clamp (pointerY - grabOffsetY, bucketTop, lastBucketTop);
            return std::clamp (pointerY - grabOffsetY, lower, upper);
        }
    };
}
