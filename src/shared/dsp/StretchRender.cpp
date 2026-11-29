#include "dsp/StretchRender.h"
#include "dsp/Resampler.h"

#include <cstring>
#include <signalsmith-stretch/signalsmith-stretch.h>

#include <cmath>
#include <vector>

namespace dishsoap::dsp
{
    namespace
    {
        constexpr long offlineStretchSeed = 0x44535452L;
    }

    const char* stretchModeName (StretchMode mode) noexcept
    {
        switch (mode)
        {
            case StretchMode::beats:   return "Beats";
            case StretchMode::texture: return "Texture";
            case StretchMode::tape:    return "Tape";
            case StretchMode::poly:    return "Poly";
        }
        return "Poly";
    }

    StretchMode stretchModeFromIndex (int index) noexcept
    {
        return static_cast<StretchMode> (juce::jlimit (0, 3, index));
    }

    static juce::AudioBuffer<float> renderTape (const juce::AudioBuffer<float>& in,
                                                 double timeRatio)
    {
        const int sourceChannels = in.getNumChannels();
        const int channels = juce::jmax (1, sourceChannels);
        const int inputSamples = in.getNumSamples();
        const int outputSamples = juce::jmax (0, (int) std::llround ((double) inputSamples * timeRatio));
        juce::AudioBuffer<float> out (channels, outputSamples);
        out.clear();
        if (sourceChannels <= 0 || inputSamples <= 0 || outputSamples <= 0) return out;

        // Random-access windowed-sinc interpolation makes this deterministic,
        // channel-aligned and substantially cleaner than linear varispeed.
        SincInterpolator interpolator;
        for (int channel = 0; channel < channels; ++channel)
        {
            const auto* source = in.getReadPointer (channel);
            auto* destination = out.getWritePointer (channel);
            for (int sample = 0; sample < outputSamples; ++sample)
                destination[sample] = interpolator.read (
                    source, inputSamples, (double) sample / timeRatio);
        }
        return out;
    }

    static void configure (signalsmith::stretch::SignalsmithStretch<float>& stretch,
                           StretchMode mode, int channels, double sampleRate)
    {
        if (mode == StretchMode::beats)
        {
            const int block = juce::jmax (256, (int) std::llround (sampleRate * 0.048));
            const int interval = juce::jmax (64, (int) std::llround (sampleRate * 0.012));
            stretch.configure (channels, block, interval, false);
        }
        else if (mode == StretchMode::texture)
        {
            const int block = juce::jmax (1024, (int) std::llround (sampleRate * 0.240));
            const int interval = juce::jmax (256, (int) std::llround (sampleRate * 0.060));
            stretch.configure (channels, block, interval, false);
        }
        else
        {
            stretch.presetDefault (channels, (float) sampleRate);
        }
    }

    juce::AudioBuffer<float> renderStretch (const juce::AudioBuffer<float>& in,
                                            double sampleRate,
                                            double timeRatio,
                                            double pitchSemitones,
                                            StretchMode mode,
                                            bool preserveFormants)
    {
        timeRatio = juce::jlimit (0.1, 10.0, timeRatio);
        if (mode == StretchMode::tape)
            return renderTape (in, timeRatio);

        const int sourceChannels = in.getNumChannels();
        const int ch = juce::jmax (1, sourceChannels);
        const int n  = in.getNumSamples();
        const int m  = (int) std::llround ((double) n * timeRatio);

        juce::AudioBuffer<float> out (ch, juce::jmax (0, m));
        out.clear();
        if (sourceChannels <= 0 || n <= 0 || m <= 0)
            return out;

        signalsmith::stretch::SignalsmithStretch<float> stretch { offlineStretchSeed };
        configure (stretch, mode, ch, sampleRate);
        if (pitchSemitones != 0.0)
            stretch.setTransposeSemitones ((float) pitchSemitones);
        if (preserveFormants && pitchSemitones != 0.0)
            stretch.setFormantSemitones (0.0f, true);

        // exact() does the seek/process/flush dance internally for a clean
        // fixed-length render (no output pre-roll to trim).
        stretch.exact (in.getArrayOfReadPointers(),  n,
                       out.getArrayOfWritePointers(), m);
        return out;
    }

