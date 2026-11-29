#pragma once

#include "PitchDetect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <numeric>
#include <cstdint>
#include <vector>

namespace dishsoap::dsp::vocal
{
    inline constexpr float maximumAnalysisSampleMagnitude = 64.0f;

    enum class FrameKind { unvoiced, voiced, sibilant };

    struct PitchFrame
    {
        int sample = 0;
        double seconds = 0.0;
        FrameKind kind = FrameKind::unvoiced;
        float hz = 0.0f;
        float midi = 0.0f;
        float clarity = 0.0f;
        float rms = 0.0f;
        float highFrequencyRatio = 0.0f;
        float ambiguity = 0.0f;
    };

    struct PitchPoint
    {
        double seconds = 0.0;
        float midi = 0.0f;
        float clarity = 0.0f;
    };

    struct UnpitchedSpan
    {
        double startSeconds = 0.0;
        double endSeconds = 0.0;
        FrameKind kind = FrameKind::unvoiced;
    };

    struct Note
    {
        int id = 0;
        double startSeconds = 0.0;
        double endSeconds = 0.0;
        float centerMidi = 60.0f;
        float confidence = 0.0f;
        std::vector<PitchPoint> curve;
    };

    struct Options
    {
        int frameSize = 1024;
        int hopSize = 256;
        float minHz = 70.0f;
        float maxHz = 1000.0f;
        float clarityThreshold = 0.68f;
        float peakThresholdRatio = 0.97f;
        float rmsThreshold = 0.004f;
        float sibilanceHighFrequencyRatio = 0.58f;
        float sibilanceZeroCrossingRate = 0.16f;
        float noteSplitSemitones = 0.75f;
        double noteSplitPersistenceSeconds = 0.065;
        double bridgeGapSeconds = 0.035;
        double minimumNoteSeconds = 0.055;
    };

    enum class SuitabilityLevel { suitable, review, unsuitable };

    enum SuitabilityIssue : std::uint32_t
    {
        noSuitabilityIssue = 0,
        tooLittlePitchedAudio = 1u << 0,
        competingPitchCandidates = 1u << 1,
        unstablePitchTrack = 1u << 2,
        frequentOctaveRepair = 1u << 3,
        excessivePitchRange = 1u << 4
    };

    struct Suitability
    {
        SuitabilityLevel level = SuitabilityLevel::unsuitable;
        std::uint32_t issues = noSuitabilityIssue;
        float confidence = 0.0f;
        float voicedActiveRatio = 0.0f;
        float ambiguousFrameRatio = 0.0f;
        float discontinuityRate = 0.0f;
        float octaveCorrectionRate = 0.0f;
        float robustPitchRangeSemitones = 0.0f;

        bool permitsAutomaticEditing() const noexcept
        {
            return level == SuitabilityLevel::suitable;
        }
    };

    struct Analysis
    {
        double sampleRate = 0.0;
        bool cancelled = false;
        int octaveCorrectedFrames = 0;
        Suitability suitability;
        std::vector<PitchFrame> frames;
        std::vector<Note> notes;
        std::vector<UnpitchedSpan> unpitched;
    };

    inline float median (std::vector<float> values)
    {
        if (values.empty()) return 0.0f;
        const auto middle = values.begin() + (std::ptrdiff_t) (values.size() / 2);
        std::nth_element (values.begin(), middle, values.end());
        float result = *middle;
        if (values.size() % 2 == 0)
        {
            const auto lower = std::max_element (values.begin(), middle);
            result = (*lower + result) * 0.5f;
        }
        return result;
    }

