#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace dishsoap::midi_sync
{
    // MIDI Song Position Pointer is counted in sixteenth notes ("MIDI beats"),
    // not quarter notes. It is a 14-bit value on the wire.
    inline int songPositionFromQuarter (double quarter) noexcept
    {
        if (! std::isfinite (quarter)) return 0;
        return std::clamp ((int) std::llround (std::max (0.0, quarter) * 4.0),
                           0, 0x3fff);
    }

    struct LocateCommand
    {
        int songPosition = 0;
        bool useContinue = false;
    };

    inline LocateCommand locateCommand (double quarter) noexcept
    {
        const int position = songPositionFromQuarter (quarter);
        return { position, position != 0 };
    }

    // MIDI Clock is always 24 pulses per quarter note.
    inline double clockIntervalMs (double bpm) noexcept
    {
        const double safeBpm = std::clamp (std::isfinite (bpm) ? bpm : 120.0,
                                           20.0, 300.0);
        return 60000.0 / (safeBpm * 24.0);
    }

    // A slave cannot infer a transport jump from Clock alone. Compare the
    // observed musical movement with the movement expected over wall time;
    // ordinary 30 Hz UI publication stays well inside this tolerance, while a
    // seek or cycle wrap causes a fresh Stop/SPP/Continue locate sequence.
    inline bool isDiscontinuity (double previousQuarter, double currentQuarter,
                                 double elapsedMs, double bpm) noexcept
    {
        if (! std::isfinite (previousQuarter) || ! std::isfinite (currentQuarter)
            || elapsedMs < 0.0)
            return true;

        const double expected = std::max (0.0, elapsedMs) * std::clamp (bpm, 20.0, 300.0)
                                / 60000.0;
        const double observed = currentQuarter - previousQuarter;
        return observed < -0.075 || std::abs (observed - expected) > 0.5;
    }

    struct ClockEstimate
    {
        double bpm = 0.0;
        double confidence = 0.0;
        int intervals = 0;
        bool locked = false;
    };

    // A small robust PLL front-end for incoming Clock. Median-centred rejection
    // removes USB scheduling spikes; the surviving mean keeps the display from
    // stepping by whole BPM values. It is message-thread state, fed by a FIFO
    // from the MIDI callback.
    class ClockFollower
    {
    public:
        void reset() noexcept
        {
            count = 0;
            writeIndex = 0;
            lastClockMs = -1.0;
            estimate = {};
        }

        ClockEstimate pushClock (double timestampMs) noexcept
        {
            if (! std::isfinite (timestampMs)) return estimate;
            if (lastClockMs < 0.0)
            {
                lastClockMs = timestampMs;
                return estimate;
            }

            const double interval = timestampMs - lastClockMs;
            if (interval < 2.0) return estimate; // duplicate/bogus packet
            lastClockMs = timestampMs;
            if (interval > 150.0)
            {
                count = 0;       // a gap is a new lock acquisition
                writeIndex = 0;
                estimate = {};
                return estimate;
            }

            intervals[(size_t) writeIndex] = interval;
            writeIndex = (writeIndex + 1) % capacity;
            count = std::min (count + 1, capacity);

            std::array<double, capacity> ordered {};
            for (int i = 0; i < count; ++i)
                ordered[(size_t) i] = intervals[(size_t) i];
            std::sort (ordered.begin(), ordered.begin() + count);
            const double median = ordered[(size_t) (count / 2)];

            double sum = 0.0;
            double squareError = 0.0;
            int accepted = 0;
            for (int i = 0; i < count; ++i)
            {
                const double value = intervals[(size_t) i];
                if (value < median * 0.8 || value > median * 1.2)
                    continue;
                sum += value;
                ++accepted;
            }
            if (accepted == 0) return estimate;
            const double mean = sum / accepted;
            for (int i = 0; i < count; ++i)
            {
                const double value = intervals[(size_t) i];
                if (value >= median * 0.8 && value <= median * 1.2)
                    squareError += (value - mean) * (value - mean);
            }
            const double variation = std::sqrt (squareError / accepted) / mean;

            estimate.bpm = std::clamp (60000.0 / (mean * 24.0), 20.0, 300.0);
            estimate.intervals = accepted;
            estimate.confidence = std::clamp ((accepted / 24.0) * (1.0 - variation * 8.0),
                                               0.0, 1.0);
            estimate.locked = accepted >= 12 && estimate.confidence >= 0.4;
            return estimate;
        }

        bool hasTimedOut (double nowMs, double timeoutMs = 750.0) const noexcept
        {
            return lastClockMs >= 0.0 && nowMs - lastClockMs > timeoutMs;
        }

        double lastClockTimestampMs() const noexcept { return lastClockMs; }

        ClockEstimate current() const noexcept { return estimate; }

    private:
        static constexpr int capacity = 48;
        std::array<double, capacity> intervals {};
        int count = 0;
        int writeIndex = 0;
        double lastClockMs = -1.0;
        ClockEstimate estimate;
    };

    struct MtcTimecode
    {
        int hours = 0;
        int minutes = 0;
        int seconds = 0;
        int frames = 0;
        int rateIndex = 3; // 0=24, 1=25, 2=29.97 DF, 3=30
    };

    struct MtcEstimate
    {
        MtcTimecode timecode;
        int coherentCycles = 0;
        bool valid = false;
        bool locked = false;
    };

    inline std::array<int, 8> quarterFrameNibbles (MtcTimecode tc) noexcept
    {
        return { tc.frames & 0x0f,
                 (tc.frames >> 4) & 0x01,
                 tc.seconds & 0x0f,
                 (tc.seconds >> 4) & 0x03,
                 tc.minutes & 0x0f,
                 (tc.minutes >> 4) & 0x03,
                 tc.hours & 0x0f,
                 ((tc.hours >> 4) & 0x01) | ((tc.rateIndex & 0x03) << 1) };
    }

    // Forward-running MTC quarter-frame decoder. A receiver may attach in the
    // middle of an eight-message cycle, so it waits for type 0, rejects gaps or
    // reordering, and requires two coherent cycles before declaring transport
    // lock. Reverse MTC requires a separate reverse-playback engine and is
    // intentionally not misreported as supported.
    class MtcQuarterFrameDecoder
    {
    public:
        void reset() noexcept
        {
            pieces.fill (0);
            expectedSequence = -1;
            seenMask = 0;
            coherentCycles = 0;
            estimate = {};
        }

        MtcEstimate push (int sequence, int value) noexcept
        {
            if (sequence < 0 || sequence > 7 || value < 0 || value > 15)
                return loseLock();

            if (expectedSequence < 0)
            {
                if (sequence != 0) return estimate;
                seenMask = 0;
            }
            else if (sequence != expectedSequence)
            {
                loseLock();
                if (sequence != 0) return estimate;
                seenMask = 0;
            }

            if (sequence == 0) seenMask = 0;
            pieces[(size_t) sequence] = value;
            seenMask |= 1 << sequence;
            expectedSequence = (sequence + 1) & 7;
            if (sequence != 7 || seenMask != 0xff)
                return estimate;

            MtcTimecode tc;
            tc.frames = pieces[0] | ((pieces[1] & 0x01) << 4);
            tc.seconds = pieces[2] | ((pieces[3] & 0x03) << 4);
            tc.minutes = pieces[4] | ((pieces[5] & 0x03) << 4);
            tc.hours = pieces[6] | ((pieces[7] & 0x01) << 4);
            tc.rateIndex = (pieces[7] >> 1) & 0x03;
            const int nominalFps = tc.rateIndex == 0 ? 24
                                 : tc.rateIndex == 1 ? 25 : 30;
            if (tc.hours > 23 || tc.minutes > 59 || tc.seconds > 59
                || tc.frames >= nominalFps)
                return loseLock();

            ++coherentCycles;
            estimate.timecode = tc;
            estimate.coherentCycles = coherentCycles;
            estimate.valid = true;
            estimate.locked = coherentCycles >= 2;
            return estimate;
        }

    private:
        MtcEstimate loseLock() noexcept
        {
            expectedSequence = -1;
            seenMask = 0;
            coherentCycles = 0;
            estimate = {};
            return estimate;
        }

        std::array<int, 8> pieces {};
        int expectedSequence = -1;
        int seenMask = 0;
        int coherentCycles = 0;
        MtcEstimate estimate;
    };
}
