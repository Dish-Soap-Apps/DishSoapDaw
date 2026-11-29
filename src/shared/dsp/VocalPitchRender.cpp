#include "dsp/VocalPitchRender.h"

#include "dsp/RealtimePitchShifter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <set>
#include <unordered_map>

namespace dishsoap::dsp::vocal
{
    namespace
    {
        bool sameDoubleIdentity (double left, double right) noexcept
        {
            std::uint64_t leftBits = 0;
            std::uint64_t rightBits = 0;
            static_assert (sizeof (leftBits) == sizeof (left));
            static_assert (sizeof (rightBits) == sizeof (right));
            std::memcpy (&leftBits, &left, sizeof (left));
            std::memcpy (&rightBits, &right, sizeof (right));
            return leftBits == rightBits;
        }

        std::vector<CorrectionPoint> cleanPoints (std::vector<CorrectionPoint> points,
                                                   double duration)
        {
            points.erase (std::remove_if (points.begin(), points.end(), [] (const auto& point)
            {
                return ! std::isfinite (point.seconds)
                    || ! std::isfinite (point.pitchSemitones)
                    || ! std::isfinite (point.formantSemitones)
                    || ! std::isfinite (point.gainDb);
            }), points.end());
            for (auto& point : points)
            {
                point.seconds = std::clamp (point.seconds, 0.0, duration);
                point.pitchSemitones = std::clamp (point.pitchSemitones, -36.0f, 36.0f);
                point.formantSemitones = std::clamp (point.formantSemitones, -12.0f, 12.0f);
                point.gainDb = std::clamp (point.gainDb, -60.0f, 24.0f);
            }
            std::stable_sort (points.begin(), points.end(), [] (const auto& left, const auto& right)
            {
                return left.seconds < right.seconds;
            });
            std::vector<CorrectionPoint> unique;
            for (const auto& point : points)
                if (! unique.empty() && std::abs (unique.back().seconds - point.seconds) < 1.0e-9)
                    unique.back() = point;
                else
                    unique.push_back (point);
            if (unique.empty()) unique.push_back ({});
            if (unique.front().seconds > 0.0)
                unique.insert (unique.begin(), { 0.0, unique.front().pitchSemitones,
                                                  unique.front().formantSemitones,
                                                  unique.front().gainDb });
            if (unique.back().seconds < duration)
                unique.push_back ({ duration, unique.back().pitchSemitones,
                                     unique.back().formantSemitones,
                                     unique.back().gainDb });
            return unique;
        }

        CorrectionPoint valueAt (const std::vector<CorrectionPoint>& points, double seconds)
        {
            const auto right = std::upper_bound (points.begin(), points.end(), seconds,
                [] (double time, const CorrectionPoint& point) { return time < point.seconds; });
            if (right == points.begin()) return points.front();
            if (right == points.end()) return points.back();
            const auto left = std::prev (right);
            const double length = std::max (1.0e-12, right->seconds - left->seconds);
            const float amount = (float) ((seconds - left->seconds) / length);
            return { seconds,
                left->pitchSemitones
                    + (right->pitchSemitones - left->pitchSemitones) * amount,
                left->formantSemitones
                    + (right->formantSemitones - left->formantSemitones) * amount,
                left->gainDb + (right->gainDb - left->gainDb) * amount };
        }

        bool sameTonalEdit (const NoteRenderEdit& left, const NoteRenderEdit& right)
        {
            const auto close = [] (float a, float b) { return std::abs (a - b) < 1.0e-6f; };
            return left.useTarget == right.useTarget
                && close (left.targetMidi, right.targetMidi)
                && close (left.pitchCenter, right.pitchCenter)
                && close (left.drift, right.drift)
                && close (left.modulation, right.modulation)
                && close (left.formantSemitones, right.formantSemitones)
                && close (left.gainDb, right.gainDb)
                && close (left.transition, right.transition);
        }

        NoteEdit pitchEditFor (const NoteRenderEdit& edit)
        {
            return { edit.useTarget, edit.targetMidi, edit.pitchCenter,
                     edit.drift, edit.modulation, edit.formantSemitones,
                     edit.gainDb };
        }

        bool editsAreContinuousAt (const Note& leftNote, const NoteRenderEdit& leftEdit,
                                   const Note& rightNote, const NoteRenderEdit& rightEdit)
        {
            if (std::abs (leftNote.endSeconds - rightNote.startSeconds) >= 1.0e-8
                || ! sameTonalEdit (leftEdit, rightEdit))
                return false;
            const double boundary = (leftNote.endSeconds + rightNote.startSeconds) * 0.5;
            const float leftCorrection = editedPitchAt (
                leftNote, boundary, pitchEditFor (leftEdit))
                - sourcePitchAt (leftNote, boundary);
            const float rightCorrection = editedPitchAt (
                rightNote, boundary, pitchEditFor (rightEdit))
                - sourcePitchAt (rightNote, boundary);
            return std::abs (leftCorrection - rightCorrection) < 1.0e-4f;
        }

