#include "dsp/RealtimePitchShifter.h"
#include <cstring>
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace dishsoap::dsp
{
    struct RealtimePitchShifter::Impl
    {
        // Signalsmith otherwise seeds phase randomisation from std::random_device,
        // which makes two offline bounces of the same edit differ. A fixed seed
        // preserves repeatable exports while retaining the backend's decorrelation.
        signalsmith::stretch::SignalsmithStretch<float> stretch { 0x44534850L };
        int channels = 0;
        int latency = 0;
        int interval = 0;
        int staggerSamples = 0;   // silence run through after a reset to move the frame boundary

        void applyStagger() noexcept
        {
            float silence[2][128] {};
            float discarded[2][128];
            const float* inputs[2] { silence[0], silence[1] };
            float* outputs[2] { discarded[0], discarded[1] };
            for (int left = staggerSamples; left > 0; left -= 128)
            {
                const int count = std::min (128, left);
                stretch.process (inputs, count, outputs, count);
            }
        }
    };

    RealtimePitchShifter::RealtimePitchShifter() : impl (std::make_unique<Impl>()) {}
    RealtimePitchShifter::~RealtimePitchShifter() = default;
    RealtimePitchShifter::RealtimePitchShifter (RealtimePitchShifter&&) noexcept = default;
    RealtimePitchShifter& RealtimePitchShifter::operator= (RealtimePitchShifter&&) noexcept = default;

    void RealtimePitchShifter::prepare (double sampleRate, int channels)
    {
        prepare (sampleRate, channels, 32.0, 8.0);
    }

    void RealtimePitchShifter::prepare (
        double sampleRate, int channels,
        double analysisWindowMs, double intervalMs)
    {
        impl->channels = std::clamp (channels, 1, 2);
        analysisWindowMs = std::clamp (
            std::isfinite (analysisWindowMs) ? analysisWindowMs : 32.0,
            16.0, 250.0);
        intervalMs = std::clamp (
            std::isfinite (intervalMs) ? intervalMs : 8.0,
            4.0, analysisWindowMs * 0.5);
        const int block = std::max (512, (int) std::lround (
            sampleRate * analysisWindowMs * 0.001));
        const int interval = std::clamp ((int) std::lround (
            sampleRate * intervalMs * 0.001), 128, block / 2);
        // Prime the selected FFT backend with a throwaway engine before configuring
        // the audible one. Resetting the audible engine would not rewind its random
        // phase generator, while a separate fixed-seed engine leaves every real
        // render at the identical initial state.
        signalsmith::stretch::SignalsmithStretch<float> warmup { 0x44534850L };
        warmup.configure (impl->channels, block, interval, false);
        const int primeSamples = block + warmup.inputLatency() + warmup.outputLatency();
        std::vector<float> zero ((size_t) primeSamples, 0.0f);
        std::vector<float> discarded ((size_t) primeSamples * 2, 0.0f);
        std::array<const float*, 2> inputs { zero.data(), zero.data() };
        std::array<float*, 2> outputs {
            discarded.data(), discarded.data() + primeSamples };
        warmup.process (inputs.data(), primeSamples, outputs.data(), primeSamples);

        impl->stretch.configure (impl->channels, block, interval, false);
        impl->latency = impl->stretch.inputLatency() + impl->stretch.outputLatency();
        impl->interval = interval;
        impl->staggerSamples = 0;
    }

    void RealtimePitchShifter::prepareStaggered (double sampleRate, int channels, double frameOffset)
    {
        prepare (sampleRate, channels);
        impl->staggerSamples = (int) std::lround (std::clamp (frameOffset, 0.0, 1.0) * (double) impl->interval)
                                   % std::max (1, impl->interval);
        impl->applyStagger();
    }

    void RealtimePitchShifter::reset() noexcept
    {
        impl->stretch.reset();
        impl->applyStagger();
    }

    void RealtimePitchShifter::setPitchSemitones (float semitones) noexcept
    {
        impl->stretch.setTransposeSemitones (semitones);
    }

    void RealtimePitchShifter::setFormantSemitones (float semitones) noexcept
    {
        // compensatePitch=true preserves the source envelope at zero, then the
        // multiplier applies a deliberate independent formant shift.
        impl->stretch.setFormantSemitones (semitones, true);
    }

    int RealtimePitchShifter::latencySamples() const noexcept
    {
        return impl->latency;
    }

    void RealtimePitchShifter::process (const float* const* input, float* const* output,
                                        int samples) noexcept
    {
        if (samples <= 0 || impl->channels <= 0)
            return;
        impl->stretch.process (input, samples, output, samples);
    }
}
