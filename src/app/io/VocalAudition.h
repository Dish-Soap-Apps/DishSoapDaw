#pragma once

#include "VocalBackgroundWork.h"
#include "VocalEditorSession.h"

namespace dishsoap::vocal_audition
{
    struct Request
    {
        std::shared_ptr<const VocalEditorSession::PreparedSource> source;
        std::shared_ptr<const dsp::vocal::Analysis> analysis;
        juce::ValueTree clip; // detached, never the live model
        juce::String fingerprint;
        double start = 0, length = 0;
        vocal_project::AutomaticCorrectionOptions options;
    };

    struct Result
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 0;
        juce::String error;
    };

    inline Result render (const Request& request, vocal_background::Context& context)
    {
        if (context.shouldCancel()) return {};
        if (request.source == nullptr || request.analysis == nullptr
            || request.fingerprint != request.source->identity()
            || ! request.clip.hasType (ids::Clip)
            || ! std::isfinite (request.start) || ! std::isfinite (request.length)
            || request.start < 0 || request.length <= 0)
            return { {}, 0, "Automatic audition does not match its prepared source." };
        const auto& decoded = request.source->audio();
        const auto rate = request.source->rate();
        const auto end = (request.start + request.length) * rate;
        if (! std::isfinite (end) || end > decoded.getNumSamples() + .5)
            return { {}, 0, "Automatic audition exceeds its source window." };
        const int first = (int) std::llround (request.start * rate);
        const int count = (int) std::llround (request.length * rate);
        if (count <= 0 || first < 0 || first > decoded.getNumSamples() - count)
            return { {}, 0, "Automatic audition has an empty or invalid source window." };
        juce::AudioBuffer<float> window (decoded.getNumChannels(), count);
        for (int ch = 0; ch < decoded.getNumChannels(); ++ch)
        {
            if (context.shouldCancel()) return {};
            window.copyFrom (ch, 0, decoded, ch, first, count);
        }
        dsp::vocal::RenderOptions options;
        options.shouldCancel = [&context] { return context.shouldCancel(); };
        options.progress = [&context] (float value) { context.report (value); };
        auto result = vocal_project::previewAutomaticClipCorrections (
            window, rate, request.clip, request.fingerprint, *request.analysis,
            request.start, request.options, options);
        if (context.shouldCancel() || result.render.cancelled) return {};
        if (! result.ok() || result.render.audio.getNumChannels() != window.getNumChannels()
            || result.render.audio.getNumSamples() != count)
            return { {}, 0, result.correction.error.isNotEmpty() ? result.correction.error
                : "Automatic vocal audition could not be rendered safely." };
        for (int ch = 0; ch < result.render.audio.getNumChannels(); ++ch)
            for (int i = 0; i < count; ++i)
            {
                if ((i & 8191) == 0 && context.shouldCancel()) return {};
                if (! std::isfinite (result.render.audio.getSample (ch, i)))
                    return { {}, 0, "Automatic vocal audition produced invalid audio." };
            }
        return { std::move (result.render.audio), rate, {} };
    }
}