        std::vector<ProtectedSpan> cleanSpans (std::vector<ProtectedSpan> spans,
                                               double duration)
        {
            for (auto& span : spans)
            {
                span.startSeconds = std::clamp (span.startSeconds, 0.0, duration);
                span.endSeconds = std::clamp (span.endSeconds, 0.0, duration);
                if (span.endSeconds < span.startSeconds)
                    std::swap (span.startSeconds, span.endSeconds);
            }
            spans.erase (std::remove_if (spans.begin(), spans.end(), [] (const auto& span)
            {
                return ! std::isfinite (span.startSeconds) || ! std::isfinite (span.endSeconds)
                    || span.endSeconds <= span.startSeconds;
            }), spans.end());
            std::sort (spans.begin(), spans.end(), [] (const auto& left, const auto& right)
            {
                return left.startSeconds < right.startSeconds;
            });
            std::vector<ProtectedSpan> merged;
            for (const auto& span : spans)
                if (! merged.empty() && span.startSeconds <= merged.back().endSeconds)
                    merged.back().endSeconds = std::max (merged.back().endSeconds, span.endSeconds);
                else
                    merged.push_back (span);
            return merged;
        }

        float protectionWet (double seconds, const std::vector<ProtectedSpan>& spans,
                             double crossfadeSeconds)
        {
            float wet = 1.0f;
            for (const auto& span : spans)
            {
                if (seconds >= span.startSeconds && seconds <= span.endSeconds)
                    return 0.0f;
                if (crossfadeSeconds > 0.0 && seconds >= span.startSeconds - crossfadeSeconds
                    && seconds < span.startSeconds)
                    wet = std::min (wet, (float) ((span.startSeconds - seconds)
                                                  / crossfadeSeconds));
                if (crossfadeSeconds > 0.0 && seconds > span.endSeconds
                    && seconds <= span.endSeconds + crossfadeSeconds)
                    wet = std::min (wet, (float) ((seconds - span.endSeconds)
                                                  / crossfadeSeconds));
            }
            return std::clamp (wet, 0.0f, 1.0f);
        }

        bool validNoteRenderEdit (const NoteRenderEdit& edit) noexcept
        {
            return edit.noteId > 0
                && std::isfinite (edit.targetMidi)
                && edit.targetMidi >= 0.0f && edit.targetMidi <= 127.0f
                && std::isfinite (edit.pitchCenter)
                && edit.pitchCenter >= 0.0f && edit.pitchCenter <= 1.0f
                && std::isfinite (edit.drift)
                && edit.drift >= 0.0f && edit.drift <= 2.0f
                && std::isfinite (edit.modulation)
                && edit.modulation >= 0.0f && edit.modulation <= 2.0f
                && std::isfinite (edit.formantSemitones)
                && edit.formantSemitones >= -12.0f
                && edit.formantSemitones <= 12.0f
                && std::isfinite (edit.gainDb)
                && edit.gainDb >= -60.0f && edit.gainDb <= 24.0f
                && std::isfinite (edit.timingOffsetSeconds)
                && edit.timingOffsetSeconds >= -10.0
                && edit.timingOffsetSeconds <= 10.0
                && std::isfinite (edit.timingScale)
                && edit.timingScale >= 0.25f && edit.timingScale <= 4.0f
                && std::isfinite (edit.transition)
                && edit.transition >= 0.0f && edit.transition <= 1.0f;
        }

        juce::AudioBuffer<float> dryCopy (const juce::AudioBuffer<float>& input)
        {
            juce::AudioBuffer<float> result (input.getNumChannels(), input.getNumSamples());
            for (int channel = 0; channel < input.getNumChannels(); ++channel)
                result.copyFrom (channel, 0, input, channel, 0, input.getNumSamples());
            return result;
        }

        juce::AudioBuffer<float> silentCopyShape (
            const juce::AudioBuffer<float>& input)
        {
            juce::AudioBuffer<float> result (
                input.getNumChannels(), input.getNumSamples());
            result.clear();
            return result;
        }

        bool samplesAreFiniteAndBounded (
            const juce::AudioBuffer<float>& input) noexcept
        {
            for (int channel = 0; channel < input.getNumChannels(); ++channel)
            {
                const auto* samples = input.getReadPointer (channel);
                for (int sample = 0; sample < input.getNumSamples(); ++sample)
                    if (! std::isfinite (samples[sample])
                        || std::abs (samples[sample])
                            > maximumAnalysisSampleMagnitude)
                        return false;
            }
            return true;
        }

        bool validRenderOptions (const RenderOptions& options) noexcept
        {
            return options.controlBlockSamples >= 32
                && options.controlBlockSamples <= 2048
                && std::isfinite (options.parameterSmoothingMs)
                && options.parameterSmoothingMs >= 0.0
                && options.parameterSmoothingMs <= 250.0
                && std::isfinite (options.protectionCrossfadeMs)
                && options.protectionCrossfadeMs >= 0.0
                && options.protectionCrossfadeMs <= 100.0
                && std::isfinite (options.pitchAnalysisWindowMs)
                && options.pitchAnalysisWindowMs >= 16.0
                && options.pitchAnalysisWindowMs <= 250.0
                && std::isfinite (options.pitchIntervalMs)
                && options.pitchIntervalMs >= 4.0
                && options.pitchIntervalMs
                    <= options.pitchAnalysisWindowMs * 0.5;
        }