    inline int stabiliseShortOctaveErrors (std::vector<PitchFrame>& frames)
    {
        constexpr float octaveOffsets[] { -12.0f, 0.0f, 12.0f };
        constexpr int unshiftedState = 1;
        constexpr float shiftedFrameCost = 0.30f;
        constexpr float movementCost = 0.35f;
        size_t groupStart = 0;
        int correctedFrames = 0;
        while (groupStart < frames.size())
        {
            while (groupStart < frames.size()
                   && frames[groupStart].kind != FrameKind::voiced)
                ++groupStart;
            if (groupStart >= frames.size()) break;
            size_t groupEnd = groupStart + 1;
            while (groupEnd < frames.size()
                   && frames[groupEnd].kind == FrameKind::voiced)
                ++groupEnd;

            const size_t count = groupEnd - groupStart;
            std::vector<std::array<float, 3>> costs (count);
            std::vector<std::array<unsigned char, 3>> previous (count);
            for (int state = 0; state < 3; ++state)
                costs[0][(size_t) state] = state == unshiftedState
                    ? 0.0f : shiftedFrameCost;
            for (size_t item = 1; item < count; ++item)
            {
                const float observed = frames[groupStart + item].midi;
                const float priorObserved = frames[groupStart + item - 1].midi;
                for (int state = 0; state < 3; ++state)
                {
                    float best = std::numeric_limits<float>::max();
                    unsigned char bestPrior = 0;
                    for (int prior = 0; prior < 3; ++prior)
                    {
                        const float movement = std::min (12.0f, std::abs (
                            observed + octaveOffsets[state]
                            - priorObserved - octaveOffsets[prior]));
                        const float candidate = costs[item - 1][(size_t) prior]
                            + movementCost * movement;
                        if (candidate < best)
                        {
                            best = candidate;
                            bestPrior = (unsigned char) prior;
                        }
                    }
                    costs[item][(size_t) state] = best
                        + (state == unshiftedState ? 0.0f : shiftedFrameCost);
                    previous[item][(size_t) state] = bestPrior;
                }
            }

            int state = (int) std::distance (costs.back().begin(),
                std::min_element (costs.back().begin(), costs.back().end()));
            for (size_t item = count; item-- > 0;)
            {
                auto& frame = frames[groupStart + item];
                const float offset = octaveOffsets[state];
                frame.midi += offset;
                if (frame.hz > 0.0f)
                    frame.hz *= std::pow (2.0f, offset / 12.0f);
                if (state != unshiftedState) ++correctedFrames;
                if (item > 0) state = previous[item][(size_t) state];
            }
            groupStart = groupEnd;
        }
        return correctedFrames;
    }

    inline float percentile (std::vector<float> values, float proportion)
    {
        if (values.empty()) return 0.0f;
        proportion = std::clamp (proportion, 0.0f, 1.0f);
        const size_t index = (size_t) std::lround (
            proportion * (float) (values.size() - 1));
        std::nth_element (values.begin(), values.begin() + (std::ptrdiff_t) index,
                          values.end());
        return values[index];
    }