    juce::AudioBuffer<float> renderTimeMap (const juce::AudioBuffer<float>& in,
                                            double sampleRate,
                                            const std::vector<WarpAnchor>& anchors,
                                            StretchMode mode)
    {
        const int channels = juce::jmax (1, in.getNumChannels());
        if (sampleRate <= 0.0 || in.getNumChannels() <= 0
            || in.getNumSamples() <= 0 || anchors.size() < 2)
            return juce::AudioBuffer<float> (channels, 0);

        std::vector<WarpAnchor> clean;
        clean.reserve (anchors.size());
        for (auto a : anchors)
        {
            a.sourceSeconds = juce::jlimit (0.0, in.getNumSamples() / sampleRate,
                                            a.sourceSeconds);
            a.outputSeconds = juce::jmax (0.0, a.outputSeconds);
            if (! std::isfinite (a.sourceSeconds) || ! std::isfinite (a.outputSeconds))
                continue;
            if (! clean.empty()
                && (a.sourceSeconds <= clean.back().sourceSeconds + 1.0e-8
                    || a.outputSeconds <= clean.back().outputSeconds + 1.0e-8))
                continue;
            clean.push_back (a);
        }
        if (clean.size() < 2)
            return juce::AudioBuffer<float> (channels, 0);

        const int outputSamples = juce::jmax (0, (int) std::llround (
            clean.back().outputSeconds * sampleRate));
        juce::AudioBuffer<float> out (channels, outputSamples);
        out.clear();

        auto outputAtSource = [&clean] (double sourceSeconds)
        {
            for (size_t i = 0; i + 1 < clean.size(); ++i)
                if (sourceSeconds <= clean[i + 1].sourceSeconds)
                {
                    const double span = clean[i + 1].sourceSeconds - clean[i].sourceSeconds;
                    const double f = span > 1.0e-12
                        ? (sourceSeconds - clean[i].sourceSeconds) / span : 0.0;
                    return clean[i].outputSeconds
                         + f * (clean[i + 1].outputSeconds - clean[i].outputSeconds);
                }
            return clean.back().outputSeconds;
        };

        if (mode != StretchMode::tape)
        {
            signalsmith::stretch::SignalsmithStretch<float> stretch { offlineStretchSeed };
            configure (stretch, mode, channels, sampleRate);
            const double firstSource = clean[1].sourceSeconds - clean[0].sourceSeconds;
            const double firstOutput = clean[1].outputSeconds - clean[0].outputSeconds;
            const double firstPlaybackRate = firstSource / firstOutput;
            const int seekSamples = juce::jmax (1, (int) std::ceil (
                stretch.outputSeekLength ((float) firstPlaybackRate)));

            // Very short sounds cannot prime Signalsmith's analysis window.
            // Preserve the exact endpoint with the established whole-buffer
            // path instead of returning the silence `exact()` uses to signal
            // insufficient input.
            if (seekSamples >= in.getNumSamples())
                return renderStretch (in, sampleRate,
                    clean.back().outputSeconds / clean.back().sourceSeconds, 0.0, mode);

            stretch.outputSeek (in.getArrayOfReadPointers(), seekSamples);
            const double seekSeconds = seekSamples / sampleRate;
            const double seekOutput = outputAtSource (seekSeconds);

            std::vector<double> boundaries { seekSeconds };
            for (const auto& anchor : clean)
                if (anchor.sourceSeconds > seekSeconds + 1.0e-9
                    && anchor.sourceSeconds < clean.back().sourceSeconds - 1.0e-9)
                    boundaries.push_back (anchor.sourceSeconds);
            boundaries.push_back (clean.back().sourceSeconds);

            int written = 0;
            double finalPlaybackRate = firstPlaybackRate;
            for (size_t i = 0; i + 1 < boundaries.size(); ++i)
            {
                const int sourceA = juce::jlimit (seekSamples, in.getNumSamples(),
                    (int) std::llround (boundaries[i] * sampleRate));
                const int sourceB = juce::jlimit (sourceA, in.getNumSamples(),
                    (int) std::llround (boundaries[i + 1] * sampleRate));
                const int targetWritten = juce::jlimit (written, outputSamples,
                    (int) std::llround ((outputAtSource (boundaries[i + 1]) - seekOutput)
                                        * sampleRate));
                const int inputCount = sourceB - sourceA;
                const int outputCount = targetWritten - written;
                if (inputCount <= 0 || outputCount <= 0) continue;

                std::vector<const float*> inputPointers ((size_t) channels);
                std::vector<float*> outputPointers ((size_t) channels);
                for (int ch = 0; ch < channels; ++ch)
                {
                    inputPointers[(size_t) ch] = in.getReadPointer (ch, sourceA);
                    outputPointers[(size_t) ch] = out.getWritePointer (ch, written);
                }
                stretch.process (inputPointers.data(), inputCount,
                                 outputPointers.data(), outputCount);
                finalPlaybackRate = (double) inputCount / (double) outputCount;
                written = targetWritten;
            }

            const int remaining = outputSamples - written;
            if (remaining > 0)
            {
                std::vector<float*> outputPointers ((size_t) channels);
                for (int ch = 0; ch < channels; ++ch)
                    outputPointers[(size_t) ch] = out.getWritePointer (ch, written);
                stretch.flush (outputPointers.data(), remaining, (float) finalPlaybackRate);
            }
            return out;
        }

        for (size_t i = 0; i + 1 < clean.size(); ++i)
        {
            const int sourceA = juce::jlimit (0, in.getNumSamples(), (int) std::llround (
                clean[i].sourceSeconds * sampleRate));
            const int sourceB = juce::jlimit (sourceA + 1, in.getNumSamples(), (int) std::llround (
                clean[i + 1].sourceSeconds * sampleRate));
            const int outputA = juce::jlimit (0, outputSamples, (int) std::llround (
                clean[i].outputSeconds * sampleRate));
            const int outputB = juce::jlimit (outputA + 1, outputSamples, (int) std::llround (
                clean[i + 1].outputSeconds * sampleRate));
            if (sourceB <= sourceA || outputB <= outputA)
                continue;

            juce::AudioBuffer<float> inputPart (channels, sourceB - sourceA);
            inputPart.clear();
            for (int ch = 0; ch < channels; ++ch)
                inputPart.copyFrom (ch, 0, in, juce::jmin (ch, in.getNumChannels() - 1),
                                    sourceA, sourceB - sourceA);

            const double ratio = (double) (outputB - outputA) / (double) (sourceB - sourceA);
            auto rendered = renderStretch (inputPart, sampleRate, ratio, 0.0, mode);
            const int count = juce::jmin (outputB - outputA, rendered.getNumSamples());
            for (int ch = 0; ch < channels; ++ch)
                out.copyFrom (ch, outputA, rendered, ch, 0, count);
        }

        // Independent Tape segments can disagree by one sample at a boundary.
        // A very short splice removes that click without moving the marker or
        // changing the exact output length.
        constexpr int splice = 32;
        for (size_t i = 1; i + 1 < clean.size(); ++i)
        {
            const int boundary = (int) std::llround (clean[i].outputSeconds * sampleRate);
            const int radius = juce::jmin (splice, boundary, outputSamples - boundary);
            if (radius < 2) continue;
            for (int ch = 0; ch < channels; ++ch)
            {
                auto* data = out.getWritePointer (ch);
                const float left = data[boundary - radius];
                const float right = data[boundary + radius - 1];
                for (int j = 0; j < radius * 2; ++j)
                {
                    const float t = (float) j / (float) (radius * 2 - 1);
                    const float window = std::sin (juce::MathConstants<float>::pi * t);
                    const int p = boundary - radius + j;
                    const float bridge = left + (right - left) * t;
                    data[p] = data[p] * (1.0f - 0.18f * window)
                            + bridge * (0.18f * window);
                }
            }
        }
        return out;
    }

    juce::AudioBuffer<float> renderPitchShift (const juce::AudioBuffer<float>& in,
                                               double sampleRate,
                                               double pitchSemitones,
                                               bool preserveFormants,
                                               StretchMode mode)
    {
        // Tape is a time-mode, not a useful length-preserving pitch algorithm;
        // choose the balanced spectral configuration if it arrives here.
        if (mode == StretchMode::tape) mode = StretchMode::poly;
        return renderStretch (in, sampleRate, 1.0, pitchSemitones, mode, preserveFormants);
    }
}