        bool validRenderPlanOptions (
            const RenderPlanOptions& options) noexcept
        {
            const int timingMode = (int) options.timingMode;
            return std::isfinite (options.minimumTransitionMs)
                && options.minimumTransitionMs >= 0.0
                && options.minimumTransitionMs <= 100.0
                && std::isfinite (options.maximumTransitionMs)
                && options.maximumTransitionMs >= options.minimumTransitionMs
                && options.maximumTransitionMs <= 250.0
                && std::isfinite (options.minimumTimeRatio)
                && options.minimumTimeRatio >= 0.1
                && options.minimumTimeRatio <= 1.0
                && std::isfinite (options.maximumTimeRatio)
                && options.maximumTimeRatio >= 1.0
                && options.maximumTimeRatio <= 10.0
                && timingMode >= (int) StretchMode::poly
                && timingMode <= (int) StretchMode::tape;
        }

        bool validEnvelopeGeometry (
            const std::vector<CorrectionPoint>& points,
            const std::vector<ProtectedSpan>& spans,
            double duration) noexcept
        {
            if (points.size() > maximumRenderControlPoints
                || spans.size() > maximumRenderProtectedSpans)
                return false;
            double previousPoint = -1.0;
            for (const auto& point : points)
            {
                if (! std::isfinite (point.seconds)
                    || point.seconds < 0.0 || point.seconds > duration
                    || point.seconds <= previousPoint
                    || ! std::isfinite (point.pitchSemitones)
                    || point.pitchSemitones < -36.0f
                    || point.pitchSemitones > 36.0f
                    || ! std::isfinite (point.formantSemitones)
                    || point.formantSemitones < -12.0f
                    || point.formantSemitones > 12.0f
                    || ! std::isfinite (point.gainDb)
                    || point.gainDb < -60.0f || point.gainDb > 24.0f)
                    return false;
                previousPoint = point.seconds;
            }
            double previousSpanEnd = -1.0;
            for (const auto& span : spans)
            {
                if (! std::isfinite (span.startSeconds)
                    || ! std::isfinite (span.endSeconds)
                    || span.startSeconds < 0.0
                    || span.endSeconds <= span.startSeconds
                    || span.endSeconds > duration
                    || span.startSeconds < previousSpanEnd)
                    return false;
                previousSpanEnd = span.endSeconds;
            }
            return true;
        }

        bool validAnalysisForRender (
            const Analysis& analysis, double duration) noexcept
        {
            constexpr std::uint32_t knownIssues = tooLittlePitchedAudio
                | competingPitchCandidates | unstablePitchTrack
                | frequentOctaveRepair | excessivePitchRange;
            const auto unitValue = [] (float value)
            {
                return std::isfinite (value)
                    && value >= 0.0f && value <= 1.0f;
            };
            const int suitabilityLevel = (int) analysis.suitability.level;
            if (analysis.cancelled || ! std::isfinite (duration)
                || duration <= 0.0
                || analysis.notes.size() > maximumRenderNotes
                || analysis.unpitched.size() > maximumRenderProtectedSpans
                || suitabilityLevel < (int) SuitabilityLevel::suitable
                || suitabilityLevel > (int) SuitabilityLevel::unsuitable
                || (analysis.suitability.issues & ~knownIssues) != 0u
                || ! unitValue (analysis.suitability.confidence)
                || ! unitValue (analysis.suitability.voicedActiveRatio)
                || ! unitValue (analysis.suitability.ambiguousFrameRatio)
                || ! unitValue (analysis.suitability.discontinuityRate)
                || ! unitValue (analysis.suitability.octaveCorrectionRate)
                || ! std::isfinite (
                    analysis.suitability.robustPitchRangeSemitones)
                || analysis.suitability.robustPitchRangeSemitones < 0.0f
                || analysis.suitability.robustPitchRangeSemitones > 127.0f
                || analysis.octaveCorrectedFrames < 0)
                return false;

            std::set<int> noteIds;
            std::size_t curvePoints = 0;
            const double boundaryTolerance =
                std::isfinite (analysis.sampleRate) && analysis.sampleRate > 0.0
                    ? 1.0 / analysis.sampleRate : 0.0;
            double previousNoteEnd = -1.0;
            for (const auto& note : analysis.notes)
            {
                if (note.id <= 0 || ! noteIds.insert (note.id).second
                    || ! std::isfinite (note.startSeconds)
                    || ! std::isfinite (note.endSeconds)
                    || note.startSeconds < 0.0
                    || note.endSeconds <= note.startSeconds
                    || note.endSeconds > duration
                    || note.startSeconds + boundaryTolerance < previousNoteEnd
                    || ! std::isfinite (note.centerMidi)
                    || note.centerMidi < 0.0f || note.centerMidi > 127.0f
                    || ! unitValue (note.confidence)
                    || note.curve.empty())
                    return false;
                double previousPoint = -1.0;
                for (const auto& point : note.curve)
                {
                    if (! std::isfinite (point.seconds)
                        || point.seconds < note.startSeconds
                        || point.seconds > note.endSeconds
                        || point.seconds < previousPoint
                        || ! std::isfinite (point.midi)
                        || point.midi < 0.0f || point.midi > 127.0f
                        || ! unitValue (point.clarity))
                        return false;
                    previousPoint = point.seconds;
                }
                curvePoints += note.curve.size();
                if (curvePoints > maximumRenderControlPoints)
                    return false;
                previousNoteEnd = note.endSeconds;
            }

            double previousSpanEnd = -1.0;
            for (const auto& span : analysis.unpitched)
            {
                const int kind = (int) span.kind;
                if (! std::isfinite (span.startSeconds)
                    || ! std::isfinite (span.endSeconds)
                    || span.startSeconds < 0.0
                    || span.endSeconds <= span.startSeconds
                    || span.endSeconds > duration
                    || span.startSeconds + boundaryTolerance < previousSpanEnd
                    || kind < (int) FrameKind::unvoiced
                    || kind > (int) FrameKind::sibilant)
                    return false;
                previousSpanEnd = span.endSeconds;
            }
            return true;
        }

