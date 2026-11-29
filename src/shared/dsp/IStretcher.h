#pragma once

#include <memory>

namespace dishsoap::dsp
{
    // A backend-agnostic time-stretch / pitch-shift engine.
    //
    // Time and pitch are INDEPENDENT: the time-stretch ratio is governed by how
    // many output frames you ask for relative to the input frames you feed
    // (ratio = outCount / inCount), while pitch is set separately. This lets the
    // same object serve real-time tempo-follow (per block: pick in/out counts to
    // hit the tempo ratio) and offline bounce (process whole buffers).
    //
    // The default backend is Signalsmith Stretch (MIT). Keeping call sites behind
    // this interface means a different/offline-HQ backend (e.g. Rubber Band) can
    // be swapped in without touching the engine; keep the engine-facing contract stable.
    //
    // Threading: reset() allocates and must run OFF the audio thread. process()
    // is real-time safe once reset.
    class IStretcher
    {
    public:
        virtual ~IStretcher() = default;

        // Prepare for up to `channels` channels at `sampleRate`. Allocates.
        virtual void reset (double sampleRate, int channels) = 0;

        // Independent pitch shift. 1.0 = none; 2.0 = up an octave; 0.5 = down one.
        virtual void setPitchScale (double factor) = 0;

        // Latency the backend introduces, for delay compensation (PDC). Stretchers
        // are not zero-latency, so warped tracks must be compensated against dry
        // ones or they drift out of sync.
        virtual int inputLatency()  const = 0;
        virtual int outputLatency() const = 0;

        // Consume `inCount` input frames and produce `outCount` output frames; the
        // time-stretch ratio is outCount/inCount. `in`/`out` are arrays of channel
        // pointers (in[ch][frame]); pass the channel count used in reset().
        virtual void process (const float* const* in,  int inCount,
                              float* const* out, int outCount) = 0;
    };

    // The default real-time backend (Signalsmith Stretch, MIT).
    std::unique_ptr<IStretcher> makeSignalsmithStretcher();
}
