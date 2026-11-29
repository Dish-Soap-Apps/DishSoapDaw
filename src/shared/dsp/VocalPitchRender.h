#pragma once

#include "VocalPitchAnalysis.h"
#include "StretchRender.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cstddef>
#include <functional>
#include <vector>

namespace dishsoap::dsp::vocal
{
    inline constexpr int maximumRenderChannels = 256;
    inline constexpr int maximumRenderSamples = 500000000;
    inline constexpr std::size_t maximumRenderNotes = 100000;
    inline constexpr std::size_t maximumRenderControlPoints = 2000000;
    inline constexpr std::size_t maximumRenderProtectedSpans = 200000;

    struct CorrectionPoint
    {
        double seconds = 0.0;
        float pitchSemitones = 0.0f;
        float formantSemitones = 0.0f;
        float gainDb = 0.0f;
    };

    struct ProtectedSpan
    {
        double startSeconds = 0.0;
        double endSeconds = 0.0;
    };

    struct RenderOptions
    {
        int controlBlockSamples = 128;
        double parameterSmoothingMs = 18.0;
        double protectionCrossfadeMs = 8.0;
        // Human-reviewed offline correction uses the same responsive backend
        // window as preview; strong retention adapts from each note's measured
        // modulation profile instead of relying on a longer global window.
        double pitchAnalysisWindowMs = 32.0;
        double pitchIntervalMs = 8.0;
        // Offline worker callbacks only; omitted by existing render callers.
        std::function<bool()> shouldCancel;
        std::function<void (float)> progress;
    };

    // Renderer-facing counterpart of a persisted note edit. Keeping this in
    // shared DSP lets realtime preview and offline bounce consume the exact
    // same immutable plan without depending on the application model.
    struct NoteRenderEdit
    {
        int noteId = 0;
        bool useTarget = false;
        float targetMidi = 60.0f;
        float pitchCenter = 1.0f;
        float drift = 1.0f;
        float modulation = 1.0f;
        float formantSemitones = 0.0f;
        float gainDb = 0.0f;
        double timingOffsetSeconds = 0.0;
        float timingScale = 1.0f;
        float transition = 0.5f;
    };

    struct RenderPlanOptions
    {
        // Automatic correction is deliberately blocked for sources which the
        // analysis classified as review/unsuitable. An explicit manual edit
        // path may set this false while retaining sourceSafetyWarning.
        bool automaticEditing = true;
        double minimumTransitionMs = 5.0;
        double maximumTransitionMs = 80.0;
        double minimumTimeRatio = 0.25;
        double maximumTimeRatio = 4.0;
        StretchMode timingMode = StretchMode::poly;
    };

    struct ProtectedTimeSpan
    {
        double sourceStartSeconds = 0.0;
        double sourceEndSeconds = 0.0;
        double outputStartSeconds = 0.0;
        double outputEndSeconds = 0.0;
    };

    struct RenderPlan
    {
        std::vector<CorrectionPoint> correctionPoints;
        std::vector<ProtectedSpan> protectedSpans;
        std::vector<ProtectedTimeSpan> protectedTimeSpans;
        std::vector<WarpAnchor> timeAnchors;
        std::size_t matchedEdits = 0;
        std::size_t ignoredEdits = 0;
        std::size_t duplicateEdits = 0;
        bool invalidAnalysis = false;
        bool invalidOptions = false;
        bool invalidEdits = false;
        bool automaticEditingBlocked = false;
        bool sourceSafetyWarning = false;
        bool hasTimingEdits = false;
        bool invalidTimingMap = false;

        bool canRender() const noexcept
        {
            return ! invalidAnalysis && ! invalidOptions && ! invalidEdits
                && ! automaticEditingBlocked
                && ! invalidTimingMap;
        }
    };

    // Resolves stable note IDs, clamps all edit values, protects unpitched
    // spans, creates click-safe transition ramps, and converts timing edits into
    // a bounded monotonic source-to-output map. Conflicting/colliding timing
    // requests fail closed instead of being silently clamped into another edit.
    RenderPlan buildRenderPlan (const Analysis&, const std::vector<NoteRenderEdit>&,
                                double durationSeconds, RenderPlanOptions = {});

    // Offline, exact-length vocal pitch render. Correction points are linearly
    // interpolated and smoothed before reaching the formant-capable backend.
    // Protected consonant/sibilant spans crossfade to the sample-aligned source.
    juce::AudioBuffer<float> renderPitchEnvelope (
        const juce::AudioBuffer<float>& input,
        double sampleRate,
        const std::vector<CorrectionPoint>&,
        const std::vector<ProtectedSpan>& = {},
        RenderOptions = {});

    struct NoteEditRenderResult
    {
        juce::AudioBuffer<float> audio;
        RenderPlan plan;
        bool rendered = false;
        bool timingRenderFailed = false;
        bool invalidRenderOptions = false;
        bool cancelled = false;
    };

    // Production entry point shared by preview and bounce. A blocked plan
    // returns a sample-identical dry buffer and rendered == false.
    NoteEditRenderResult renderNoteEdits (
        const juce::AudioBuffer<float>& input,
        double sampleRate,
        const Analysis&,
        const std::vector<NoteRenderEdit>&,
        RenderPlanOptions = {},
        RenderOptions = {});
}