        double outputAtSource (const std::vector<WarpAnchor>& anchors, double seconds)
        {
            if (anchors.empty()) return seconds;
            const auto right = std::upper_bound (anchors.begin(), anchors.end(), seconds,
                [] (double time, const WarpAnchor& anchor)
                {
                    return time < anchor.sourceSeconds;
                });
            if (right == anchors.begin()) return anchors.front().outputSeconds;
            if (right == anchors.end()) return anchors.back().outputSeconds;
            const auto left = std::prev (right);
            const double span = std::max (1.0e-12,
                right->sourceSeconds - left->sourceSeconds);
            const double amount = (seconds - left->sourceSeconds) / span;
            return left->outputSeconds
                + (right->outputSeconds - left->outputSeconds) * amount;
        }

        double sourceAtOutput (const std::vector<WarpAnchor>& anchors, double seconds)
        {
            if (anchors.empty()) return seconds;
            const auto right = std::upper_bound (anchors.begin(), anchors.end(), seconds,
                [] (double time, const WarpAnchor& anchor)
                {
                    return time < anchor.outputSeconds;
                });
            if (right == anchors.begin()) return anchors.front().sourceSeconds;
            if (right == anchors.end()) return anchors.back().sourceSeconds;
            const auto left = std::prev (right);
            const double span = std::max (1.0e-12,
                right->outputSeconds - left->outputSeconds);
            const double amount = (seconds - left->outputSeconds) / span;
            return left->sourceSeconds
                + (right->sourceSeconds - left->sourceSeconds) * amount;
        }

        bool hasSourceAnchor (const std::vector<WarpAnchor>& anchors, double sourceSeconds)
        {
            return std::any_of (anchors.begin(), anchors.end(), [sourceSeconds] (const auto& anchor)
            {
                return std::abs (anchor.sourceSeconds - sourceSeconds) < 1.0e-8;
            });
        }

        std::vector<WarpAnchor> cleanTimeAnchors (std::vector<WarpAnchor> anchors,
                                                  double duration,
                                                  double minimumRatio,
                                                  double maximumRatio,
                                                  bool& invalid)
        {
            for (const auto& anchor : anchors)
                if (! std::isfinite (anchor.sourceSeconds)
                    || ! std::isfinite (anchor.outputSeconds)
                    || anchor.sourceSeconds < -1.0e-9
                    || anchor.sourceSeconds > duration + 1.0e-9
                    || anchor.outputSeconds < -1.0e-9
                    || anchor.outputSeconds > duration + 1.0e-9)
                    invalid = true;
            if (invalid) return {};

            std::stable_sort (anchors.begin(), anchors.end(), [] (const auto& left,
                                                                   const auto& right)
            {
                return left.sourceSeconds < right.sourceSeconds;
            });
            std::vector<WarpAnchor> merged;
            for (const auto& anchor : anchors)
            {
                if (! merged.empty()
                    && std::abs (merged.back().sourceSeconds - anchor.sourceSeconds) < 1.0e-8)
                {
                    if (std::abs (merged.back().outputSeconds - anchor.outputSeconds) > 1.0e-6)
                        invalid = true;
                    continue;
                }
                merged.push_back (anchor);
            }
            if (invalid || merged.size() < 2
                || std::abs (merged.front().sourceSeconds) > 1.0e-8
                || std::abs (merged.front().outputSeconds) > 1.0e-8
                || std::abs (merged.back().sourceSeconds - duration) > 1.0e-8
                || std::abs (merged.back().outputSeconds - duration) > 1.0e-8)
            {
                invalid = true;
                return {};
            }

            for (size_t index = 1; index < merged.size(); ++index)
            {
                const double sourceDelta = merged[index].sourceSeconds
                    - merged[index - 1].sourceSeconds;
                const double outputDelta = merged[index].outputSeconds
                    - merged[index - 1].outputSeconds;
                const double ratio = outputDelta / std::max (1.0e-12, sourceDelta);
                if (sourceDelta <= 1.0e-8 || outputDelta <= 1.0e-8
                    || ratio < minimumRatio - 1.0e-6
                    || ratio > maximumRatio + 1.0e-6)
                    invalid = true;
            }
            if (invalid) return {};
            return merged;
        }

