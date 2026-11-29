#pragma once

#include <vector>
#include <cmath>
#include <algorithm>

namespace dishsoap::dsp
{
    // A single-channel fractional delay line. prepare() allocates (off the
    // audio thread); write()/read() are bounded and allocation-free.
    //
    // read() linearly interpolates, so the delay time can be modulated
    // smoothly (chorus/flanger later) without zipper noise.
    class DelayLine
    {
    public:
        void prepare (int maxDelaySamples)
        {
            size = std::max (4, maxDelaySamples + 4);
            buffer.assign ((size_t) size, 0.0f);
            writePos = 0;
        }

        void reset() noexcept
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            writePos = 0;
        }

        void write (float x) noexcept
        {
            buffer[(size_t) writePos] = x;
            writePos = (writePos + 1) % size;
        }

        // Read `delaySamples` (fractional) behind the most recent write.
        // Index space runs older -> newer, so the target sits between
        // floor(readPos) and the NEXT (newer) index, weighted by frac.
        // (The old version interpolated toward the older neighbour — a mirrored
        // fractional error that added wobble under modulated reads.)
        float read (float delaySamples) const noexcept
        {
            delaySamples = std::clamp (delaySamples, 0.0f, (float) (size - 1));
            const float readPos = (float) writePos - 1.0f - delaySamples;
            const float fl   = std::floor (readPos);
            const float frac = readPos - fl;
            const int i0 = wrap ((int) fl);
            const int i1 = wrap ((int) fl + 1);
            return buffer[(size_t) i0] * (1.0f - frac) + buffer[(size_t) i1] * frac;
        }

        // 4-point Catmull-Rom read — noticeably smoother than linear when the
        // delay time is being MODULATED (chorus, tape wow/flutter, FDN line
        // modulation), where linear interpolation acts as a time-varying lowpass
        // and adds grit.
        float readCubic (float delaySamples) const noexcept
        {
            delaySamples = std::clamp (delaySamples, 1.0f, (float) (size - 3));
            const float readPos = (float) writePos - 1.0f - delaySamples;
            const float fl = std::floor (readPos);
            const float t  = readPos - fl;                  // 0..1 toward the newer sample
            const int   i  = (int) fl;

            const float ym1 = buffer[(size_t) wrap (i - 1)];
            const float y0  = buffer[(size_t) wrap (i)];
            const float y1  = buffer[(size_t) wrap (i + 1)];
            const float y2  = buffer[(size_t) wrap (i + 2)];

            const float c1 = 0.5f * (y1 - ym1);
            const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
            const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
            return ((c3 * t + c2) * t + c1) * t + y0;
        }

    private:
        int wrap (int i) const noexcept
        {
            i %= size;
            return i < 0 ? i + size : i;
        }

        std::vector<float> buffer;
        int size = 0;
        int writePos = 0;
    };
}