    inline Suitability evaluateSuitability (const Analysis& analysis, float activeRmsThreshold)
    {
        Suitability result;
        int activeFrames = 0, voicedFrames = 0, ambiguousFrames = 0;
        int voicedTransitions = 0, discontinuities = 0;
        std::vector<float> pitches;
        const PitchFrame* priorVoiced = nullptr;
        for (const auto& frame : analysis.frames)
        {
            if (frame.rms >= activeRmsThreshold) ++activeFrames;
            if (frame.kind != FrameKind::voiced)
            {
                priorVoiced = nullptr;
                continue;
            }
            ++voicedFrames;
            pitches.push_back (frame.midi);
            if (frame.ambiguity >= 0.72f) ++ambiguousFrames;
            if (priorVoiced != nullptr)
            {
                ++voicedTransitions;
                if (std::abs (frame.midi - priorVoiced->midi) >= 4.0f)
                    ++discontinuities;
            }
            priorVoiced = &frame;
        }
        result.voicedActiveRatio = activeFrames > 0
            ? (float) voicedFrames / (float) activeFrames : 0.0f;
        result.ambiguousFrameRatio = voicedFrames > 0
            ? (float) ambiguousFrames / (float) voicedFrames : 0.0f;
        result.discontinuityRate = voicedTransitions > 0
            ? (float) discontinuities / (float) voicedTransitions : 0.0f;
        result.octaveCorrectionRate = voicedFrames > 0
            ? (float) analysis.octaveCorrectedFrames / (float) voicedFrames : 0.0f;
        if (! pitches.empty())
        {
            const float high = percentile (pitches, 0.95f);
            const float low = percentile (std::move (pitches), 0.05f);
            result.robustPitchRangeSemitones = high - low;
        }

        if (voicedFrames < 8 || result.voicedActiveRatio < 0.25f)
            result.issues |= tooLittlePitchedAudio;
        if (result.ambiguousFrameRatio >= 0.16f)
            result.issues |= competingPitchCandidates;
        if (result.discontinuityRate >= 0.015f
            || (result.robustPitchRangeSemitones >= 20.0f
                && result.discontinuityRate >= 0.002f))
            result.issues |= unstablePitchTrack;
        if (result.octaveCorrectionRate >= 0.015f
            || (result.robustPitchRangeSemitones >= 20.0f
                && result.octaveCorrectionRate >= 0.01f))
            result.issues |= frequentOctaveRepair;
        if (result.robustPitchRangeSemitones >= 24.0f)
            result.issues |= excessivePitchRange;

        const bool unsafe = voicedFrames < 8 || result.voicedActiveRatio < 0.25f
            || result.ambiguousFrameRatio >= 0.20f
            || result.octaveCorrectionRate >= 0.08f
            || (result.discontinuityRate >= 0.04f
                && result.robustPitchRangeSemitones >= 24.0f);
        result.level = unsafe ? SuitabilityLevel::unsuitable
            : result.issues == noSuitabilityIssue ? SuitabilityLevel::suitable
                                                   : SuitabilityLevel::review;
        result.confidence = std::clamp (1.0f
            - 1.8f * result.ambiguousFrameRatio
            - 2.5f * result.discontinuityRate
            - 1.5f * result.octaveCorrectionRate
            - std::max (0.0f, result.robustPitchRangeSemitones - 16.0f) / 32.0f
            - std::max (0.0f, 0.55f - result.voicedActiveRatio), 0.0f, 1.0f);
        return result;
    }