        void restoreProtectedAudio (juce::AudioBuffer<float>& warped,
                                    const juce::AudioBuffer<float>& source,
                                    const std::vector<ProtectedTimeSpan>& spans,
                                    double sampleRate, double crossfadeMs)
        {
            const int channels = std::min (warped.getNumChannels(), source.getNumChannels());
            const int requestedFade = std::max (0,
                (int) std::lround (crossfadeMs * 0.001 * sampleRate));
            for (const auto& span : spans)
            {
                const int sourceStart = std::clamp ((int) std::lround (
                    span.sourceStartSeconds * sampleRate), 0, source.getNumSamples());
                const int sourceEnd = std::clamp ((int) std::lround (
                    span.sourceEndSeconds * sampleRate), sourceStart, source.getNumSamples());
                const int outputStart = std::clamp ((int) std::lround (
                    span.outputStartSeconds * sampleRate), 0, warped.getNumSamples());
                const int outputEnd = std::clamp ((int) std::lround (
                    span.outputEndSeconds * sampleRate), outputStart, warped.getNumSamples());
                const int count = std::min (sourceEnd - sourceStart, outputEnd - outputStart);
                const int fade = std::min (requestedFade, count / 2);
                if (count <= 0) continue;
                for (int channel = 0; channel < channels; ++channel)
                {
                    const auto* dry = source.getReadPointer (channel, sourceStart);
                    auto* destination = warped.getWritePointer (channel, outputStart);
                    for (int sample = 0; sample < count; ++sample)
                    {
                        float mix = 1.0f;
                        if (fade > 0 && sample < fade)
                            mix = (float) (sample + 1) / (float) (fade + 1);
                        else if (fade > 0 && sample >= count - fade)
                            mix = (float) (count - sample) / (float) (fade + 1);
                        if (mix >= 1.0f)
                            destination[sample] = dry[sample];
                        else
                            destination[sample] += (dry[sample] - destination[sample]) * mix;
                    }
                }
            }
        }
    }

