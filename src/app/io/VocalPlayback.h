#pragma once

#include "VocalBackgroundWork.h"
#include "VocalEditorSession.h"

namespace dishsoap::vocal_playback_preview
{
    // Hearing the edits you just made, and hearing what they replaced.
    //
    // This is NOT the automatic-suggestion audition next to it: that one renders
    // a proposal the project has not accepted. This plays the clip's ACCEPTED
    // edits through `renderClipWindowNoteEdits` - the same production entry
    // point the arrangement and the exporter use - so what you hear here is
    // what the mix will do.
    //
    // Both modes start from the ORIGINAL decoded source, never from an
    // already-corrected buffer, so repeated listening cannot compound
    // corrections on top of each other.
    struct Request
    {
        std::shared_ptr<const VocalEditorSession::PreparedSource> source;
        std::shared_ptr<const dsp::vocal::Analysis> analysis;
        juce::ValueTree clip;   // detached copy, never the live model
        juce::String fingerprint;
        double start = 0, length = 0;
        bool edited = true;     // false plays the untouched source window
        // Whether this window actually has corrections to apply. renderNoteEdits
        // returns a sample-identical DRY buffer with rendered == false when a
        // plan is blocked, which is indistinguishable from "nothing to do"
        // unless the caller says which it expected.
        bool expectsCorrections = false;
    };

    struct Result
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 0;
        bool edited = true;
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
            return { {}, 0, request.edited,
                     "Vocal playback does not match its prepared source." };

        const auto& decoded = request.source->audio();
        const auto rate = request.source->rate();
        const auto end = (request.start + request.length) * rate;
        if (! std::isfinite (end) || end > decoded.getNumSamples() + .5)
            return { {}, 0, request.edited, "Vocal playback exceeds its source window." };

        const int first = (int) std::llround (request.start * rate);
        const int count = (int) std::llround (request.length * rate);
        if (count <= 0 || first < 0 || first > decoded.getNumSamples() - count)
            return { {}, 0, request.edited,
                     "Vocal playback has an empty or invalid source window." };

        juce::AudioBuffer<float> window (decoded.getNumChannels(), count);
        for (int ch = 0; ch < decoded.getNumChannels(); ++ch)
        {
            if (context.shouldCancel()) return {};
            window.copyFrom (ch, 0, decoded, ch, first, count);
        }

        // "Original" is the source window itself. Returning it untouched is the
        // point: it is the reference the edited version is compared against.
        if (! request.edited)
            return { std::move (window), rate, false, {} };

        dsp::vocal::RenderOptions options;
        options.shouldCancel = [&context] { return context.shouldCancel(); };
        options.progress = [&context] (float value) { context.report (value); };
        auto rendered = vocal_project::renderClipWindowNoteEdits (
            window, rate, request.clip, request.fingerprint, *request.analysis,
            request.start, {}, options);
        if (context.shouldCancel() || rendered.cancelled) return {};

        if (rendered.invalidRenderOptions
            || rendered.audio.getNumChannels() != window.getNumChannels()
            || rendered.audio.getNumSamples() != count)
            return { {}, 0, true, "The edited vocal could not be rendered safely." };

        // A blocked plan hands back a sample-identical DRY buffer. Playing that
        // as "edited" is the one wrong answer here - it looks exactly like the
        // edits doing nothing, so say it instead of implying it.
        if (request.expectsCorrections && ! rendered.rendered)
            return { {}, 0, true, rendered.timingRenderFailed
                     ? "Timing edits could not be rendered, so this would have played uncorrected."
                     : "These corrections could not be rendered, so this would have played uncorrected." };

        for (int ch = 0; ch < rendered.audio.getNumChannels(); ++ch)
            for (int i = 0; i < count; ++i)
            {
                if ((i & 8191) == 0 && context.shouldCancel()) return {};
                if (! std::isfinite (rendered.audio.getSample (ch, i)))
                    return { {}, 0, true, "The edited vocal produced invalid audio." };
            }
        return { std::move (rendered.audio), rate, true, {} };
    }
}