    inline Analysis analyse (const float* input, int sampleCount, double sampleRate,
                             Options requested = {},
                             const std::function<bool()>& shouldCancel = {})
    {
        Analysis result;
        if (input == nullptr || sampleCount <= 0 || ! std::isfinite (sampleRate)
            || sampleRate < 8000.0 || sampleRate > 768000.0
            || ! std::isfinite (requested.minHz)
            || ! std::isfinite (requested.maxHz)
            || ! std::isfinite (requested.clarityThreshold)
            || ! std::isfinite (requested.peakThresholdRatio)
            || ! std::isfinite (requested.rmsThreshold)
            || ! std::isfinite (requested.sibilanceHighFrequencyRatio)
            || ! std::isfinite (requested.sibilanceZeroCrossingRate)
            || ! std::isfinite (requested.noteSplitSemitones)
            || ! std::isfinite (requested.noteSplitPersistenceSeconds)
            || ! std::isfinite (requested.bridgeGapSeconds)
            || ! std::isfinite (requested.minimumNoteSeconds))
            return result;

        for (int sample = 0; sample < sampleCount; ++sample)
            if (! std::isfinite (input[sample])
                || std::abs (input[sample]) > maximumAnalysisSampleMagnitude)
                return result;

        result.sampleRate = sampleRate;

        auto options = requested;
        options.frameSize = std::clamp (options.frameSize, 256, 8192);
        options.hopSize = std::clamp (options.hopSize, 32, options.frameSize);
        options.minHz = std::clamp (options.minHz, 30.0f, 1000.0f);
        options.maxHz = std::clamp (options.maxHz, options.minHz + 1.0f, 4000.0f);
        options.clarityThreshold = std::clamp (options.clarityThreshold, 0.1f, 0.99f);
        options.peakThresholdRatio = std::clamp (options.peakThresholdRatio, 0.8f, 0.999f);
        options.rmsThreshold = std::max (1.0e-6f, options.rmsThreshold);
        options.noteSplitSemitones = std::clamp (options.noteSplitSemitones, 0.25f, 12.0f);
        options.noteSplitPersistenceSeconds = std::clamp (
            options.noteSplitPersistenceSeconds, 0.0, 0.5);
        options.bridgeGapSeconds = std::clamp (options.bridgeGapSeconds, 0.0, 0.25);
        options.minimumNoteSeconds = std::clamp (options.minimumNoteSeconds, 0.01, 1.0);

        std::vector<float> window ((size_t) options.frameSize);
        for (int start = 0; start + options.frameSize <= sampleCount; start += options.hopSize)
        {
            if (shouldCancel && shouldCancel())
            {
                result.cancelled = true;
                result.frames.clear();
                return result;
            }
            double mean = 0.0;
            for (int index = 0; index < options.frameSize; ++index)
                mean += input[start + index];
            mean /= (double) options.frameSize;

            double energy = 0.0, highEnergy = 0.0;
            int zeroCrossings = 0;
            float previous = 0.0f;
            for (int index = 0; index < options.frameSize; ++index)
            {
                const float centred = input[start + index] - (float) mean;
                // NSDF normalises lag energy itself. A window taper biases its
                // peak on short vocal frames, so retain the centred waveform.
                window[(size_t) index] = centred;
                energy += (double) centred * centred;
                if (index > 0)
                {
                    const float high = centred - previous;
                    highEnergy += (double) high * high;
                    if ((centred >= 0.0f) != (previous >= 0.0f)) ++zeroCrossings;
                }
                previous = centred;
            }
            const float rms = (float) std::sqrt (energy / (double) options.frameSize);
            const float highRatio = energy > 1.0e-15
                ? (float) std::clamp (highEnergy / (2.0 * energy), 0.0, 1.0) : 0.0f;
            const float zcr = (float) zeroCrossings / (float) (options.frameSize - 1);
            const auto estimate = rms >= options.rmsThreshold
                ? detectPitch (window.data(), options.frameSize, sampleRate,
                               options.minHz, options.maxHz, options.clarityThreshold,
                               options.peakThresholdRatio)
                : PitchEstimate {};

            PitchFrame frame;
            frame.sample = start + options.frameSize / 2;
            frame.seconds = (double) frame.sample / sampleRate;
            frame.rms = rms;
            frame.highFrequencyRatio = highRatio;
            frame.hz = estimate.hz;
            frame.clarity = estimate.clarity;
            frame.ambiguity = estimate.ambiguity;
            if (estimate.hz > 0.0f)
            {
                frame.kind = FrameKind::voiced;
                frame.midi = (float) midiNoteForHz (estimate.hz);
            }
            else if (rms >= options.rmsThreshold
                     && highRatio >= options.sibilanceHighFrequencyRatio
                     && zcr >= options.sibilanceZeroCrossingRate)
                frame.kind = FrameKind::sibilant;
            result.frames.push_back (frame);
        }

        // Prefer the unmodified detector path, but permit a short octave-folded
        // run when avoiding it would require two implausible octave jumps. The
        // per-frame shift cost makes a sustained real octave cheaper to retain.
        result.octaveCorrectedFrames = stabiliseShortOctaveErrors (result.frames);

        // Three-frame median filtering removes isolated detector hops while the
        // raw clarity and time points remain available to the editor.
        std::vector<float> smoothed (result.frames.size(), 0.0f);
        for (size_t index = 0; index < result.frames.size(); ++index)
        {
            if (result.frames[index].kind != FrameKind::voiced) continue;
            std::vector<float> local;
            for (int offset = -1; offset <= 1; ++offset)
            {
                const auto candidate = (std::ptrdiff_t) index + offset;
                if (candidate >= 0 && candidate < (std::ptrdiff_t) result.frames.size()
                    && result.frames[(size_t) candidate].kind == FrameKind::voiced)
                    local.push_back (result.frames[(size_t) candidate].midi);
            }
            smoothed[index] = median (std::move (local));
        }

        // Note identity needs a slower contour than the editor/render curve. A
        // centred median spanning roughly one common vibrato cycle suppresses
        // expressive modulation without flattening the detailed pitch points kept
        // above. Do not smooth across consonants or silence.
        std::vector<float> segmentationPitch = smoothed;
        const int segmentationRadius = std::max (1, (int) std::lround (
            0.085 * sampleRate / options.hopSize));
        for (size_t index = 0; index < result.frames.size(); ++index)
        {
            if (result.frames[index].kind != FrameKind::voiced) continue;
            std::vector<float> local { smoothed[index] };
            for (int distance = 1; distance <= segmentationRadius; ++distance)
            {
                const auto candidate = (std::ptrdiff_t) index - distance;
                if (candidate < 0
                    || result.frames[(size_t) candidate].kind != FrameKind::voiced)
                    break;
                local.push_back (smoothed[(size_t) candidate]);
            }
            for (int distance = 1; distance <= segmentationRadius; ++distance)
            {
                const auto candidate = index + (size_t) distance;
                if (candidate >= result.frames.size()
                    || result.frames[candidate].kind != FrameKind::voiced)
                    break;
                local.push_back (smoothed[candidate]);
            }
            segmentationPitch[index] = median (std::move (local));
        }

        const int maximumGapFrames = std::max (0,
            (int) std::floor (options.bridgeGapSeconds * sampleRate / options.hopSize));
        const int minimumSplitFrames = std::max (1, (int) std::ceil (
            options.noteSplitPersistenceSeconds * sampleRate / options.hopSize));
        std::vector<size_t> current;
        std::vector<size_t> pendingSplit;
        int pendingPitchState = 0;
        int pendingStableFrames = 0;
        int gapFrames = 0;
        auto clearPendingSplit = [&]
        {
            pendingSplit.clear();
            pendingPitchState = 0;
            pendingStableFrames = 0;
        };
        auto finishNote = [&]
        {
            if (current.empty()) return;
            Note note;
            note.startSeconds = std::max (0.0, result.frames[current.front()].seconds
                - 0.5 * options.hopSize / sampleRate);
            note.endSeconds = std::min ((double) sampleCount / sampleRate,
                result.frames[current.back()].seconds + 0.5 * options.hopSize / sampleRate);
            std::vector<float> pitches;
            double weightedClarity = 0.0, clarityWeight = 0.0;
            for (const auto index : current)
            {
                const auto& frame = result.frames[index];
                pitches.push_back (smoothed[index]);
                note.curve.push_back ({ frame.seconds, frame.midi, frame.clarity });
                weightedClarity += frame.clarity * frame.rms;
                clarityWeight += frame.rms;
            }
            note.centerMidi = median (std::move (pitches));
            note.confidence = clarityWeight > 0.0
                ? (float) std::clamp (weightedClarity / clarityWeight, 0.0, 1.0) : 0.0f;
            if (note.endSeconds - note.startSeconds >= options.minimumNoteSeconds)
            {
                note.id = (int) result.notes.size() + 1;
                result.notes.push_back (std::move (note));
            }
            current.clear();
            gapFrames = 0;
        };

        for (size_t index = 0; index < result.frames.size(); ++index)
        {
            if (result.frames[index].kind != FrameKind::voiced)
            {
                current.insert (current.end(), pendingSplit.begin(), pendingSplit.end());
                clearPendingSplit();
                if (! current.empty() && ++gapFrames > maximumGapFrames) finishNote();
                continue;
            }
            if (! current.empty())
            {
                // Keep the established note as a stationary anchor. A short rolling
                // median follows a sung transition and can merge an entire scale into
                // one note. Requiring a different rounded pitch region supplies
                // hysteresis: vibrato may leave the anchor briefly, but it returns
                // before the persistence window while a real transition can travel
                // through intermediate pitches into another sustained note.
                std::vector<float> establishedPitches;
                establishedPitches.reserve (current.size());
                for (const auto item : current)
                    establishedPitches.push_back (segmentationPitch[item]);
                const float establishedPitch = median (std::move (establishedPitches));
                const int establishedState = (int) std::lround (establishedPitch);
                const int candidateState = (int) std::lround (segmentationPitch[index]);
                const bool outsideEstablishedNote = candidateState != establishedState
                    && std::abs (segmentationPitch[index] - establishedPitch)
                        > options.noteSplitSemitones;
                if (outsideEstablishedNote)
                {
                    pendingSplit.push_back (index);
                    if (candidateState == pendingPitchState)
                        ++pendingStableFrames;
                    else
                    {
                        pendingPitchState = candidateState;
                        pendingStableFrames = 1;
                    }
                    if (pendingStableFrames >= minimumSplitFrames)
                    {
                        const auto stableStart = pendingSplit.end() - pendingStableFrames;
                        current.insert (current.end(), pendingSplit.begin(), stableStart);
                        std::vector<size_t> next (stableStart, pendingSplit.end());
                        finishNote();
                        current = std::move (next);
                        clearPendingSplit();
                    }
                    continue;
                }
            }
            current.insert (current.end(), pendingSplit.begin(), pendingSplit.end());
            clearPendingSplit();
            current.push_back (index);
            gapFrames = 0;
        }
        current.insert (current.end(), pendingSplit.begin(), pendingSplit.end());
        clearPendingSplit();
        finishNote();

        // Keep unpitched/sibilant ranges separate so a future renderer can
        // preserve consonants instead of pitch-shifting them with the vowel.
        size_t spanStart = 0;
        while (spanStart < result.frames.size())
        {
            const auto kind = result.frames[spanStart].kind;
            if (kind == FrameKind::voiced) { ++spanStart; continue; }
            size_t spanEnd = spanStart + 1;
            while (spanEnd < result.frames.size() && result.frames[spanEnd].kind == kind)
                ++spanEnd;
            result.unpitched.push_back ({
                std::max (0.0, result.frames[spanStart].seconds
                    - 0.5 * options.hopSize / sampleRate),
                std::min ((double) sampleCount / sampleRate,
                    result.frames[spanEnd - 1].seconds + 0.5 * options.hopSize / sampleRate),
                kind });
            spanStart = spanEnd;
        }
        result.suitability = evaluateSuitability (result, options.rmsThreshold);
        return result;
    }