    RenderPlan buildRenderPlan (const Analysis& analysis,
                                const std::vector<NoteRenderEdit>& requestedEdits,
                                double durationSeconds, RenderPlanOptions options)
    {
        RenderPlan result;
        result.invalidAnalysis = ! validAnalysisForRender (
            analysis, durationSeconds);
        if (result.invalidAnalysis) return result;
        result.invalidOptions = ! validRenderPlanOptions (options);
        if (result.invalidOptions) return result;

        result.sourceSafetyWarning = ! analysis.suitability.permitsAutomaticEditing();
        result.automaticEditingBlocked = options.automaticEditing
            && result.sourceSafetyWarning;

        std::vector<ProtectedSpan> sourceProtected;
        for (const auto& span : analysis.unpitched)
            sourceProtected.push_back ({ span.startSeconds, span.endSeconds });
        sourceProtected = cleanSpans (std::move (sourceProtected), durationSeconds);

        std::unordered_map<int, NoteRenderEdit> edits;
        edits.reserve (requestedEdits.size());
        for (const auto& requested : requestedEdits)
        {
            if (! validNoteRenderEdit (requested))
            {
                result.invalidEdits = true;
                return result;
            }
            if (edits.find (requested.noteId) != edits.end())
                ++result.duplicateEdits;
            edits[requested.noteId] = requested; // deterministic last edit wins
        }

        struct ResolvedEdit
        {
            const Note* note = nullptr;
            NoteRenderEdit edit;
        };
        std::vector<ResolvedEdit> resolved;
        resolved.reserve (std::min (analysis.notes.size(), edits.size()));
        for (const auto& note : analysis.notes)
        {
            const auto found = edits.find (note.id);
            if (found == edits.end()) continue;
            ++result.matchedEdits;
            const auto edit = found->second;
            edits.erase (found);
            if (! std::isfinite (note.startSeconds) || ! std::isfinite (note.endSeconds)
                || ! std::isfinite (note.centerMidi)
                || note.endSeconds <= note.startSeconds)
                result.invalidAnalysis = true;
            if (std::abs (edit.timingOffsetSeconds) > 1.0e-9
                || std::abs (edit.timingScale - 1.0f) > 1.0e-6f)
                result.hasTimingEdits = true;
            resolved.push_back ({ &note, edit });
        }
        result.ignoredEdits = edits.size();

        std::vector<WarpAnchor> requestedAnchors {
            { 0.0, 0.0 }, { durationSeconds, durationSeconds }
        };
        if (result.hasTimingEdits)
            for (const auto& item : resolved)
            {
                const auto& note = *item.note;
                const auto& edit = item.edit;
                if (std::abs (edit.timingOffsetSeconds) <= 1.0e-9
                    && std::abs (edit.timingScale - 1.0f) <= 1.0e-6f)
                    continue;
                const double start = note.startSeconds;
                const double end = note.endSeconds;
                const double outputStart = start + edit.timingOffsetSeconds;
                const double outputEnd = outputStart + (end - start) * edit.timingScale;
                requestedAnchors.push_back ({ start, outputStart });
                requestedAnchors.push_back ({ end, outputEnd });
            }

        result.timeAnchors = cleanTimeAnchors (requestedAnchors, durationSeconds,
            options.minimumTimeRatio, options.maximumTimeRatio, result.invalidTimingMap);

        // Consonants are mapped as rigid, equal-duration islands. If one edge is
        // already note-pinned, preserve that edge; otherwise preserve the mapped
        // centre. Any collision with a requested note anchor closes the plan.
        if (result.hasTimingEdits && ! result.invalidTimingMap)
        {
            auto consonantAnchors = requestedAnchors;
            for (const auto& span : sourceProtected)
            {
                const double length = span.endSeconds - span.startSeconds;
                const bool startPinned = hasSourceAnchor (requestedAnchors, span.startSeconds);
                const bool endPinned = hasSourceAnchor (requestedAnchors, span.endSeconds);
                double outputStart = outputAtSource (result.timeAnchors, span.startSeconds);
                double outputEnd = outputAtSource (result.timeAnchors, span.endSeconds);
                if (startPinned && ! endPinned)
                    outputEnd = outputStart + length;
                else if (endPinned && ! startPinned)
                    outputStart = outputEnd - length;
                else if (! startPinned && ! endPinned)
                {
                    const double centre = (outputStart + outputEnd) * 0.5;
                    outputStart = centre - length * 0.5;
                    outputEnd = centre + length * 0.5;
                }
                consonantAnchors.push_back ({ span.startSeconds, outputStart });
                consonantAnchors.push_back ({ span.endSeconds, outputEnd });
            }
            result.timeAnchors = cleanTimeAnchors (std::move (consonantAnchors),
                durationSeconds, options.minimumTimeRatio, options.maximumTimeRatio,
                result.invalidTimingMap);
        }

        if (result.timeAnchors.empty() && ! result.invalidTimingMap)
            result.timeAnchors = { { 0.0, 0.0 }, { durationSeconds, durationSeconds } };

        for (const auto& span : sourceProtected)
        {
            const double outputStart = outputAtSource (result.timeAnchors, span.startSeconds);
            const double outputEnd = outputAtSource (result.timeAnchors, span.endSeconds);
            result.protectedSpans.push_back ({ outputStart, outputEnd });
            result.protectedTimeSpans.push_back ({ span.startSeconds, span.endSeconds,
                                                    outputStart, outputEnd });
        }

        result.correctionPoints.push_back ({ 0.0, 0.0f, 0.0f, 0.0f });
        for (size_t resolvedIndex = 0; resolvedIndex < resolved.size(); ++resolvedIndex)
        {
            const auto& item = resolved[resolvedIndex];
            const auto& note = *item.note;
            const auto& edit = item.edit;

            const double start = std::clamp (note.startSeconds, 0.0, durationSeconds);
            const double end = std::clamp (note.endSeconds, start, durationSeconds);
            if (end <= start) continue;
            const double outputStart = outputAtSource (result.timeAnchors, start);
            const double outputEnd = outputAtSource (result.timeAnchors, end);
            const double requestedFade = (options.minimumTransitionMs
                + (options.maximumTransitionMs - options.minimumTransitionMs)
                    * edit.transition) * 0.001;
            const double fade = std::min (requestedFade, (outputEnd - outputStart) * 0.5);
            const bool fadeIn = resolvedIndex == 0
                || ! editsAreContinuousAt (*resolved[resolvedIndex - 1].note,
                    resolved[resolvedIndex - 1].edit, note, edit);
            const bool fadeOut = resolvedIndex + 1 == resolved.size()
                || ! editsAreContinuousAt (note, edit, *resolved[resolvedIndex + 1].note,
                    resolved[resolvedIndex + 1].edit);
            const NoteEdit pitchEdit = pitchEditFor (edit);
            const auto addPoint = [&result, &note, &pitchEdit, &edit, start, end,
                                   outputStart, outputEnd, fade, fadeIn, fadeOut]
                (double requestedSourceSeconds)
            {
                const double sourceSeconds = std::clamp (requestedSourceSeconds, start, end);
                const double outputSeconds = outputAtSource (result.timeAnchors, sourceSeconds);
                float transitionGain = 1.0f;
                if (fade > 0.0)
                {
                    if (fadeIn)
                        transitionGain = std::min (transitionGain, (float) std::clamp (
                            (outputSeconds - outputStart) / fade, 0.0, 1.0));
                    if (fadeOut)
                        transitionGain = std::min (transitionGain, (float) std::clamp (
                            (outputEnd - outputSeconds) / fade, 0.0, 1.0));
                }
                const float source = sourcePitchAt (note, sourceSeconds);
                const float corrected = editedPitchAt (note, sourceSeconds, pitchEdit) - source;
                result.correctionPoints.push_back ({ outputSeconds,
                    corrected * transitionGain,
                    edit.formantSemitones * transitionGain,
                    edit.gainDb * transitionGain });
            };

            addPoint (start);
            if (fade > 0.0 && fadeIn)
                addPoint (sourceAtOutput (result.timeAnchors, outputStart + fade));
            for (const auto& point : note.curve)
                if (point.seconds > start && point.seconds < end)
                    addPoint (point.seconds);
            if (fade > 0.0 && fadeOut)
                addPoint (sourceAtOutput (result.timeAnchors, outputEnd - fade));
            addPoint (end);
        }
        result.correctionPoints.push_back ({ durationSeconds, 0.0f, 0.0f, 0.0f });
        result.correctionPoints = cleanPoints (std::move (result.correctionPoints),
                                                durationSeconds);
        result.protectedSpans = cleanSpans (std::move (result.protectedSpans),
                                             durationSeconds);
        return result;
    }

