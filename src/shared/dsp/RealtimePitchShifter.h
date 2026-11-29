#pragma once

#include <memory>

namespace dishsoap::dsp
{
    // Low-latency Signalsmith wrapper for continuous insert effects. The heavy
    // FFT implementation lives in the .cpp; prepare() allocates, process() does
    // not. Pitch and formants can be changed between process calls.
    class RealtimePitchShifter
    {
    public:
        RealtimePitchShifter();
        ~RealtimePitchShifter();
        RealtimePitchShifter (RealtimePitchShifter&&) noexcept;
        RealtimePitchShifter& operator= (RealtimePitchShifter&&) noexcept;

        void prepare (double sampleRate, int channels);
        void prepare (double sampleRate, int channels,
                      double analysisWindowMs, double intervalMs);
        // The engine does its transform once per interval, all in the block
        // that crosses the boundary. Several shifters prepared alike cross it
        // together and their cost lands in one host block. `frameOffset`
        // (0 to 1 of an interval) moves this shifter's boundary, so a group
        // given 0, 1/N, 2/N... spreads the work out. The latency and the
        // sound are unchanged; reset() keeps the offset.
        void prepareStaggered (double sampleRate, int channels, double frameOffset);
        void reset() noexcept;
        void setPitchSemitones (float semitones) noexcept;
        void setFormantSemitones (float semitones) noexcept;
        int latencySamples() const noexcept;
        void process (const float* const* input, float* const* output, int samples) noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