    struct NoteEdit
    {
        bool useTarget = false;
        float targetMidi = 60.0f;
        float pitchCenter = 1.0f; // blend source center toward target
        float drift = 1.0f;       // retain broad within-note movement
        float modulation = 1.0f;  // retain vibrato/detail around the broad trend
        float formantSemitones = 0.0f;
        float gainDb = 0.0f;
    };

    inline constexpr double minimumVibratoDurationSeconds = 0.35;
    inline constexpr std::size_t minimumVibratoCurvePoints = 24;
    inline constexpr double minimumVibratoResidualRmsSemitones = 0.50;
    inline constexpr double minimumVibratoPeriodicity = 0.60;
    inline constexpr double minimumVibratoRateHz = 4.0;
    inline constexpr double maximumVibratoRateHz = 7.5;

    struct PitchModulationProfile
    {
        float residualRmsSemitones = 0.0f;
        float periodicity = 0.0f;
        float rateHz = 0.0f;

        bool isVibratoLike() const noexcept
        {
            return residualRmsSemitones >= minimumVibratoResidualRmsSemitones
                && periodicity >= minimumVibratoPeriodicity
                && rateHz >= minimumVibratoRateHz
                && rateHz <= maximumVibratoRateHz;
        }
    };

    inline PitchModulationProfile pitchModulationProfile (const Note& note)
    {
        PitchModulationProfile result;
        const double duration = note.endSeconds - note.startSeconds;
        if (! std::isfinite (duration)
            || duration < minimumVibratoDurationSeconds
            || note.curve.size() < minimumVibratoCurvePoints)
            return result;
        const double curveDuration = note.curve.back().seconds
            - note.curve.front().seconds;
        const double step = curveDuration / (double) (note.curve.size() - 1);
        if (! std::isfinite (step) || step <= 0.0) return result;

        std::vector<double> residual;
        residual.reserve (note.curve.size());
        const double first = note.curve.front().midi;
        const double last = note.curve.back().midi;
        for (const auto& point : note.curve)
        {
            if (! std::isfinite (point.seconds) || ! std::isfinite (point.midi))
                return {};
            const double position = std::clamp (
                (point.seconds - note.startSeconds) / duration, 0.0, 1.0);
            residual.push_back (point.midi
                - (first + (last - first) * position));
        }
        double mean = 0.0;
        for (const auto value : residual) mean += value;
        mean /= (double) residual.size();
        double totalEnergy = 0.0;
        for (auto& value : residual)
        {
            value -= mean;
            totalEnergy += value * value;
        }
        result.residualRmsSemitones = (float) std::sqrt (
            totalEnergy / (double) residual.size());

        const int minimumLag = std::max (
            1, (int) std::lround (1.0 / (9.0 * step)));
        const int maximumLag = std::min ((int) residual.size() / 2,
            (int) std::lround (1.0 / (4.0 * step)));
        for (int lag = minimumLag; lag <= maximumLag; ++lag)
        {
            double product = 0.0;
            double leftEnergy = 0.0;
            double rightEnergy = 0.0;
            for (size_t index = 0;
                 index + (size_t) lag < residual.size(); ++index)
            {
                const double left = residual[index];
                const double right = residual[index + (size_t) lag];
                product += left * right;
                leftEnergy += left * left;
                rightEnergy += right * right;
            }
            const double denominator = std::sqrt (leftEnergy * rightEnergy);
            const float correlation = denominator > 1.0e-12
                ? (float) (product / denominator) : 0.0f;
            if (correlation > result.periodicity)
            {
                result.periodicity = correlation;
                result.rateHz = (float) (1.0 / (lag * step));
            }
        }
        return result;
    }