    juce::AudioBuffer<float> renderPitchEnvelope (
        const juce::AudioBuffer<float>& input, double sampleRate,
        const std::vector<CorrectionPoint>& requestedPoints,
        const std::vector<ProtectedSpan>& requestedSpans, RenderOptions options)
    {
        const int sourceChannels = input.getNumChannels();
        const int samples = input.getNumSamples();
        if (options.shouldCancel && options.shouldCancel()) return {};
        if (sourceChannels <= 0 || sourceChannels > maximumRenderChannels
            || samples <= 0 || samples > maximumRenderSamples)
            return {};
        juce::AudioBuffer<float> output (sourceChannels, samples);
        output.clear();
        if (! std::isfinite (sampleRate)
            || sampleRate < 8000.0 || sampleRate > 768000.0)
            return output;
        if (! samplesAreFiniteAndBounded (input))
            return output;
        if (! validRenderOptions (options))
            return output;
        const double duration = samples / sampleRate;
        if (! validEnvelopeGeometry (
                requestedPoints, requestedSpans, duration))
            return output;
        const auto points = cleanPoints (requestedPoints, duration);
        const auto spans = cleanSpans (requestedSpans, duration);

        bool needsPitchProcessing = false;
        bool needsGainProcessing = false;
        for (const auto& point : points)
        {
            needsPitchProcessing = needsPitchProcessing
                || std::abs (point.pitchSemitones) > 1.0e-5f
                || std::abs (point.formantSemitones) > 1.0e-5f;
            needsGainProcessing = needsGainProcessing || std::abs (point.gainDb) > 1.0e-5f;
        }
        if (! needsPitchProcessing && ! needsGainProcessing)
        {
            for (int channel = 0; channel < sourceChannels; ++channel)
                output.copyFrom (channel, 0, input, channel, 0, samples);
            return output;
        }

        const int processedChannels = needsPitchProcessing ? std::min (2, sourceChannels) : 0;
        int latency = 0;
        juce::AudioBuffer<float> shifted;
        if (needsPitchProcessing)
        {
            RealtimePitchShifter shifter;
            shifter.prepare (sampleRate, processedChannels,
                options.pitchAnalysisWindowMs, options.pitchIntervalMs);
            latency = std::max (0, shifter.latencySamples());
            const int total = samples + latency;
            shifted.setSize (processedChannels, total);
            shifted.clear();
            juce::AudioBuffer<float> blockInput (processedChannels, options.controlBlockSamples);
            juce::AudioBuffer<float> blockOutput (processedChannels, options.controlBlockSamples);

            auto initial = valueAt (points, 0.0);
            float smoothPitch = initial.pitchSemitones;
            float smoothFormant = initial.formantSemitones;
            const double smoothingSamples = options.parameterSmoothingMs * 0.001 * sampleRate;
            for (int position = 0; position < total; position += options.controlBlockSamples)
            {
                if (options.shouldCancel && options.shouldCancel()) return {};
                if (options.progress) options.progress (.8f * (float) position / (float) total);
                const int count = std::min (options.controlBlockSamples, total - position);
                blockInput.clear();
                blockOutput.clear();
                if (position < samples)
                {
                    const int inputCount = std::min (count, samples - position);
                    for (int channel = 0; channel < processedChannels; ++channel)
                        blockInput.copyFrom (channel, 0, input, channel, position, inputCount);
                }
                const double controlSeconds = std::min (duration,
                    (position + count * 0.5) / sampleRate);
                const auto desired = valueAt (points, controlSeconds);
                const float amount = smoothingSamples > 0.0
                    ? (float) (1.0 - std::exp (-(double) count / smoothingSamples)) : 1.0f;
                smoothPitch += (desired.pitchSemitones - smoothPitch) * amount;
                smoothFormant += (desired.formantSemitones - smoothFormant) * amount;
                shifter.setPitchSemitones (smoothPitch);
                shifter.setFormantSemitones (smoothFormant);
                shifter.process (blockInput.getArrayOfReadPointers(),
                                 blockOutput.getArrayOfWritePointers(), count);
                for (int channel = 0; channel < processedChannels; ++channel)
                    shifted.copyFrom (channel, position, blockOutput, channel, 0, count);
            }
        }

        const double protectionFade = options.protectionCrossfadeMs * 0.001;
        for (int channel = 0; channel < sourceChannels; ++channel)
        {
            const auto* dry = input.getReadPointer (channel);
            auto* destination = output.getWritePointer (channel);
            const auto* wet = channel < processedChannels
                ? shifted.getReadPointer (channel, latency) : nullptr;
            for (int sample = 0; sample < samples; ++sample)
            {
                if ((sample & 8191) == 0)
                {
                    if (options.shouldCancel && options.shouldCancel()) return {};
                    if (options.progress) options.progress (.8f + .2f
                        * ((float) channel + (float) sample / (float) samples) / (float) sourceChannels);
                }
                const double seconds = sample / sampleRate;
                const auto correction = valueAt (points, seconds);
                float rendered = dry[sample];
                if (wet != nullptr)
                {
                    const float correctionWet = std::clamp (
                        (std::abs (correction.pitchSemitones)
                         + std::abs (correction.formantSemitones)) * 10.0f, 0.0f, 1.0f);
                    const float mix = correctionWet
                        * protectionWet (seconds, spans, protectionFade);
                    rendered += (wet[sample] - dry[sample]) * mix;
                }
                destination[sample] = rendered
                    * juce::Decibels::decibelsToGain (correction.gainDb);
            }
        }
        return output;
    }

