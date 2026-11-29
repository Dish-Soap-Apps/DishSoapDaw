#pragma once

#include "VocalPitchAnalysis.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace dishsoap::dsp::vocal
{
    // Ground-truth note interval used by the offline corpus gate. Times are in
    // decoded-source seconds. A finite MIDI value makes the interval eligible
    // for pitch-accuracy scoring as well as voiced/unvoiced scoring.
    struct ReferenceNote
    {
        double startSeconds = 0.0;
        double endSeconds = 0.0;
        float midi = std::numeric_limits<float>::quiet_NaN();
    };

    // Voiced transition material with no single musical target. It contributes
    // to voicing precision/recall but is deliberately excluded from cents and
    // note-boundary scoring.
    struct ReferenceVoicedSpan
    {
        double startSeconds = 0.0;
        double endSeconds = 0.0;
    };

    struct ReferencePitchPoint
    {
        double seconds = 0.0;
        float midi = 0.0f;
    };

    struct ValidationReference
    {
        double startSeconds = 0.0;
        double endSeconds = 0.0;
        std::vector<ReferenceNote> notes;
        std::vector<ReferenceVoicedSpan> voicedOnly;
        std::vector<ReferencePitchPoint> pitchCurve;
    };

    struct ValidationOptions
    {
        double maximumBoundaryMatchSeconds = 0.25;
        float octaveToleranceCents = 80.0f;
    };

    struct ValidationReport
    {
        bool valid = false;
        int evaluatedFrames = 0;
        int truePositiveVoicedFrames = 0;
        int falsePositiveVoicedFrames = 0;
        int falseNegativeVoicedFrames = 0;
        int pitchComparedFrames = 0;
        int octaveErrorFrames = 0;
        int matchedNotes = 0;
        int missedNotes = 0;
        int extraNotes = 0;
        float voicedPrecision = 0.0f;
        float voicedRecall = 0.0f;
        float voicedF1 = 0.0f;
        float medianAbsoluteCents = 0.0f;
        float p95AbsoluteCents = 0.0f;
        float octaveErrorRate = 0.0f;
        float medianBoundaryErrorMs = 0.0f;
        float p95BoundaryErrorMs = 0.0f;
    };

    inline float validationPercentile (std::vector<float> values, float percentile)
    {
        if (values.empty()) return 0.0f;
        std::sort (values.begin(), values.end());
        const double position = std::clamp ((double) percentile, 0.0, 1.0)
            * (double) (values.size() - 1);
        const auto lower = (size_t) std::floor (position);
        const auto upper = (size_t) std::ceil (position);
        const float mix = (float) (position - (double) lower);
        return values[lower] + (values[upper] - values[lower]) * mix;
    }

    inline bool validReference (const ValidationReference& reference)
    {
        if (! std::isfinite (reference.startSeconds)
            || ! std::isfinite (reference.endSeconds)
            || reference.endSeconds <= reference.startSeconds)
            return false;

        double previousEnd = reference.startSeconds;
        for (const auto& note : reference.notes)
        {
            if (! std::isfinite (note.startSeconds) || ! std::isfinite (note.endSeconds)
                || note.startSeconds < reference.startSeconds
                || note.endSeconds > reference.endSeconds
                || note.endSeconds <= note.startSeconds
                || note.startSeconds < previousEnd)
                return false;
            previousEnd = note.endSeconds;
        }
        previousEnd = reference.startSeconds;
        for (const auto& span : reference.voicedOnly)
        {
            if (! std::isfinite (span.startSeconds) || ! std::isfinite (span.endSeconds)
                || span.startSeconds < reference.startSeconds
                || span.endSeconds > reference.endSeconds
                || span.endSeconds <= span.startSeconds
                || span.startSeconds < previousEnd)
                return false;
            previousEnd = span.endSeconds;
        }
        double previousPitchTime = reference.startSeconds;
        for (const auto& point : reference.pitchCurve)
        {
            if (! std::isfinite (point.seconds) || ! std::isfinite (point.midi)
                || point.seconds < reference.startSeconds
                || point.seconds > reference.endSeconds
                || point.seconds < previousPitchTime || point.midi <= 0.0f
                || point.midi > 127.0f)
                return false;
            previousPitchTime = point.seconds;
        }
        return true;
    }

    inline const ReferenceNote* referenceNoteAt (const ValidationReference& reference,
                                                  double seconds)
    {
        const auto found = std::lower_bound (reference.notes.begin(), reference.notes.end(),
            seconds, [] (const ReferenceNote& note, double time)
            {
                return note.endSeconds <= time;
            });
        if (found != reference.notes.end() && seconds >= found->startSeconds
            && seconds < found->endSeconds)
            return &*found;
        return nullptr;
    }

    inline bool isOctaveError (float cents, float tolerance)
    {
        const float absolute = std::abs (cents);
        if (absolute < 600.0f) return false;
        const float octaves = std::round (absolute / 1200.0f);
        return octaves >= 1.0f && std::abs (absolute - octaves * 1200.0f) <= tolerance;
    }

    inline bool referenceVoicedAt (const ValidationReference& reference, double seconds)
    {
        if (referenceNoteAt (reference, seconds) != nullptr) return true;
        const auto found = std::lower_bound (reference.voicedOnly.begin(),
            reference.voicedOnly.end(), seconds,
            [] (const ReferenceVoicedSpan& span, double time)
            {
                return span.endSeconds <= time;
            });
        return found != reference.voicedOnly.end() && seconds >= found->startSeconds
            && seconds < found->endSeconds;
    }

    inline float referencePitchAt (const ValidationReference& reference, double seconds,
                                   const ReferenceNote* containingNote)
    {
        constexpr double maximumContourGap = 0.06;
        if (! reference.pitchCurve.empty())
        {
            const auto right = std::lower_bound (reference.pitchCurve.begin(),
                reference.pitchCurve.end(), seconds,
                [] (const ReferencePitchPoint& point, double time)
                {
                    return point.seconds < time;
                });
            if (right == reference.pitchCurve.begin())
                return std::abs (right->seconds - seconds) <= maximumContourGap
                    ? right->midi : std::numeric_limits<float>::quiet_NaN();
            if (right == reference.pitchCurve.end())
            {
                const auto& last = reference.pitchCurve.back();
                return std::abs (last.seconds - seconds) <= maximumContourGap
                    ? last.midi : std::numeric_limits<float>::quiet_NaN();
            }
            const auto left = std::prev (right);
            if (seconds - left->seconds <= maximumContourGap
                && right->seconds - seconds <= maximumContourGap)
            {
                const double length = right->seconds - left->seconds;
                const float amount = length > 0.0
                    ? (float) ((seconds - left->seconds) / length) : 0.0f;
                return left->midi + (right->midi - left->midi) * amount;
            }
        }
        return containingNote != nullptr ? containingNote->midi
                                         : std::numeric_limits<float>::quiet_NaN();
    }

    inline ValidationReport validate (const Analysis& analysis,
                                      const ValidationReference& reference,
                                      ValidationOptions requested = {})
    {
        ValidationReport report;
        if (analysis.cancelled || ! validReference (reference)) return report;

        const auto options = ValidationOptions {
            std::clamp (requested.maximumBoundaryMatchSeconds, 0.0, 2.0),
            std::clamp (requested.octaveToleranceCents, 1.0f, 300.0f)
        };
        std::vector<float> centsErrors;
        for (const auto& frame : analysis.frames)
        {
            if (frame.seconds < reference.startSeconds || frame.seconds >= reference.endSeconds)
                continue;
            ++report.evaluatedFrames;
            const auto* truth = referenceNoteAt (reference, frame.seconds);
            const bool expectedVoiced = truth != nullptr
                || referenceVoicedAt (reference, frame.seconds);
            const bool detectedVoiced = frame.kind == FrameKind::voiced;
            if (expectedVoiced && detectedVoiced)
            {
                ++report.truePositiveVoicedFrames;
                const float expectedMidi = referencePitchAt (
                    reference, frame.seconds, truth);
                if (truth != nullptr && std::isfinite (expectedMidi)
                    && std::isfinite (frame.midi))
                {
                    const float cents = (frame.midi - expectedMidi) * 100.0f;
                    centsErrors.push_back (std::abs (cents));
                    ++report.pitchComparedFrames;
                    if (isOctaveError (cents, options.octaveToleranceCents))
                        ++report.octaveErrorFrames;
                }
            }
            else if (! expectedVoiced && detectedVoiced)
                ++report.falsePositiveVoicedFrames;
            else if (expectedVoiced)
                ++report.falseNegativeVoicedFrames;
        }

        const int precisionDenominator = report.truePositiveVoicedFrames
            + report.falsePositiveVoicedFrames;
        const int recallDenominator = report.truePositiveVoicedFrames
            + report.falseNegativeVoicedFrames;
        report.voicedPrecision = precisionDenominator > 0
            ? (float) report.truePositiveVoicedFrames / (float) precisionDenominator : 0.0f;
        report.voicedRecall = recallDenominator > 0
            ? (float) report.truePositiveVoicedFrames / (float) recallDenominator : 0.0f;
        report.voicedF1 = report.voicedPrecision + report.voicedRecall > 0.0f
            ? 2.0f * report.voicedPrecision * report.voicedRecall
                / (report.voicedPrecision + report.voicedRecall)
            : 0.0f;
        report.medianAbsoluteCents = validationPercentile (centsErrors, 0.5f);
        report.p95AbsoluteCents = validationPercentile (centsErrors, 0.95f);
        report.octaveErrorRate = report.pitchComparedFrames > 0
            ? (float) report.octaveErrorFrames / (float) report.pitchComparedFrames : 0.0f;

        // Match monotonic monophonic note streams one-to-one. Prefer temporal
        // overlap, then permit a bounded nearest-centre match for a detector
        // boundary that narrowly misses the annotation.
        std::vector<bool> detectedUsed (analysis.notes.size(), false);
        std::vector<float> boundaryErrorsMs;
        for (const auto& truth : reference.notes)
        {
            size_t best = analysis.notes.size();
            double bestOverlap = 0.0;
            double bestCentreDistance = std::numeric_limits<double>::infinity();
            const double truthCentre = (truth.startSeconds + truth.endSeconds) * 0.5;
            for (size_t index = 0; index < analysis.notes.size(); ++index)
            {
                if (detectedUsed[index]) continue;
                const auto& detected = analysis.notes[index];
                const double overlap = std::max (0.0,
                    std::min (truth.endSeconds, detected.endSeconds)
                    - std::max (truth.startSeconds, detected.startSeconds));
                const double centreDistance = std::abs (
                    (detected.startSeconds + detected.endSeconds) * 0.5 - truthCentre);
                if (overlap > bestOverlap + 1.0e-12
                    || (std::abs (overlap - bestOverlap) <= 1.0e-12
                        && centreDistance < bestCentreDistance))
                {
                    best = index;
                    bestOverlap = overlap;
                    bestCentreDistance = centreDistance;
                }
            }
            if (best == analysis.notes.size()
                || (bestOverlap <= 0.0
                    && bestCentreDistance > options.maximumBoundaryMatchSeconds))
            {
                ++report.missedNotes;
                continue;
            }
            detectedUsed[best] = true;
            ++report.matchedNotes;
            boundaryErrorsMs.push_back ((float) (1000.0 * std::abs (
                analysis.notes[best].startSeconds - truth.startSeconds)));
            boundaryErrorsMs.push_back ((float) (1000.0 * std::abs (
                analysis.notes[best].endSeconds - truth.endSeconds)));
        }
        report.extraNotes = (int) std::count (detectedUsed.begin(), detectedUsed.end(), false);
        report.medianBoundaryErrorMs = validationPercentile (boundaryErrorsMs, 0.5f);
        report.p95BoundaryErrorMs = validationPercentile (boundaryErrorsMs, 0.95f);
        report.valid = report.evaluatedFrames > 0;
        return report;
    }
}