    inline float sourcePitchAt (const Note& note, double seconds)
    {
        if (note.curve.empty()) return note.centerMidi;
        if (seconds <= note.curve.front().seconds) return note.curve.front().midi;
        if (seconds >= note.curve.back().seconds) return note.curve.back().midi;
        const auto right = std::upper_bound (note.curve.begin(), note.curve.end(), seconds,
            [] (double time, const PitchPoint& point) { return time < point.seconds; });
        const auto left = std::prev (right);
        const double span = std::max (1.0e-9, right->seconds - left->seconds);
        const float amount = (float) ((seconds - left->seconds) / span);
        return left->midi + (right->midi - left->midi) * amount;
    }

    inline float editedPitchAt (const Note& note, double seconds, NoteEdit requested)
    {
        requested.targetMidi = std::clamp (requested.targetMidi, 0.0f, 127.0f);
        requested.pitchCenter = std::clamp (requested.pitchCenter, 0.0f, 1.0f);
        requested.drift = std::clamp (requested.drift, 0.0f, 2.0f);
        requested.modulation = std::clamp (requested.modulation, 0.0f, 2.0f);
        const float source = sourcePitchAt (note, seconds);
        const float first = note.curve.empty() ? note.centerMidi : note.curve.front().midi;
        const float last = note.curve.empty() ? note.centerMidi : note.curve.back().midi;
        const double length = std::max (1.0e-9, note.endSeconds - note.startSeconds);
        const float position = (float) std::clamp ((seconds - note.startSeconds) / length, 0.0, 1.0);
        const float broad = first + (last - first) * position;
        const float residual = source - broad;
        const float target = requested.useTarget ? requested.targetMidi : note.centerMidi;
        const float editedCenter = note.centerMidi
            + (target - note.centerMidi) * requested.pitchCenter;
        const float sourceDrift = broad - note.centerMidi;
        return std::clamp (editedCenter + sourceDrift * requested.drift
            + residual * requested.modulation, 0.0f, 127.0f);
    }
}