    NoteEditRenderResult renderNoteEdits (
        const juce::AudioBuffer<float>& input, double sampleRate,
        const Analysis& analysis, const std::vector<NoteRenderEdit>& edits,
        RenderPlanOptions planOptions, RenderOptions renderOptions)
    {
        NoteEditRenderResult result;
        const auto cancelled = [&]
        {
            if (! renderOptions.shouldCancel || ! renderOptions.shouldCancel()) return false;
            result.cancelled = true;
            result.audio = {};
            return true;
        };
        if (cancelled()) return result;
        const bool validDimensions = input.getNumChannels() > 0
            && input.getNumChannels() <= maximumRenderChannels
            && input.getNumSamples() > 0
            && input.getNumSamples() <= maximumRenderSamples;
        if (! validDimensions)
        {
            result.plan.invalidAnalysis = true;
            return result;
        }
        const double duration = std::isfinite (sampleRate) && sampleRate > 0.0
            ? input.getNumSamples() / sampleRate : 0.0;
        result.plan = buildRenderPlan (analysis, edits, duration, planOptions);
        const bool validAudio = std::isfinite (sampleRate)
            && sampleRate >= 8000.0 && sampleRate <= 768000.0;
        const bool validSamples = validAudio
            && samplesAreFiniteAndBounded (input);
        const bool matchingAnalysisRate = std::isfinite (analysis.sampleRate)
            && analysis.sampleRate >= 8000.0 && analysis.sampleRate <= 768000.0
            && sameDoubleIdentity (analysis.sampleRate, sampleRate);
        result.plan.invalidAnalysis = result.plan.invalidAnalysis
            || ! validSamples || ! matchingAnalysisRate;
        if (! result.plan.canRender())
        {
            result.audio = validAudio && ! validSamples
                ? silentCopyShape (input) : dryCopy (input);
            return result;
        }
        if (! validRenderOptions (renderOptions))
        {
            result.audio = dryCopy (input);
            result.invalidRenderOptions = true;
            return result;
        }

        const juce::AudioBuffer<float>* renderInput = &input;
        juce::AudioBuffer<float> timed;
        if (result.plan.hasTimingEdits)
        {
            if (cancelled()) return result;
            auto timingMode = planOptions.timingMode;
            if (timingMode == StretchMode::tape) timingMode = StretchMode::poly;
            timed = renderTimeMap (input, sampleRate, result.plan.timeAnchors, timingMode);
            if (cancelled()) return result;
            if (timed.getNumChannels() != input.getNumChannels()
                || timed.getNumSamples() != input.getNumSamples())
            {
                result.audio = dryCopy (input);
                result.timingRenderFailed = true;
                return result;
            }
            restoreProtectedAudio (timed, input, result.plan.protectedTimeSpans,
                                   sampleRate, renderOptions.protectionCrossfadeMs);
            renderInput = &timed;
        }
        result.audio = renderPitchEnvelope (*renderInput, sampleRate,
            result.plan.correctionPoints, result.plan.protectedSpans, renderOptions);
        if (cancelled()) return result;
        result.rendered = result.audio.getNumChannels() == input.getNumChannels()
            && result.audio.getNumSamples() == input.getNumSamples();
        if (result.rendered && renderOptions.progress) renderOptions.progress (1.0f);
        return result;
    }
}
