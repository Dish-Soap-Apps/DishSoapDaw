#pragma once

#include "Ids.h"
#include "MusicMath.h"
#include "../../shared/dsp/VocalPitchAnalysis.h"
#include "../../shared/dsp/VocalPitchRender.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_data_structures/juce_data_structures.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace dishsoap::vocal_project
{
    constexpr int cacheProtocol = 4;
    constexpr int maximumDecodedChannels = 256;
    constexpr int maximumDecodedSamples = 500000000;
    constexpr size_t maximumNotes = 100000;
    constexpr size_t maximumProtectionSpans = 200000;
    constexpr size_t maximumCurvePoints = 2000000;
    constexpr size_t maximumEncodedCurveBytes = 32u * 1024u * 1024u;

    inline juce::String fingerprintDecodedAudio (const juce::AudioBuffer<float>& audio,
                                                  double sampleRate,
                                                  const std::function<bool()>& shouldCancel = {})
    {
        if (audio.getNumChannels() <= 0
            || audio.getNumChannels() > maximumDecodedChannels
            || audio.getNumSamples() <= 0
            || audio.getNumSamples() > maximumDecodedSamples
            || ! std::isfinite (sampleRate)
            || sampleRate < 8000.0 || sampleRate > 768000.0)
            return {};
        static constexpr std::uint64_t offset = 1469598103934665603ull;
        static constexpr std::uint64_t prime = 1099511628211ull;
        std::uint64_t hash = offset;
        const auto addByte = [&hash] (std::uint8_t byte)
        {
            hash ^= byte;
            hash *= prime;
        };
        const auto add32 = [&addByte] (std::uint32_t value)
        {
            for (int shift = 0; shift < 32; shift += 8)
                addByte ((std::uint8_t) ((value >> shift) & 0xffu));
        };
        const auto add64 = [&addByte] (std::uint64_t value)
        {
            for (int shift = 0; shift < 64; shift += 8)
                addByte ((std::uint8_t) ((value >> shift) & 0xffu));
        };
        std::uint64_t sampleRateBits = 0;
        static_assert (sizeof (sampleRateBits) == sizeof (sampleRate));
        std::memcpy (&sampleRateBits, &sampleRate, sizeof (sampleRate));
        add64 (sampleRateBits);
        add32 ((std::uint32_t) std::max (0, audio.getNumChannels()));
        add32 ((std::uint32_t) std::max (0, audio.getNumSamples()));
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            {
                if ((sample & 8191) == 0 && shouldCancel && shouldCancel()) return {};
                std::uint32_t bits = 0;
                const float value = audio.getSample (channel, sample);
                if (! std::isfinite (value)
                    || std::abs (value)
                        > dsp::vocal::maximumAnalysisSampleMagnitude)
                    return {};
                static_assert (sizeof (bits) == sizeof (value));
                std::memcpy (&bits, &value, sizeof (value));
                add32 (bits);
            }
        std::ostringstream text;
        text << std::hex << std::setfill ('0') << std::setw (16) << hash;
        return juce::String (text.str());
    }

    inline juce::String encodeCurve (const std::vector<dsp::vocal::PitchPoint>& curve)
    {
        if (curve.size() > maximumCurvePoints) return {};
        juce::MemoryOutputStream stream;
        stream.writeInt ((int) curve.size());
        double previousSeconds = -1.0;
        for (const auto& point : curve)
        {
            const double millisecondsValue = point.seconds * 1000.0;
            if (! std::isfinite (point.seconds) || point.seconds < 0.0
                || point.seconds < previousSeconds
                || ! std::isfinite (millisecondsValue)
                || millisecondsValue
                    > (double) std::numeric_limits<std::uint32_t>::max()
                || ! std::isfinite (point.midi)
                || point.midi < 0.0f || point.midi > 127.0f
                || ! std::isfinite (point.clarity)
                || point.clarity < 0.0f || point.clarity > 1.0f)
                return {};
            const auto milliseconds =
                (std::uint32_t) std::llround (millisecondsValue);
            const int pitchCents = (int) std::lround (point.midi * 100.0f);
            const int clarity = (int) std::lround (point.clarity * 65535.0f);
            stream.writeInt ((int) milliseconds);
            stream.writeShort ((short) pitchCents);
            stream.writeShort ((short) (std::uint16_t) clarity);
            previousSeconds = point.seconds;
        }
        return stream.getMemoryBlock().toBase64Encoding();
    }

    inline bool decodeCurve (const juce::String& encoded,
                             std::vector<dsp::vocal::PitchPoint>& curve)
    {
        curve.clear();
        if (encoded.isEmpty() || encoded.getNumBytesAsUTF8() > maximumEncodedCurveBytes * 2)
            return false;
        juce::MemoryBlock bytes;
        if (! bytes.fromBase64Encoding (encoded) || bytes.getSize() < 4
            || bytes.getSize() > maximumEncodedCurveBytes)
            return false;
        juce::MemoryInputStream stream (bytes, false);
        const int count = stream.readInt();
        if (count < 0 || (size_t) count > maximumCurvePoints
            || bytes.getSize() != 4u + (size_t) count * 8u)
            return false;
        curve.reserve ((size_t) count);
        double previous = -1.0;
        for (int index = 0; index < count; ++index)
        {
            const auto milliseconds = (std::uint32_t) stream.readInt();
            const auto pitchCents = (std::uint16_t) stream.readShort();
            const auto clarity = (std::uint16_t) stream.readShort();
            const double seconds = milliseconds / 1000.0;
            if (seconds < previous || pitchCents > 12700) return false;
            curve.push_back ({ seconds, pitchCents / 100.0f,
                               clarity / 65535.0f });
            previous = seconds;
        }
        return true;
    }

    inline juce::ValueTree encodeAnalysis (const dsp::vocal::Analysis& analysis,
                                            const juce::String& fingerprint)
    {
        constexpr std::uint32_t knownIssues = dsp::vocal::tooLittlePitchedAudio
            | dsp::vocal::competingPitchCandidates | dsp::vocal::unstablePitchTrack
            | dsp::vocal::frequentOctaveRepair | dsp::vocal::excessivePitchRange;
        const auto unitValue = [] (float value)
        {
            return std::isfinite (value) && value >= 0.0f && value <= 1.0f;
        };
        const auto& suitability = analysis.suitability;
        const int suitabilityLevel = (int) suitability.level;
        if (analysis.cancelled || fingerprint.isEmpty()
            || analysis.notes.size() > maximumNotes
            || ! std::isfinite (analysis.sampleRate)
            || analysis.sampleRate < 8000.0 || analysis.sampleRate > 768000.0
            || suitabilityLevel < (int) dsp::vocal::SuitabilityLevel::suitable
            || suitabilityLevel > (int) dsp::vocal::SuitabilityLevel::unsuitable
            || (suitability.issues & ~knownIssues) != 0u
            || ! unitValue (suitability.confidence)
            || ! unitValue (suitability.voicedActiveRatio)
            || ! unitValue (suitability.ambiguousFrameRatio)
            || ! unitValue (suitability.discontinuityRate)
            || ! unitValue (suitability.octaveCorrectionRate)
            || ! std::isfinite (suitability.robustPitchRangeSemitones)
            || suitability.robustPitchRangeSemitones < 0.0f
            || suitability.robustPitchRangeSemitones > 127.0f
            || analysis.octaveCorrectedFrames < 0)
            return {};
        juce::ValueTree tree (ids::VocalAnalysis);
        tree.setProperty (ids::analysisVersion, cacheProtocol, nullptr);
        tree.setProperty (ids::analysisFingerprint, fingerprint, nullptr);
        tree.setProperty (ids::analysisSampleRate, analysis.sampleRate, nullptr);
        tree.setProperty (ids::analysisSuitability, (int) analysis.suitability.level, nullptr);
        tree.setProperty (ids::analysisSuitabilityIssues,
            (juce::int64) analysis.suitability.issues, nullptr);
        tree.setProperty (ids::analysisSuitabilityConfidence,
            analysis.suitability.confidence, nullptr);
        tree.setProperty (ids::analysisVoicedActiveRatio,
            analysis.suitability.voicedActiveRatio, nullptr);
        tree.setProperty (ids::analysisAmbiguousFrameRatio,
            analysis.suitability.ambiguousFrameRatio, nullptr);
        tree.setProperty (ids::analysisDiscontinuityRate,
            analysis.suitability.discontinuityRate, nullptr);
        tree.setProperty (ids::analysisOctaveCorrectionRate,
            analysis.suitability.octaveCorrectionRate, nullptr);
        tree.setProperty (ids::analysisRobustPitchRange,
            analysis.suitability.robustPitchRangeSemitones, nullptr);
        tree.setProperty (ids::analysisOctaveCorrectedFrames,
            analysis.octaveCorrectedFrames, nullptr);
        size_t totalPoints = 0;
        std::set<int> noteIds;
        double previousNoteStart = -1.0;
        double previousNoteEnd = -1.0;
        for (const auto& note : analysis.notes)
        {
            if (note.id <= 0 || ! noteIds.insert (note.id).second
                || ! std::isfinite (note.startSeconds)
                || ! std::isfinite (note.endSeconds)
                || note.startSeconds < 0.0
                || note.endSeconds <= note.startSeconds
                || note.startSeconds < previousNoteStart
                || note.startSeconds < previousNoteEnd
                || ! std::isfinite (note.centerMidi)
                || note.centerMidi < 0.0f || note.centerMidi > 127.0f
                || ! unitValue (note.confidence)
                || note.curve.empty())
                return {};
            for (const auto& point : note.curve)
                if (! std::isfinite (point.seconds)
                    || point.seconds < note.startSeconds
                    || point.seconds > note.endSeconds)
                    return {};
            totalPoints += note.curve.size();
            if (totalPoints > maximumCurvePoints) return {};
            const auto curve = encodeCurve (note.curve);
            if (! note.curve.empty() && curve.isEmpty()) return {};
            juce::ValueTree child (ids::VocalNoteAnalysis);
            child.setProperty (ids::noteId, note.id, nullptr);
            child.setProperty (ids::start, note.startSeconds, nullptr);
            child.setProperty (ids::length,
                note.endSeconds - note.startSeconds, nullptr);
            child.setProperty (ids::centerMidi, note.centerMidi, nullptr);
            child.setProperty (ids::confidence, note.confidence, nullptr);
            child.setProperty (ids::pitchCurve, curve, nullptr);
            tree.appendChild (child, nullptr);
            previousNoteStart = note.startSeconds;
            previousNoteEnd = note.endSeconds;
        }
        if (analysis.unpitched.size() > maximumProtectionSpans)
            return {};
        double previousSpanStart = -1.0;
        double previousSpanEnd = -1.0;
        for (const auto& span : analysis.unpitched)
        {
            if (! std::isfinite (span.startSeconds) || ! std::isfinite (span.endSeconds)
                || span.startSeconds < 0.0 || span.endSeconds <= span.startSeconds
                || span.startSeconds < previousSpanStart
                || span.startSeconds < previousSpanEnd
                || (int) span.kind < (int) dsp::vocal::FrameKind::unvoiced
                || (int) span.kind > (int) dsp::vocal::FrameKind::sibilant)
                return {};
            juce::ValueTree child (ids::VocalUnpitched);
            child.setProperty (ids::start, span.startSeconds, nullptr);
            child.setProperty (ids::length, span.endSeconds - span.startSeconds, nullptr);
            child.setProperty (ids::spanKind, (int) span.kind, nullptr);
            tree.appendChild (child, nullptr);
            previousSpanStart = span.startSeconds;
            previousSpanEnd = span.endSeconds;
        }
        return tree;
    }

    struct AnalysisResult
    {
        dsp::vocal::Analysis analysis;
        bool stale = false;
        juce::String error;
        bool ok() const noexcept { return error.isEmpty() && ! stale; }
    };

    inline AnalysisResult decodeAnalysis (const juce::ValueTree& tree,
                                           const juce::String& expectedFingerprint)
    {
        AnalysisResult result;
        if (! tree.hasType (ids::VocalAnalysis))
        {
            result.error = "Missing vocal analysis cache.";
            return result;
        }
        if ((int) tree.getProperty (ids::analysisVersion, 0) != cacheProtocol)
        {
            result.error = "Unsupported vocal analysis cache version.";
            return result;
        }
        if (! tree.hasProperty (ids::analysisFingerprint)
            || ! tree.hasProperty (ids::analysisSampleRate)
            || ! tree.hasProperty (ids::analysisSuitability)
            || ! tree.hasProperty (ids::analysisSuitabilityIssues)
            || ! tree.hasProperty (ids::analysisSuitabilityConfidence)
            || ! tree.hasProperty (ids::analysisVoicedActiveRatio)
            || ! tree.hasProperty (ids::analysisAmbiguousFrameRatio)
            || ! tree.hasProperty (ids::analysisDiscontinuityRate)
            || ! tree.hasProperty (ids::analysisOctaveCorrectionRate)
            || ! tree.hasProperty (ids::analysisRobustPitchRange)
            || ! tree.hasProperty (ids::analysisOctaveCorrectedFrames))
        {
            result.error = "Incomplete vocal analysis cache metadata.";
            return result;
        }
        const auto fingerprint = tree.getProperty (ids::analysisFingerprint).toString();
        if (expectedFingerprint.isEmpty() || fingerprint != expectedFingerprint)
        {
            result.stale = true;
            return result;
        }
        const double cachedSampleRate =
            (double) tree.getProperty (ids::analysisSampleRate, 0.0);
        const int cachedSuitability = (int) tree.getProperty (
            ids::analysisSuitability,
            (int) dsp::vocal::SuitabilityLevel::unsuitable);
        constexpr std::uint32_t knownIssues = dsp::vocal::tooLittlePitchedAudio
            | dsp::vocal::competingPitchCandidates | dsp::vocal::unstablePitchTrack
            | dsp::vocal::frequentOctaveRepair | dsp::vocal::excessivePitchRange;
        const auto cachedIssues = (std::uint32_t) (juce::int64)
            tree.getProperty (ids::analysisSuitabilityIssues, 0);
        const float cachedConfidence = (float) tree.getProperty (
            ids::analysisSuitabilityConfidence, 0.0f);
        const float cachedVoicedRatio = (float) tree.getProperty (
            ids::analysisVoicedActiveRatio, 0.0f);
        const float cachedAmbiguousRatio = (float) tree.getProperty (
            ids::analysisAmbiguousFrameRatio, 0.0f);
        const float cachedDiscontinuityRate = (float) tree.getProperty (
            ids::analysisDiscontinuityRate, 0.0f);
        const float cachedOctaveRate = (float) tree.getProperty (
            ids::analysisOctaveCorrectionRate, 0.0f);
        const float cachedPitchRange = (float) tree.getProperty (
            ids::analysisRobustPitchRange, 0.0f);
        const int cachedOctaveFrames = (int) tree.getProperty (
            ids::analysisOctaveCorrectedFrames, 0);
        const auto unitValue = [] (float value)
        {
            return std::isfinite (value) && value >= 0.0f && value <= 1.0f;
        };
        if (! std::isfinite (cachedSampleRate)
            || cachedSampleRate < 8000.0 || cachedSampleRate > 768000.0
            || cachedSuitability < (int) dsp::vocal::SuitabilityLevel::suitable
            || cachedSuitability > (int) dsp::vocal::SuitabilityLevel::unsuitable
            || (cachedIssues & ~knownIssues) != 0u
            || ! unitValue (cachedConfidence)
            || ! unitValue (cachedVoicedRatio)
            || ! unitValue (cachedAmbiguousRatio)
            || ! unitValue (cachedDiscontinuityRate)
            || ! unitValue (cachedOctaveRate)
            || ! std::isfinite (cachedPitchRange)
            || cachedPitchRange < 0.0f || cachedPitchRange > 127.0f
            || cachedOctaveFrames < 0)
        {
            result.error = "Malformed vocal analysis metadata.";
            return result;
        }
        result.analysis.sampleRate = cachedSampleRate;
        result.analysis.suitability.level =
            (dsp::vocal::SuitabilityLevel) cachedSuitability;
        result.analysis.suitability.issues = cachedIssues;
        result.analysis.suitability.confidence = cachedConfidence;
        result.analysis.suitability.voicedActiveRatio = cachedVoicedRatio;
        result.analysis.suitability.ambiguousFrameRatio = cachedAmbiguousRatio;
        result.analysis.suitability.discontinuityRate = cachedDiscontinuityRate;
        result.analysis.suitability.octaveCorrectionRate = cachedOctaveRate;
        result.analysis.suitability.robustPitchRangeSemitones = cachedPitchRange;
        result.analysis.octaveCorrectedFrames = cachedOctaveFrames;
        size_t points = 0;
        std::set<int> noteIds;
        double previousNoteStart = -1.0;
        double previousNoteEnd = -1.0;
        double previousSpanStart = -1.0;
        double previousSpanEnd = -1.0;
        for (const auto child : tree)
        {
            if (child.hasType (ids::VocalNoteAnalysis))
            {
                if (! child.hasProperty (ids::noteId)
                    || ! child.hasProperty (ids::start)
                    || ! child.hasProperty (ids::length)
                    || ! child.hasProperty (ids::centerMidi)
                    || ! child.hasProperty (ids::confidence)
                    || ! child.hasProperty (ids::pitchCurve))
                {
                    result.error = "Incomplete vocal note analysis.";
                    return result;
                }
                if (result.analysis.notes.size() >= maximumNotes)
                {
                    result.error = "Vocal analysis contains too many notes.";
                    return result;
                }
                dsp::vocal::Note note;
                note.id = (int) child.getProperty (ids::noteId, 0);
                note.startSeconds = (double) child.getProperty (ids::start, 0.0);
                const double noteLength =
                    (double) child.getProperty (ids::length, 0.0);
                note.endSeconds = note.startSeconds + noteLength;
                note.centerMidi =
                    (float) child.getProperty (ids::centerMidi, 60.0f);
                note.confidence =
                    (float) child.getProperty (ids::confidence, 0.0f);
                if (note.id <= 0 || ! noteIds.insert (note.id).second
                    || ! std::isfinite (note.startSeconds)
                    || ! std::isfinite (noteLength)
                    || ! std::isfinite (note.endSeconds)
                    || note.startSeconds < 0.0 || noteLength <= 0.0
                    || note.startSeconds < previousNoteStart
                    || note.startSeconds < previousNoteEnd - 0.001
                    || ! std::isfinite (note.centerMidi)
                    || note.centerMidi < 0.0f || note.centerMidi > 127.0f
                    || ! std::isfinite (note.confidence)
                    || note.confidence < 0.0f || note.confidence > 1.0f
                    || ! decodeCurve (child.getProperty (ids::pitchCurve).toString(), note.curve))
                {
                    result.error = "Malformed vocal note analysis.";
                    return result;
                }
                if (note.curve.empty())
                {
                    result.error = "Vocal note analysis has no pitch curve.";
                    return result;
                }
                for (const auto& point : note.curve)
                    if (point.seconds < note.startSeconds - 0.001
                        || point.seconds > note.endSeconds + 0.001)
                    {
                        result.error =
                            "Vocal pitch curve falls outside its note.";
                        return result;
                    }
                points += note.curve.size();
                if (points > maximumCurvePoints)
                {
                    result.error = "Vocal analysis contains too many pitch points.";
                    return result;
                }
                result.analysis.notes.push_back (std::move (note));
                previousNoteStart = result.analysis.notes.back().startSeconds;
                previousNoteEnd = result.analysis.notes.back().endSeconds;
            }
            else if (child.hasType (ids::VocalUnpitched))
            {
                if (result.analysis.unpitched.size()
                    >= maximumProtectionSpans)
                {
                    result.error =
                        "Vocal analysis contains too many protection spans.";
                    return result;
                }
                if (! child.hasProperty (ids::start)
                    || ! child.hasProperty (ids::length)
                    || ! child.hasProperty (ids::spanKind))
                {
                    result.error = "Incomplete vocal protection analysis.";
                    return result;
                }
                const double start =
                    (double) child.getProperty (ids::start, 0.0);
                const double length =
                    (double) child.getProperty (ids::length, 0.0);
                const double end = start + length;
                const int kind = (int) child.getProperty (
                    ids::spanKind, (int) dsp::vocal::FrameKind::unvoiced);
                if (! std::isfinite (start) || ! std::isfinite (length)
                    || ! std::isfinite (end) || start < 0.0 || length <= 0.0
                    || start < previousSpanStart
                    || start < previousSpanEnd
                    || kind < (int) dsp::vocal::FrameKind::unvoiced
                    || kind > (int) dsp::vocal::FrameKind::sibilant)
                {
                    result.error = "Malformed vocal protection analysis.";
                    return result;
                }
                result.analysis.unpitched.push_back (
                    { start, end, (dsp::vocal::FrameKind) kind });
                previousSpanStart = start;
                previousSpanEnd = end;
            }
            else
            {
                result.error = "Unexpected vocal analysis cache child.";
                return result;
            }
        }
        return result;
    }

    inline bool storeAnalysis (juce::ValueTree source,
                               const dsp::vocal::Analysis& analysis,
                               const juce::String& fingerprint)
    {
        if (! source.hasType (ids::Source) || source[ids::type].toString() != "audio")
            return false;
        auto encoded = encodeAnalysis (analysis, fingerprint);
        if (! encoded.isValid()) return false;
        if (auto old = source.getChildWithName (ids::VocalAnalysis); old.isValid())
            source.removeChild (old, nullptr);
        source.appendChild (encoded, nullptr); // derived cache: not an undo step
        return true;
    }

    struct NoteEdit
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

    inline NoteEdit sanitise (NoteEdit edit)
    {
        edit.noteId = std::max (1, edit.noteId);
        if (! std::isfinite (edit.targetMidi)) edit.targetMidi = 60.0f;
        if (! std::isfinite (edit.pitchCenter)) edit.pitchCenter = 1.0f;
        if (! std::isfinite (edit.drift)) edit.drift = 1.0f;
        if (! std::isfinite (edit.modulation)) edit.modulation = 1.0f;
        if (! std::isfinite (edit.formantSemitones)) edit.formantSemitones = 0.0f;
        if (! std::isfinite (edit.gainDb)) edit.gainDb = 0.0f;
        if (! std::isfinite (edit.timingOffsetSeconds)) edit.timingOffsetSeconds = 0.0;
        if (! std::isfinite (edit.timingScale)) edit.timingScale = 1.0f;
        if (! std::isfinite (edit.transition)) edit.transition = 0.5f;
        edit.targetMidi = std::clamp (edit.targetMidi, 0.0f, 127.0f);
        edit.pitchCenter = std::clamp (edit.pitchCenter, 0.0f, 1.0f);
        edit.drift = std::clamp (edit.drift, 0.0f, 2.0f);
        edit.modulation = std::clamp (edit.modulation, 0.0f, 2.0f);
        edit.formantSemitones = std::clamp (edit.formantSemitones, -12.0f, 12.0f);
        edit.gainDb = std::clamp (edit.gainDb, -60.0f, 24.0f);
        edit.timingOffsetSeconds = std::clamp (edit.timingOffsetSeconds, -10.0, 10.0);
        edit.timingScale = std::clamp (edit.timingScale, 0.25f, 4.0f);
        edit.transition = std::clamp (edit.transition, 0.0f, 1.0f);
        return edit;
    }

    inline std::vector<dsp::vocal::NoteRenderEdit> renderEdits (
        const std::vector<NoteEdit>& persistedEdits)
    {
        std::vector<dsp::vocal::NoteRenderEdit> result;
        result.reserve (persistedEdits.size());
        for (const auto& requested : persistedEdits)
        {
            const auto edit = sanitise (requested);
            result.push_back ({ edit.noteId, edit.useTarget, edit.targetMidi,
                edit.pitchCenter, edit.drift, edit.modulation,
                edit.formantSemitones, edit.gainDb, edit.timingOffsetSeconds,
                edit.timingScale, edit.transition });
        }
        return result;
    }

    inline juce::ValueTree editTree (NoteEdit requested)
    {
        const auto edit = sanitise (requested);
        juce::ValueTree tree (ids::VocalNoteEdit);
        tree.setProperty (ids::noteId, edit.noteId, nullptr);
        tree.setProperty (ids::useTarget, edit.useTarget, nullptr);
        tree.setProperty (ids::targetMidi, edit.targetMidi, nullptr);
        tree.setProperty (ids::pitchCenter, edit.pitchCenter, nullptr);
        tree.setProperty (ids::pitchDrift, edit.drift, nullptr);
        tree.setProperty (ids::pitchModulation, edit.modulation, nullptr);
        tree.setProperty (ids::formantShift, edit.formantSemitones, nullptr);
        tree.setProperty (ids::noteGainDb, edit.gainDb, nullptr);
        tree.setProperty (ids::timingOffset, edit.timingOffsetSeconds, nullptr);
        tree.setProperty (ids::timingScale, edit.timingScale, nullptr);
        tree.setProperty (ids::transitionAmount, edit.transition, nullptr);
        return tree;
    }

    inline NoteEdit readEdit (const juce::ValueTree& tree)
    {
        return sanitise ({
            (int) tree.getProperty (ids::noteId, 1),
            (bool) tree.getProperty (ids::useTarget, false),
            (float) tree.getProperty (ids::targetMidi, 60.0f),
            (float) tree.getProperty (ids::pitchCenter, 1.0f),
            (float) tree.getProperty (ids::pitchDrift, 1.0f),
            (float) tree.getProperty (ids::pitchModulation, 1.0f),
            (float) tree.getProperty (ids::formantShift, 0.0f),
            (float) tree.getProperty (ids::noteGainDb, 0.0f),
            (double) tree.getProperty (ids::timingOffset, 0.0),
            (float) tree.getProperty (ids::timingScale, 1.0f),
            (float) tree.getProperty (ids::transitionAmount, 0.5f) });
    }

    inline bool setClipNoteEdit (juce::ValueTree clip, const juce::String& fingerprint,
                                 NoteEdit requested, juce::UndoManager* undo)
    {
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()) return false;
        auto parent = clip.getChildWithName (ids::VocalPitchEdits);
        if (parent.isValid()
            && parent.getProperty (ids::analysisFingerprint).toString() != fingerprint)
        {
            clip.removeChild (parent, undo);
            parent = {};
        }
        if (! parent.isValid())
        {
            parent = juce::ValueTree (ids::VocalPitchEdits);
            parent.setProperty (ids::analysisFingerprint, fingerprint, nullptr);
            clip.appendChild (parent, undo);
        }
        const auto edit = sanitise (requested);
        for (auto child : parent)
            if (child.hasType (ids::VocalNoteEdit)
                && (int) child.getProperty (ids::noteId, 0) == edit.noteId)
            {
                parent.removeChild (child, undo);
                break;
            }
        parent.appendChild (editTree (edit), undo);
        return true;
    }

    inline bool setClipVocalEditsEnabled (
        juce::ValueTree clip, const juce::String& fingerprint,
        bool enabled, juce::UndoManager* undo)
    {
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()) return false;
        auto parent = clip.getChildWithName (ids::VocalPitchEdits);
        if (! parent.isValid()) return true; // no edit set: bypass is already bit-identical
        if (parent.getProperty (ids::analysisFingerprint).toString() != fingerprint)
            return false;
        const bool wasEnabled = (bool) parent.getProperty (ids::enabled, true);
        if (wasEnabled == enabled) return true;
        if (enabled)
            parent.removeProperty (ids::enabled, undo); // absent is the compatible default
        else
            parent.setProperty (ids::enabled, false, undo);
        return true;
    }

    inline bool removeClipNoteEdit (
        juce::ValueTree clip, const juce::String& fingerprint,
        int noteId, juce::UndoManager* undo)
    {
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty() || noteId <= 0)
            return false;
        auto parent = clip.getChildWithName (ids::VocalPitchEdits);
        if (! parent.isValid()) return true;
        if (parent.getProperty (ids::analysisFingerprint).toString() != fingerprint)
            return false;
        for (auto child : parent)
            if (child.hasType (ids::VocalNoteEdit)
                && (int) child.getProperty (ids::noteId, 0) == noteId)
            {
                parent.removeChild (child, undo);
                break;
            }
        const bool hasNoteEdits = std::any_of (parent.begin(), parent.end(), [] (const auto& child)
        {
            return child.hasType (ids::VocalNoteEdit);
        });
        if (! hasNoteEdits) clip.removeChild (parent, undo);
        return true;
    }

    inline bool clearClipNoteEdits (
        juce::ValueTree clip, const juce::String& fingerprint,
        juce::UndoManager* undo)
    {
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()) return false;
        const auto parent = clip.getChildWithName (ids::VocalPitchEdits);
        if (! parent.isValid()) return true;
        if (parent.getProperty (ids::analysisFingerprint).toString() != fingerprint)
            return false;
        clip.removeChild (parent, undo);
        return true;
    }

    inline bool resetClipVocalEditing (
        juce::ValueTree clip, const juce::String& fingerprint,
        juce::UndoManager* undo)
    {
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()) return false;
        const auto edits = clip.getChildWithName (ids::VocalPitchEdits);
        const auto structure = clip.getChildWithName (ids::VocalNoteStructure);
        if ((edits.isValid()
             && edits.getProperty (ids::analysisFingerprint).toString() != fingerprint)
            || (structure.isValid()
                && structure.getProperty (ids::analysisFingerprint).toString() != fingerprint))
            return false;
        if (edits.isValid()) clip.removeChild (edits, undo);
        if (structure.isValid()) clip.removeChild (structure, undo);
        return true;
    }

    inline bool discardStaleClipVocalEditing (
        juce::ValueTree clip, const juce::String& currentFingerprint,
        juce::UndoManager* undo)
    {
        if (! clip.hasType (ids::Clip) || currentFingerprint.isEmpty()) return false;
        std::vector<juce::ValueTree> staleChildren;
        for (auto child : clip)
            if (child.hasType (ids::VocalPitchEdits)
                || child.hasType (ids::VocalNoteStructure))
            {
                if (child.getProperty (ids::analysisFingerprint).toString()
                    == currentFingerprint)
                    return false; // never discard current-but-malformed state as "stale"
                staleChildren.push_back (child);
            }
        for (auto child : staleChildren) clip.removeChild (child, undo);
        return true;
    }

    struct EditResult
    {
        std::vector<NoteEdit> edits;
        bool stale = false;
        bool enabled = true;
        juce::String error;
        bool ok() const noexcept { return ! stale && error.isEmpty(); }
    };

    inline EditResult clipEdits (const juce::ValueTree& clip,
                                 const juce::String& expectedFingerprint)
    {
        EditResult result;
        juce::ValueTree parent;
        for (const auto child : clip)
            if (child.hasType (ids::VocalPitchEdits))
            {
                if (parent.isValid())
                {
                    result.error = "Duplicate vocal edit sets.";
                    return result;
                }
                parent = child;
            }
        if (! parent.isValid()) return result;
        if (expectedFingerprint.isEmpty()
            || parent.getProperty (ids::analysisFingerprint).toString() != expectedFingerprint)
        {
            result.stale = true;
            return result;
        }
        result.enabled = (bool) parent.getProperty (ids::enabled, true);
        if ((size_t) parent.getNumChildren() > maximumNotes)
        {
            result.error = "Vocal edit set exceeds the note limit.";
            return result;
        }
        std::set<int> seenIds;
        for (const auto child : parent)
        {
            if (! child.hasType (ids::VocalNoteEdit))
            {
                result.edits.clear();
                result.error = "Unexpected child in vocal edit set.";
                return result;
            }
            const int noteId = (int) child.getProperty (ids::noteId, 0);
            if (noteId <= 0 || ! seenIds.insert (noteId).second)
            {
                result.edits.clear();
                result.error = noteId <= 0 ? "Invalid vocal edit note ID."
                                           : "Duplicate vocal edit note ID.";
                return result;
            }
            const auto finite = [&child] (const juce::Identifier& property,
                                          double fallback)
            {
                return std::isfinite ((double) child.getProperty (property, fallback));
            };
            if (! finite (ids::targetMidi, 60.0)
                || ! finite (ids::pitchCenter, 1.0)
                || ! finite (ids::pitchDrift, 1.0)
                || ! finite (ids::pitchModulation, 1.0)
                || ! finite (ids::formantShift, 0.0)
                || ! finite (ids::noteGainDb, 0.0)
                || ! finite (ids::timingOffset, 0.0)
                || ! finite (ids::timingScale, 1.0)
                || ! finite (ids::transitionAmount, 0.5))
            {
                result.edits.clear();
                result.error = "Non-finite vocal note edit value.";
                return result;
            }
            result.edits.push_back (readEdit (child));
        }
        std::sort (result.edits.begin(), result.edits.end(), [] (const auto& left, const auto& right)
        {
            return left.noteId < right.noteId;
        });
        return result;
    }

    inline bool editTargetsResolve (const EditResult& persisted,
                                    const std::vector<dsp::vocal::Note>& notes)
    {
        if (! persisted.ok()) return false;
        std::set<int> noteIds;
        for (const auto& note : notes) noteIds.insert (note.id);
        return std::all_of (persisted.edits.begin(), persisted.edits.end(),
            [&noteIds] (const auto& edit)
            {
                return noteIds.find (edit.noteId) != noteIds.end();
            });
    }

    inline std::vector<dsp::vocal::NoteRenderEdit> renderEdits (
        const EditResult& persisted)
    {
        return ! persisted.ok() || ! persisted.enabled
            ? std::vector<dsp::vocal::NoteRenderEdit> {}
            : renderEdits (persisted.edits);
    }

    enum class PitchSnapMode { none, chromatic, projectScale };

    enum class AutomaticCorrectionStrength { conservative, strong };

    struct AutomaticCorrectionOptions
    {
        AutomaticCorrectionStrength strength = AutomaticCorrectionStrength::conservative;
        PitchSnapMode snap = PitchSnapMode::chromatic;
        int scaleRoot = 0;
        int scaleMode = 0;
        float minimumConfidence = 0.65f;
        double minimumDurationSeconds = 0.075;
    };

    struct AutomaticCorrectionResult
    {
        std::vector<NoteEdit> suggestions;
        size_t consideredNotes = 0;
        size_t skippedShortNotes = 0;
        size_t skippedLowConfidenceNotes = 0;
        size_t changedNotes = 0;
        bool blocked = false;
        bool applied = false;
        juce::String error;
    };

    inline float snappedTargetMidi (float requested, PitchSnapMode snap,
                                    int root = 0, int mode = 0) noexcept
    {
        if (! std::isfinite (requested)) return 60.0f;
        requested = std::clamp (requested, 0.0f, 127.0f);
        if (snap == PitchSnapMode::none) return requested;
        if (snap == PitchSnapMode::chromatic)
            return (float) std::lround (requested);

        const auto key = music::KeySignatureMap::sanitise ({ root, mode });
        int nearest = 0;
        float nearestDistance = std::numeric_limits<float>::max();
        for (int midi = 0; midi <= 127; ++midi)
            if (music::isInScale (midi, key.root, key.mode))
            {
                const float distance = std::abs ((float) midi - requested);
                // Ascending search deliberately keeps the lower pitch on an
                // exact tie, making the result deterministic across platforms.
                if (distance < nearestDistance - 1.0e-7f)
                {
                    nearest = midi;
                    nearestDistance = distance;
                }
            }
        return (float) nearest;
    }

    inline AutomaticCorrectionResult suggestAutomaticCorrections (
        const dsp::vocal::Analysis& analysis, AutomaticCorrectionOptions options = {})
    {
        AutomaticCorrectionResult result;
        result.consideredNotes = analysis.notes.size();
        if (! analysis.suitability.permitsAutomaticEditing())
        {
            result.blocked = true;
            result.error = "Source safety review blocks automatic vocal correction.";
            return result;
        }
        if (analysis.cancelled || analysis.notes.size() > maximumNotes
            || ! std::isfinite (options.minimumConfidence)
            || ! std::isfinite (options.minimumDurationSeconds)
            || options.minimumConfidence < 0.0f || options.minimumConfidence > 1.0f
            || options.minimumDurationSeconds < 0.01
            || options.minimumDurationSeconds > 1.0)
        {
            result.blocked = true;
            result.error = "Invalid automatic vocal-correction request.";
            return result;
        }
        std::set<int> noteIds;
        for (const auto& note : analysis.notes)
        {
            bool curveValid = note.curve.size() >= 2;
            double priorSeconds = -1.0;
            for (const auto& point : note.curve)
            {
                curveValid = curveValid && std::isfinite (point.seconds)
                    && std::isfinite (point.midi) && std::isfinite (point.clarity)
                    && point.seconds >= note.startSeconds - 1.0e-8
                    && point.seconds <= note.endSeconds + 1.0e-8
                    && point.seconds >= priorSeconds;
                priorSeconds = point.seconds;
            }
            if (note.id <= 0 || ! noteIds.insert (note.id).second
                || ! std::isfinite (note.startSeconds)
                || ! std::isfinite (note.endSeconds)
                || ! std::isfinite (note.centerMidi)
                || ! std::isfinite (note.confidence)
                || note.endSeconds <= note.startSeconds
                || note.centerMidi < 0.0f || note.centerMidi > 127.0f
                || note.confidence < 0.0f || note.confidence > 1.0f
                || ! curveValid)
            {
                result.suggestions.clear();
                result.blocked = true;
                result.error = "Malformed analysis blocks automatic vocal correction.";
                return result;
            }
            if (note.endSeconds - note.startSeconds < options.minimumDurationSeconds)
            {
                ++result.skippedShortNotes;
                continue;
            }
            if (note.confidence < options.minimumConfidence)
            {
                ++result.skippedLowConfidenceNotes;
                continue;
            }
            NoteEdit edit;
            edit.noteId = note.id;
            edit.useTarget = true;
            edit.targetMidi = snappedTargetMidi (
                note.centerMidi, options.snap, options.scaleRoot, options.scaleMode);
            if (options.strength == AutomaticCorrectionStrength::strong)
            {
                edit.pitchCenter = 1.0f;
                const bool preserveVibrato =
                    dsp::vocal::pitchModulationProfile (note).isVibratoLike();
                edit.drift = preserveVibrato ? 0.45f : 0.65f;
                edit.modulation = preserveVibrato ? 1.0f : 0.85f;
                edit.transition = 1.0f;
            }
            else
            {
                edit.pitchCenter = 0.35f;
                edit.drift = 0.90f;
                edit.modulation = 1.0f;
            }
            result.suggestions.push_back (edit);
        }
        return result;
    }

    struct PitchMoveResult
    {
        float targetMidi = 60.0f;
        bool applied = false;
        bool changed = false;
    };

    struct TimingMoveResult
    {
        double outputStartSeconds = 0.0;
        double timingOffsetSeconds = 0.0;
        bool applied = false;
        bool changed = false;
        bool renderPlanRejected = false;
    };

    struct TimingResizeResult
    {
        double outputEndSeconds = 0.0;
        float timingScale = 1.0f;
        bool applied = false;
        bool changed = false;
        bool renderPlanRejected = false;
    };

    struct NoteControlPatch
    {
        std::optional<float> pitchCenter;
        std::optional<float> drift;
        std::optional<float> modulation;
        std::optional<float> formantSemitones;
        std::optional<float> gainDb;
        std::optional<float> transition;
    };

    struct ControlEditResult
    {
        NoteEdit edit;
        bool applied = false;
        bool changed = false;
    };

    struct BatchEditResult
    {
        size_t requestedNotes = 0;
        size_t changedNotes = 0;
        bool applied = false;
    };

    struct TimingBatchEditResult
    {
        size_t requestedNotes = 0;
        size_t changedNotes = 0;
        double effectiveDeltaSeconds = 0.0;
        bool applied = false;
        bool renderPlanRejected = false;
    };

    constexpr int structureProtocol = 1;
    constexpr double minimumStructuredNoteSeconds = 0.020;

    struct StructuredNotesResult
    {
        std::vector<dsp::vocal::Note> notes;
        bool stale = false;
        juce::String error;
        bool ok() const noexcept { return ! stale && error.isEmpty(); }
    };

    inline dsp::vocal::Note makeStructuredNote (
        int id, double start, double end, const std::vector<dsp::vocal::Note>& sourceNotes)
    {
        dsp::vocal::Note result;
        result.id = id;
        result.startSeconds = start;
        result.endSeconds = end;
        double confidenceSum = 0.0;
        double confidenceWeight = 0.0;
        const dsp::vocal::Note* soleSource = nullptr;
        bool hasMultipleSources = false;
        for (const auto& source : sourceNotes)
        {
            const double segmentStart = std::max (start, source.startSeconds);
            const double segmentEnd = std::min (end, source.endSeconds);
            if (segmentEnd <= segmentStart) continue;
            if (soleSource == nullptr)
                soleSource = &source;
            else if (soleSource != &source)
                hasMultipleSources = true;
            const auto addPoint = [&result, &source] (double seconds)
            {
                result.curve.push_back ({ seconds,
                    dsp::vocal::sourcePitchAt (source, seconds), source.confidence });
            };
            addPoint (segmentStart);
            for (const auto& point : source.curve)
                if (point.seconds > segmentStart && point.seconds < segmentEnd)
                    result.curve.push_back (point);
            addPoint (segmentEnd);
            const double weight = segmentEnd - segmentStart;
            confidenceSum += source.confidence * weight;
            confidenceWeight += weight;
        }
        std::stable_sort (result.curve.begin(), result.curve.end(), [] (const auto& left,
                                                                        const auto& right)
        {
            return left.seconds < right.seconds;
        });
        result.curve.erase (std::unique (result.curve.begin(), result.curve.end(),
            [] (const auto& left, const auto& right)
            {
                return std::abs (left.seconds - right.seconds) < 1.0e-9;
            }), result.curve.end());
        std::vector<float> pitches;
        pitches.reserve (result.curve.size());
        for (const auto& point : result.curve) pitches.push_back (point.midi);
        // A split must not redefine the musical centre of either half. This
        // keeps inherited pitch edits continuous at the new internal edge.
        result.centerMidi = soleSource != nullptr && ! hasMultipleSources
            ? soleSource->centerMidi
            : (pitches.empty() ? 60.0f : dsp::vocal::median (std::move (pitches)));
        result.confidence = confidenceWeight > 0.0
            ? (float) (confidenceSum / confidenceWeight) : 0.0f;
        return result;
    }

    inline StructuredNotesResult structuredNotes (
        const juce::ValueTree& clip, const juce::String& expectedFingerprint,
        const dsp::vocal::Analysis& analysis)
    {
        StructuredNotesResult result;
        const auto structure = clip.getChildWithName (ids::VocalNoteStructure);
        if (! structure.isValid())
        {
            result.notes = analysis.notes;
            return result;
        }
        if (expectedFingerprint.isEmpty()
            || structure.getProperty (ids::analysisFingerprint).toString()
                != expectedFingerprint)
        {
            result.stale = true;
            return result;
        }
        if ((int) structure.getProperty (ids::structureVersion, 0) != structureProtocol
            || structure.getNumChildren() <= 0
            || (size_t) structure.getNumChildren() > maximumNotes)
        {
            result.error = "Malformed vocal note structure.";
            return result;
        }

        std::set<int> idsSeen;
        double priorEnd = -1.0;
        for (const auto child : structure)
        {
            const int id = (int) child.getProperty (ids::noteId, 0);
            const double start = (double) child.getProperty (ids::start,
                                                              std::numeric_limits<double>::quiet_NaN());
            const double end = start + (double) child.getProperty (ids::length,
                                                                    std::numeric_limits<double>::quiet_NaN());
            if (! child.hasType (ids::VocalNoteRegion) || id <= 0
                || ! idsSeen.insert (id).second || ! std::isfinite (start)
                || ! std::isfinite (end) || end - start < minimumStructuredNoteSeconds
                || (priorEnd >= 0.0 && start < priorEnd - 1.0e-8))
            {
                result.error = "Malformed vocal note region.";
                result.notes.clear();
                return result;
            }
            auto note = makeStructuredNote (id, start, end, analysis.notes);
            if (note.curve.empty())
            {
                result.error = "Vocal note region has no source analysis.";
                result.notes.clear();
                return result;
            }
            result.notes.push_back (std::move (note));
            priorEnd = end;
        }

        // Split/join may bridge an unpitched gap, but may never omit any part of
        // an analysed pitched region.
        for (const auto& source : analysis.notes)
        {
            double coveredUntil = source.startSeconds;
            for (const auto& region : result.notes)
            {
                if (region.endSeconds <= coveredUntil + 1.0e-9) continue;
                if (region.startSeconds > coveredUntil + 1.0e-8) break;
                coveredUntil = std::min (source.endSeconds, region.endSeconds);
                if (coveredUntil >= source.endSeconds - 1.0e-8) break;
            }
            if (coveredUntil < source.endSeconds - 1.0e-8)
            {
                result.error = "Vocal note structure omits analysed audio.";
                result.notes.clear();
                return result;
            }
        }
        return result;
    }

    struct ClipWindowState
    {
        dsp::vocal::Analysis analysis;
        std::vector<NoteEdit> edits;
        bool bypassed = false;
        bool stale = false;
        juce::String error;
        bool ok() const noexcept { return ! stale && error.isEmpty(); }
    };

    inline ClipWindowState resolveClipWindowState (
        const juce::ValueTree& clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& sourceAnalysis,
        double sourceStartSeconds, double sourceLengthSeconds)
    {
        ClipWindowState result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()
            || ! std::isfinite (sourceStartSeconds)
            || ! std::isfinite (sourceLengthSeconds)
            || sourceStartSeconds < 0.0 || sourceLengthSeconds <= 0.0)
        {
            result.error = "Invalid vocal clip source window.";
            return result;
        }
        const double sourceEndSeconds = sourceStartSeconds + sourceLengthSeconds;
        if (! std::isfinite (sourceEndSeconds) || sourceEndSeconds <= sourceStartSeconds)
        {
            result.error = "Invalid vocal clip source window.";
            return result;
        }
        const auto structured = structuredNotes (clip, fingerprint, sourceAnalysis);
        if (structured.stale)
        {
            result.stale = true;
            return result;
        }
        if (! structured.ok())
        {
            result.error = structured.error;
            return result;
        }
        const auto persisted = clipEdits (clip, fingerprint);
        if (persisted.stale)
        {
            result.stale = true;
            return result;
        }
        if (! editTargetsResolve (persisted, structured.notes))
        {
            result.error = persisted.error.isNotEmpty()
                ? persisted.error : "Vocal edit targets an unresolved note ID.";
            return result;
        }

        result.analysis = sourceAnalysis;
        result.analysis.frames.clear();
        result.analysis.notes.clear();
        result.analysis.unpitched.clear();
        result.bypassed = ! persisted.enabled;
        std::set<int> visibleIds;
        for (const auto& sourceNote : structured.notes)
        {
            const double clippedStart = std::max (sourceStartSeconds,
                                                   sourceNote.startSeconds);
            const double clippedEnd = std::min (sourceEndSeconds,
                                                 sourceNote.endSeconds);
            if (clippedEnd <= clippedStart) continue;
            auto note = makeStructuredNote (sourceNote.id, clippedStart, clippedEnd,
                                            structured.notes);
            if (note.curve.empty())
            {
                result.analysis.notes.clear();
                result.error = "Vocal clip window has no source analysis.";
                return result;
            }
            note.startSeconds -= sourceStartSeconds;
            note.endSeconds -= sourceStartSeconds;
            for (auto& point : note.curve) point.seconds -= sourceStartSeconds;
            result.analysis.notes.push_back (std::move (note));
            visibleIds.insert (sourceNote.id);
        }
        for (const auto& span : sourceAnalysis.unpitched)
        {
            const double clippedStart = std::max (sourceStartSeconds, span.startSeconds);
            const double clippedEnd = std::min (sourceEndSeconds, span.endSeconds);
            if (clippedEnd > clippedStart)
                result.analysis.unpitched.push_back ({
                    clippedStart - sourceStartSeconds,
                    clippedEnd - sourceStartSeconds, span.kind });
        }
        for (const auto& frame : sourceAnalysis.frames)
            if (frame.seconds >= sourceStartSeconds && frame.seconds < sourceEndSeconds)
            {
                auto local = frame;
                local.seconds -= sourceStartSeconds;
                const double localSample = local.seconds * sourceAnalysis.sampleRate;
                local.sample = ! std::isfinite (localSample) || localSample <= 0.0
                    ? 0 : localSample >= (double) std::numeric_limits<int>::max()
                        ? std::numeric_limits<int>::max()
                        : (int) std::llround (localSample);
                result.analysis.frames.push_back (local);
            }
        for (auto edit : persisted.edits)
            if (visibleIds.find (edit.noteId) != visibleIds.end())
            {
                const auto note = std::find_if (structured.notes.begin(),
                    structured.notes.end(), [&edit] (const auto& candidate)
                    {
                        return candidate.id == edit.noteId;
                    });
                if (note != structured.notes.end()
                    && sourceStartSeconds > note->startSeconds)
                    edit.timingOffsetSeconds += (sourceStartSeconds - note->startSeconds)
                        * (edit.timingScale - 1.0f);
                result.edits.push_back (edit);
            }
        return result;
    }

    inline juce::ValueTree ensureClipStructure (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, juce::UndoManager* undo)
    {
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()
            || analysis.notes.empty() || analysis.notes.size() > maximumNotes)
            return {};
        auto structure = clip.getChildWithName (ids::VocalNoteStructure);
        if (structure.isValid()
            && (structure.getProperty (ids::analysisFingerprint).toString() != fingerprint
                || (int) structure.getProperty (ids::structureVersion, 0) != structureProtocol))
        {
            clip.removeChild (structure, undo);
            structure = {};
        }
        if (auto edits = clip.getChildWithName (ids::VocalPitchEdits);
            edits.isValid()
            && edits.getProperty (ids::analysisFingerprint).toString() != fingerprint)
            clip.removeChild (edits, undo);
        if (structure.isValid()) return structure;

        structure = juce::ValueTree (ids::VocalNoteStructure);
        structure.setProperty (ids::structureVersion, structureProtocol, nullptr);
        structure.setProperty (ids::analysisFingerprint, fingerprint, nullptr);
        for (const auto& note : analysis.notes)
        {
            if (note.id <= 0 || ! std::isfinite (note.startSeconds)
                || ! std::isfinite (note.endSeconds)
                || note.endSeconds - note.startSeconds < minimumStructuredNoteSeconds)
                return {};
            juce::ValueTree region (ids::VocalNoteRegion);
            region.setProperty (ids::noteId, note.id, nullptr);
            region.setProperty (ids::start, note.startSeconds, nullptr);
            region.setProperty (ids::length, note.endSeconds - note.startSeconds, nullptr);
            structure.appendChild (region, nullptr);
        }
        clip.appendChild (structure, undo);
        return structure;
    }

    inline juce::ValueTree findNoteEdit (juce::ValueTree clip,
                                         const juce::String& fingerprint, int noteId)
    {
        const auto edits = clip.getChildWithName (ids::VocalPitchEdits);
        if (! edits.isValid()
            || edits.getProperty (ids::analysisFingerprint).toString() != fingerprint)
            return {};
        for (auto child : edits)
            if (child.hasType (ids::VocalNoteEdit)
                && (int) child.getProperty (ids::noteId, 0) == noteId)
                return child;
        return {};
    }

    inline bool equivalentTonalEdits (NoteEdit left, NoteEdit right)
    {
        left = sanitise (left);
        right = sanitise (right);
        const auto close = [] (double a, double b) { return std::abs (a - b) < 1.0e-7; };
        return left.useTarget == right.useTarget && close (left.targetMidi, right.targetMidi)
            && close (left.pitchCenter, right.pitchCenter) && close (left.drift, right.drift)
            && close (left.modulation, right.modulation)
            && close (left.formantSemitones, right.formantSemitones)
            && close (left.gainDb, right.gainDb)
            && close (left.transition, right.transition);
    }

    inline bool equivalentEditState (NoteEdit left, NoteEdit right)
    {
        left = sanitise (left);
        right = sanitise (right);
        return left.noteId == right.noteId && equivalentTonalEdits (left, right)
            && std::abs (left.timingOffsetSeconds - right.timingOffsetSeconds) < 1.0e-9
            && std::abs (left.timingScale - right.timingScale) < 1.0e-7f;
    }

    inline bool editsCanJoin (NoteEdit left, NoteEdit right,
                              double leftStart, double rightStart)
    {
        left = sanitise (left);
        right = sanitise (right);
        if (! equivalentTonalEdits (left, right)
            || std::abs (left.timingScale - right.timingScale) >= 1.0e-7f)
            return false;
        // A split offsets the right edit so both pieces describe one continuous
        // affine timing map. Recognise that relationship when joining again.
        const double expectedRightOffset = left.timingOffsetSeconds
            + (rightStart - leftStart) * (left.timingScale - 1.0f);
        return std::abs (right.timingOffsetSeconds - expectedRightOffset) < 1.0e-7;
    }

    inline bool timingMapsConnect (NoteEdit left, NoteEdit right,
                                   double leftStart, double rightStart)
    {
        left = sanitise (left);
        right = sanitise (right);
        if (std::abs (left.timingScale - right.timingScale) >= 1.0e-7f)
            return false;
        const double expectedRightOffset = left.timingOffsetSeconds
            + (rightStart - leftStart) * (left.timingScale - 1.0f);
        return std::abs (right.timingOffsetSeconds - expectedRightOffset) < 1.0e-7;
    }

    inline int splitClipNote (juce::ValueTree clip, const juce::String& fingerprint,
                              const dsp::vocal::Analysis& analysis, int noteId,
                              double splitSeconds, juce::UndoManager* undo)
    {
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok() || ! std::isfinite (splitSeconds)) return 0;
        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return 0;
        int maximumId = 0;
        const dsp::vocal::Note* target = nullptr;
        for (const auto& note : current.notes)
        {
            maximumId = std::max (maximumId, note.id);
            if (note.id == noteId) target = &note;
        }
        for (const auto& note : analysis.notes) maximumId = std::max (maximumId, note.id);
        if (target == nullptr || maximumId == std::numeric_limits<int>::max()
            || splitSeconds - target->startSeconds < minimumStructuredNoteSeconds
            || target->endSeconds - splitSeconds < minimumStructuredNoteSeconds)
            return 0;

        auto structure = ensureClipStructure (clip, fingerprint, analysis, undo);
        if (! structure.isValid()) return 0;
        int regionIndex = -1;
        for (int index = 0; index < structure.getNumChildren(); ++index)
            if ((int) structure.getChild (index).getProperty (ids::noteId, 0) == noteId)
                regionIndex = index;
        if (regionIndex < 0) return 0;
        auto left = structure.getChild (regionIndex);
        const double start = (double) left.getProperty (ids::start, 0.0);
        const double end = start + (double) left.getProperty (ids::length, 0.0);

        const int rightId = maximumId + 1;
        juce::ValueTree right (ids::VocalNoteRegion);
        right.setProperty (ids::noteId, rightId, nullptr);
        right.setProperty (ids::start, splitSeconds, nullptr);
        right.setProperty (ids::length, end - splitSeconds, nullptr);
        left.setProperty (ids::length, splitSeconds - start, undo);
        structure.addChild (right, regionIndex + 1, undo);

        if (auto sourceEdit = findNoteEdit (clip, fingerprint, noteId); sourceEdit.isValid())
        {
            auto inherited = readEdit (sourceEdit);
            inherited.noteId = rightId;
            inherited.timingOffsetSeconds += (splitSeconds - start)
                * (inherited.timingScale - 1.0f);
            clip.getChildWithName (ids::VocalPitchEdits).appendChild (
                editTree (inherited), undo);
        }
        return rightId;
    }

    inline bool joinClipNotes (juce::ValueTree clip, const juce::String& fingerprint,
                               const dsp::vocal::Analysis& analysis, int leftId, int rightId,
                               juce::UndoManager* undo)
    {
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok()) return false;
        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return false;
        int leftIndex = -1, rightIndex = -1;
        for (int index = 0; index < (int) current.notes.size(); ++index)
        {
            const int id = current.notes[(size_t) index].id;
            if (id == leftId) leftIndex = index;
            if (id == rightId) rightIndex = index;
        }
        if (leftIndex < 0 || rightIndex != leftIndex + 1) return false;
        const double start = current.notes[(size_t) leftIndex].startSeconds;
        const double rightStart = current.notes[(size_t) rightIndex].startSeconds;
        const double rightEnd = current.notes[(size_t) rightIndex].endSeconds;
        auto leftEdit = findNoteEdit (clip, fingerprint, leftId);
        auto rightEdit = findNoteEdit (clip, fingerprint, rightId);
        if (leftEdit.isValid() && rightEdit.isValid()
            && ! editsCanJoin (readEdit (leftEdit), readEdit (rightEdit),
                               start, rightStart))
            return false;

        auto structure = ensureClipStructure (clip, fingerprint, analysis, undo);
        if (! structure.isValid()) return false;
        auto left = structure.getChild (leftIndex);
        left.setProperty (ids::length, rightEnd - start, undo);
        structure.removeChild (rightIndex, undo);

        if (rightEdit.isValid())
        {
            if (leftEdit.isValid())
                clip.getChildWithName (ids::VocalPitchEdits).removeChild (rightEdit, undo);
            else
            {
                const auto edit = sanitise (readEdit (rightEdit));
                rightEdit.setProperty (ids::timingOffset,
                    edit.timingOffsetSeconds
                        - (rightStart - start) * (edit.timingScale - 1.0f), undo);
                rightEdit.setProperty (ids::noteId, leftId, undo);
            }
        }
        return true;
    }

    inline bool resizeClipNoteBoundary (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, int leftId, int rightId,
        double boundarySeconds, juce::UndoManager* undo)
    {
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok() || ! std::isfinite (boundarySeconds)) return false;
        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return false;
        int leftIndex = -1, rightIndex = -1;
        for (int index = 0; index < (int) current.notes.size(); ++index)
        {
            const int id = current.notes[(size_t) index].id;
            if (id == leftId) leftIndex = index;
            if (id == rightId) rightIndex = index;
        }
        if (leftIndex < 0 || rightIndex != leftIndex + 1) return false;
        const auto& leftNote = current.notes[(size_t) leftIndex];
        const auto& rightNote = current.notes[(size_t) rightIndex];
        if (boundarySeconds - leftNote.startSeconds < minimumStructuredNoteSeconds
            || rightNote.endSeconds - boundarySeconds < minimumStructuredNoteSeconds)
            return false;
        if (makeStructuredNote (leftId, leftNote.startSeconds, boundarySeconds,
                                analysis.notes).curve.empty()
            || makeStructuredNote (rightId, boundarySeconds, rightNote.endSeconds,
                                   analysis.notes).curve.empty())
            return false;

        auto leftEdit = findNoteEdit (clip, fingerprint, leftId);
        auto rightEdit = findNoteEdit (clip, fingerprint, rightId);
        const bool preserveContinuousTiming = leftEdit.isValid() && rightEdit.isValid()
            && editsCanJoin (readEdit (leftEdit), readEdit (rightEdit),
                             leftNote.startSeconds, rightNote.startSeconds);

        auto structure = ensureClipStructure (clip, fingerprint, analysis, undo);
        if (! structure.isValid()) return false;
        auto leftRegion = structure.getChild (leftIndex);
        auto rightRegion = structure.getChild (rightIndex);
        leftRegion.setProperty (ids::length,
            boundarySeconds - leftNote.startSeconds, undo);
        rightRegion.setProperty (ids::start, boundarySeconds, undo);
        rightRegion.setProperty (ids::length,
            rightNote.endSeconds - boundarySeconds, undo);

        if (preserveContinuousTiming)
        {
            const auto edit = sanitise (readEdit (leftEdit));
            rightEdit.setProperty (ids::timingOffset,
                edit.timingOffsetSeconds
                    + (boundarySeconds - leftNote.startSeconds)
                        * (edit.timingScale - 1.0f), undo);
        }
        return true;
    }

    inline PitchMoveResult moveClipNotePitch (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, int noteId, float requestedTargetMidi,
        PitchSnapMode snap, int root, int mode, juce::UndoManager* undo)
    {
        PitchMoveResult result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()
            || ! std::isfinite (requestedTargetMidi) || noteId <= 0)
            return result;
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok() || std::none_of (current.notes.begin(), current.notes.end(),
            [noteId] (const auto& note) { return note.id == noteId; }))
            return result;

        result.targetMidi = snappedTargetMidi (requestedTargetMidi, snap, root, mode);
        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return result;
        const auto existing = std::find_if (persisted.edits.begin(), persisted.edits.end(),
            [noteId] (const auto& edit) { return edit.noteId == noteId; });
        auto edit = existing != persisted.edits.end() ? *existing : NoteEdit {};
        edit.noteId = noteId;
        if (edit.useTarget && std::abs (edit.targetMidi - result.targetMidi) < 1.0e-7f)
        {
            result.applied = true;
            return result;
        }
        edit.useTarget = true;
        edit.targetMidi = result.targetMidi;
        result.applied = setClipNoteEdit (clip, fingerprint, edit, undo);
        result.changed = result.applied;
        return result;
    }

    inline TimingMoveResult moveClipNoteTiming (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, int noteId,
        double requestedOutputStartSeconds, double durationSeconds,
        double gridSeconds, juce::UndoManager* undo)
    {
        TimingMoveResult result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty() || noteId <= 0
            || ! std::isfinite (requestedOutputStartSeconds)
            || ! std::isfinite (durationSeconds) || durationSeconds <= 0.0
            || ! std::isfinite (gridSeconds) || gridSeconds < 0.0)
            return result;
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok()) return result;
        const auto note = std::find_if (current.notes.begin(), current.notes.end(),
            [noteId] (const auto& candidate) { return candidate.id == noteId; });
        if (note == current.notes.end()) return result;

        result.outputStartSeconds = gridSeconds > 0.0
            ? music::quantizeTime (requestedOutputStartSeconds, gridSeconds)
            : requestedOutputStartSeconds;
        if (result.outputStartSeconds < 0.0
            || result.outputStartSeconds > durationSeconds)
            return result;
        result.timingOffsetSeconds = result.outputStartSeconds - note->startSeconds;
        if (result.timingOffsetSeconds < -10.0 || result.timingOffsetSeconds > 10.0)
            return result;

        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return result;
        auto proposedEdits = persisted.edits;
        auto existing = std::find_if (proposedEdits.begin(), proposedEdits.end(),
            [noteId] (const auto& edit) { return edit.noteId == noteId; });
        NoteEdit proposed = existing != proposedEdits.end() ? *existing : NoteEdit {};
        proposed.noteId = noteId;
        proposed.timingOffsetSeconds = result.timingOffsetSeconds;
        proposed = sanitise (proposed);
        if (existing != proposedEdits.end())
            *existing = proposed;
        else
            proposedEdits.push_back (proposed);

        auto structuredAnalysis = analysis;
        structuredAnalysis.notes = current.notes;
        dsp::vocal::RenderPlanOptions options;
        options.automaticEditing = false;
        const auto plan = dsp::vocal::buildRenderPlan (
            structuredAnalysis, renderEdits (proposedEdits), durationSeconds, options);
        if (! plan.canRender())
        {
            result.renderPlanRejected = true;
            return result;
        }

        if (auto stored = findNoteEdit (clip, fingerprint, noteId); stored.isValid())
        {
            const auto prior = readEdit (stored);
            if (std::abs (prior.timingOffsetSeconds - result.timingOffsetSeconds) < 1.0e-9)
            {
                result.applied = true;
                return result;
            }
        }
        else if (std::abs (result.timingOffsetSeconds) < 1.0e-9)
        {
            result.applied = true;
            return result;
        }
        result.applied = setClipNoteEdit (clip, fingerprint, proposed, undo);
        result.changed = result.applied;
        return result;
    }

    inline TimingResizeResult resizeClipNoteTiming (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, int noteId,
        double requestedOutputEndSeconds, double durationSeconds,
        double gridSeconds, juce::UndoManager* undo)
    {
        TimingResizeResult result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty() || noteId <= 0
            || ! std::isfinite (requestedOutputEndSeconds)
            || ! std::isfinite (durationSeconds) || durationSeconds <= 0.0
            || ! std::isfinite (gridSeconds) || gridSeconds < 0.0)
            return result;
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok()) return result;
        const auto note = std::find_if (current.notes.begin(), current.notes.end(),
            [noteId] (const auto& candidate) { return candidate.id == noteId; });
        if (note == current.notes.end()) return result;

        result.outputEndSeconds = gridSeconds > 0.0
            ? music::quantizeTime (requestedOutputEndSeconds, gridSeconds)
            : requestedOutputEndSeconds;
        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return result;
        auto proposedEdits = persisted.edits;
        auto existing = std::find_if (proposedEdits.begin(), proposedEdits.end(),
            [noteId] (const auto& edit) { return edit.noteId == noteId; });
        NoteEdit proposed = existing != proposedEdits.end() ? *existing : NoteEdit {};
        proposed.noteId = noteId;
        const double outputStart = note->startSeconds + proposed.timingOffsetSeconds;
        const double sourceLength = note->endSeconds - note->startSeconds;
        if (result.outputEndSeconds <= outputStart || result.outputEndSeconds > durationSeconds
            || sourceLength <= 0.0)
        {
            result.renderPlanRejected = true;
            return result;
        }
        const double requestedScale = (result.outputEndSeconds - outputStart) / sourceLength;
        if (! std::isfinite (requestedScale) || requestedScale < 0.25
            || requestedScale > 4.0)
        {
            result.renderPlanRejected = true;
            return result;
        }
        result.timingScale = (float) requestedScale;
        proposed.timingScale = result.timingScale;
        proposed = sanitise (proposed);
        if (existing != proposedEdits.end())
            *existing = proposed;
        else
            proposedEdits.push_back (proposed);

        auto structuredAnalysis = analysis;
        structuredAnalysis.notes = current.notes;
        dsp::vocal::RenderPlanOptions options;
        options.automaticEditing = false;
        const auto plan = dsp::vocal::buildRenderPlan (
            structuredAnalysis, renderEdits (proposedEdits), durationSeconds, options);
        if (! plan.canRender())
        {
            result.renderPlanRejected = true;
            return result;
        }

        if (auto stored = findNoteEdit (clip, fingerprint, noteId); stored.isValid())
        {
            if (std::abs (readEdit (stored).timingScale - result.timingScale) < 1.0e-7f)
            {
                result.applied = true;
                return result;
            }
        }
        else if (std::abs (result.timingScale - 1.0f) < 1.0e-7f)
        {
            result.applied = true;
            return result;
        }
        result.applied = setClipNoteEdit (clip, fingerprint, proposed, undo);
        result.changed = result.applied;
        return result;
    }

    inline ControlEditResult updateClipNoteControls (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, int noteId,
        const NoteControlPatch& patch, juce::UndoManager* undo)
    {
        ControlEditResult result;
        result.edit.noteId = std::max (1, noteId);
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty() || noteId <= 0)
            return result;
        const auto finite = [] (const std::optional<float>& value)
        {
            return ! value.has_value() || std::isfinite (*value);
        };
        if (! finite (patch.pitchCenter) || ! finite (patch.drift)
            || ! finite (patch.modulation) || ! finite (patch.formantSemitones)
            || ! finite (patch.gainDb) || ! finite (patch.transition))
            return result;
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok() || std::none_of (current.notes.begin(), current.notes.end(),
            [noteId] (const auto& note) { return note.id == noteId; }))
            return result;

        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return result;
        const auto existing = std::find_if (persisted.edits.begin(), persisted.edits.end(),
            [noteId] (const auto& edit) { return edit.noteId == noteId; });
        const auto before = existing != persisted.edits.end() ? *existing : result.edit;
        result.edit = before;
        const bool hasPatch = patch.pitchCenter.has_value() || patch.drift.has_value()
            || patch.modulation.has_value() || patch.formantSemitones.has_value()
            || patch.gainDb.has_value() || patch.transition.has_value();
        if (! hasPatch)
        {
            result.applied = true;
            return result;
        }
        if (patch.pitchCenter) result.edit.pitchCenter = *patch.pitchCenter;
        if (patch.drift) result.edit.drift = *patch.drift;
        if (patch.modulation) result.edit.modulation = *patch.modulation;
        if (patch.formantSemitones)
            result.edit.formantSemitones = *patch.formantSemitones;
        if (patch.gainDb) result.edit.gainDb = *patch.gainDb;
        if (patch.transition) result.edit.transition = *patch.transition;
        result.edit = sanitise (result.edit);

        NoteEdit defaults;
        defaults.noteId = noteId;
        if ((existing == persisted.edits.end() && equivalentEditState (result.edit, defaults))
            || (existing != persisted.edits.end()
                && equivalentEditState (result.edit, before)))
        {
            result.applied = true;
            return result;
        }
        result.applied = setClipNoteEdit (clip, fingerprint, result.edit, undo);
        result.changed = result.applied;
        return result;
    }

    inline AutomaticCorrectionResult applyAutomaticClipCorrections (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, AutomaticCorrectionOptions options,
        juce::UndoManager* undo)
    {
        AutomaticCorrectionResult result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty())
        {
            result.blocked = true;
            result.error = "Invalid automatic vocal-correction target.";
            return result;
        }
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (current.stale)
        {
            result.blocked = true;
            result.error = "Vocal note structure belongs to another analysis.";
            return result;
        }
        if (! current.ok())
        {
            result.blocked = true;
            result.error = current.error;
            return result;
        }
        auto structuredAnalysis = analysis;
        structuredAnalysis.notes = current.notes;
        result = suggestAutomaticCorrections (structuredAnalysis, options);
        if (result.blocked) return result;

        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes))
        {
            result.blocked = true;
            result.error = persisted.error.isNotEmpty()
                ? persisted.error : "Vocal edit targets an unresolved note ID.";
            return result;
        }
        std::unordered_map<int, NoteEdit> existing;
        existing.reserve (persisted.edits.size());
        for (const auto& edit : persisted.edits) existing[edit.noteId] = edit;
        std::vector<NoteEdit> changes;
        changes.reserve (result.suggestions.size());
        for (const auto& suggestion : result.suggestions)
        {
            const auto found = existing.find (suggestion.noteId);
            NoteEdit changed = found != existing.end() ? found->second : NoteEdit {};
            changed.noteId = suggestion.noteId;
            changed.useTarget = suggestion.useTarget;
            changed.targetMidi = suggestion.targetMidi;
            changed.pitchCenter = suggestion.pitchCenter;
            changed.drift = suggestion.drift;
            changed.modulation = suggestion.modulation;
            if (found == existing.end()) changed.transition = suggestion.transition;
            changed = sanitise (changed);
            if (found == existing.end()
                || ! equivalentEditState (changed, found->second))
                changes.push_back (changed);
        }
        for (const auto& change : changes)
            if (! setClipNoteEdit (clip, fingerprint, change, undo))
            {
                result.blocked = true;
                result.error = "Automatic vocal corrections could not be persisted.";
                return result;
            }
        result.changedNotes = changes.size();
        result.applied = true;
        return result;
    }

    inline BatchEditResult removeClipNoteEdits (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, std::vector<int> noteIds,
        juce::UndoManager* undo)
    {
        BatchEditResult result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()
            || noteIds.size() > maximumNotes)
            return result;
        std::sort (noteIds.begin(), noteIds.end());
        noteIds.erase (std::unique (noteIds.begin(), noteIds.end()), noteIds.end());
        result.requestedNotes = noteIds.size();
        if (noteIds.empty())
        {
            result.applied = true;
            return result;
        }
        if (noteIds.front() <= 0) return result;

        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok()) return result;
        std::set<int> resolvedIds;
        for (const auto& note : current.notes) resolvedIds.insert (note.id);
        if (std::any_of (noteIds.begin(), noteIds.end(), [&resolvedIds] (int id)
            { return resolvedIds.find (id) == resolvedIds.end(); }))
            return result;

        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return result;
        std::set<int> selectedIds (noteIds.begin(), noteIds.end());
        auto parent = clip.getChildWithName (ids::VocalPitchEdits);
        if (! parent.isValid())
        {
            result.applied = true;
            return result;
        }
        std::vector<juce::ValueTree> removals;
        for (auto child : parent)
            if (selectedIds.find ((int) child.getProperty (ids::noteId, 0))
                != selectedIds.end())
                removals.push_back (child);
        if (removals.empty())
        {
            result.applied = true;
            return result;
        }
        for (auto child : removals) parent.removeChild (child, undo);
        result.changedNotes = removals.size();
        if (parent.getNumChildren() == 0) clip.removeChild (parent, undo);
        result.applied = true;
        return result;
    }

    inline BatchEditResult transposeClipNotes (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, std::vector<int> noteIds,
        float deltaSemitones, PitchSnapMode snap, int root, int mode,
        juce::UndoManager* undo)
    {
        BatchEditResult result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()
            || ! std::isfinite (deltaSemitones) || noteIds.size() > maximumNotes)
            return result;
        std::sort (noteIds.begin(), noteIds.end());
        noteIds.erase (std::unique (noteIds.begin(), noteIds.end()), noteIds.end());
        result.requestedNotes = noteIds.size();
        if (noteIds.empty())
        {
            result.applied = true;
            return result;
        }
        if (noteIds.front() <= 0) return result;

        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok()) return result;
        std::unordered_map<int, const dsp::vocal::Note*> notesById;
        notesById.reserve (current.notes.size());
        for (const auto& note : current.notes) notesById[note.id] = &note;
        if (std::any_of (noteIds.begin(), noteIds.end(), [&notesById] (int id)
            { return notesById.find (id) == notesById.end(); }))
            return result;

        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return result;
        std::unordered_map<int, NoteEdit> editsById;
        editsById.reserve (persisted.edits.size());
        for (const auto& edit : persisted.edits) editsById[edit.noteId] = edit;

        std::vector<NoteEdit> changes;
        changes.reserve (noteIds.size());
        for (const int id : noteIds)
        {
            const auto existing = editsById.find (id);
            NoteEdit edit = existing != editsById.end() ? existing->second : NoteEdit {};
            edit.noteId = id;
            const auto* note = notesById[id];
            const float startingTarget = edit.useTarget ? edit.targetMidi : note->centerMidi;
            const float target = snappedTargetMidi (
                startingTarget + deltaSemitones, snap, root, mode);
            if (! edit.useTarget && std::abs (target - note->centerMidi) < 1.0e-7f)
                continue;
            auto changed = edit;
            changed.useTarget = true;
            changed.targetMidi = target;
            changed = sanitise (changed);
            if (existing == editsById.end()
                || ! equivalentEditState (changed, existing->second))
                changes.push_back (changed);
        }

        for (const auto& change : changes)
            if (! setClipNoteEdit (clip, fingerprint, change, undo))
                return result; // prevalidation makes this unreachable for valid project state
        result.changedNotes = changes.size();
        result.applied = true;
        return result;
    }

    inline BatchEditResult updateClipNotesControls (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, std::vector<int> noteIds,
        const NoteControlPatch& patch, juce::UndoManager* undo)
    {
        BatchEditResult result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()
            || noteIds.size() > maximumNotes)
            return result;
        const auto finite = [] (const std::optional<float>& value)
        {
            return ! value.has_value() || std::isfinite (*value);
        };
        if (! finite (patch.pitchCenter) || ! finite (patch.drift)
            || ! finite (patch.modulation) || ! finite (patch.formantSemitones)
            || ! finite (patch.gainDb) || ! finite (patch.transition))
            return result;
        std::sort (noteIds.begin(), noteIds.end());
        noteIds.erase (std::unique (noteIds.begin(), noteIds.end()), noteIds.end());
        result.requestedNotes = noteIds.size();
        if (noteIds.empty())
        {
            result.applied = true;
            return result;
        }
        if (noteIds.front() <= 0) return result;
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok()) return result;
        std::unordered_map<int, const dsp::vocal::Note*> notesById;
        notesById.reserve (current.notes.size());
        for (const auto& note : current.notes) notesById[note.id] = &note;
        if (std::any_of (noteIds.begin(), noteIds.end(), [&notesById] (int id)
            { return notesById.find (id) == notesById.end(); }))
            return result;

        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return result;
        std::unordered_map<int, NoteEdit> editsById;
        editsById.reserve (persisted.edits.size());
        for (const auto& edit : persisted.edits) editsById[edit.noteId] = edit;
        const bool hasPatch = patch.pitchCenter.has_value() || patch.drift.has_value()
            || patch.modulation.has_value() || patch.formantSemitones.has_value()
            || patch.gainDb.has_value() || patch.transition.has_value();
        if (! hasPatch)
        {
            result.applied = true;
            return result;
        }

        std::vector<NoteEdit> changes;
        changes.reserve (noteIds.size());
        for (const int id : noteIds)
        {
            const auto existing = editsById.find (id);
            NoteEdit changed = existing != editsById.end() ? existing->second : NoteEdit {};
            changed.noteId = id;
            if (patch.pitchCenter) changed.pitchCenter = *patch.pitchCenter;
            if (patch.drift) changed.drift = *patch.drift;
            if (patch.modulation) changed.modulation = *patch.modulation;
            if (patch.formantSemitones)
                changed.formantSemitones = *patch.formantSemitones;
            if (patch.gainDb) changed.gainDb = *patch.gainDb;
            if (patch.transition) changed.transition = *patch.transition;
            changed = sanitise (changed);
            NoteEdit defaults;
            defaults.noteId = id;
            if ((existing == editsById.end() && equivalentEditState (changed, defaults))
                || (existing != editsById.end()
                    && equivalentEditState (changed, existing->second)))
                continue;
            changes.push_back (changed);
        }
        for (const auto& change : changes)
            if (! setClipNoteEdit (clip, fingerprint, change, undo))
                return result;
        result.changedNotes = changes.size();
        result.applied = true;
        return result;
    }

    inline TimingBatchEditResult moveClipNotesTiming (
        juce::ValueTree clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& analysis, std::vector<int> noteIds,
        double requestedDeltaSeconds, double durationSeconds,
        double gridSeconds, juce::UndoManager* undo)
    {
        TimingBatchEditResult result;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty()
            || noteIds.size() > maximumNotes || ! std::isfinite (requestedDeltaSeconds)
            || ! std::isfinite (durationSeconds) || durationSeconds <= 0.0
            || ! std::isfinite (gridSeconds) || gridSeconds < 0.0)
            return result;
        std::sort (noteIds.begin(), noteIds.end());
        noteIds.erase (std::unique (noteIds.begin(), noteIds.end()), noteIds.end());
        result.requestedNotes = noteIds.size();
        if (noteIds.empty())
        {
            result.applied = true;
            return result;
        }
        if (noteIds.front() <= 0) return result;
        const auto current = structuredNotes (clip, fingerprint, analysis);
        if (! current.ok()) return result;
        std::unordered_map<int, const dsp::vocal::Note*> notesById;
        notesById.reserve (current.notes.size());
        for (const auto& note : current.notes) notesById[note.id] = &note;
        if (std::any_of (noteIds.begin(), noteIds.end(), [&notesById] (int id)
            { return notesById.find (id) == notesById.end(); }))
            return result;
        const auto persisted = clipEdits (clip, fingerprint);
        if (! editTargetsResolve (persisted, current.notes)) return result;
        std::unordered_map<int, NoteEdit> editsById;
        editsById.reserve (persisted.edits.size());
        for (const auto& edit : persisted.edits) editsById[edit.noteId] = edit;

        double earliestOutputStart = std::numeric_limits<double>::max();
        for (const int id : noteIds)
        {
            const auto existing = editsById.find (id);
            const double offset = existing != editsById.end()
                ? existing->second.timingOffsetSeconds : 0.0;
            earliestOutputStart = std::min (
                earliestOutputStart, notesById[id]->startSeconds + offset);
        }
        double requestedAnchor = earliestOutputStart + requestedDeltaSeconds;
        if (gridSeconds > 0.0)
            requestedAnchor = music::quantizeTime (requestedAnchor, gridSeconds);
        result.effectiveDeltaSeconds = requestedAnchor - earliestOutputStart;
        if (requestedAnchor < 0.0 || requestedAnchor > durationSeconds)
        {
            result.renderPlanRejected = true;
            return result;
        }

        auto proposedEdits = persisted.edits;
        std::unordered_map<int, size_t> proposedIndex;
        proposedIndex.reserve (proposedEdits.size() + noteIds.size());
        for (size_t index = 0; index < proposedEdits.size(); ++index)
            proposedIndex[proposedEdits[index].noteId] = index;
        std::vector<NoteEdit> changes;
        changes.reserve (noteIds.size());
        for (const int id : noteIds)
        {
            const auto existing = editsById.find (id);
            NoteEdit changed = existing != editsById.end() ? existing->second : NoteEdit {};
            changed.noteId = id;
            const double requestedOffset = changed.timingOffsetSeconds
                + result.effectiveDeltaSeconds;
            if (requestedOffset < -10.0 || requestedOffset > 10.0)
            {
                result.renderPlanRejected = true;
                return result;
            }
            changed.timingOffsetSeconds = requestedOffset;
            changed = sanitise (changed);
            if (existing != editsById.end()
                && equivalentEditState (changed, existing->second))
                continue;
            if (existing == editsById.end()
                && std::abs (changed.timingOffsetSeconds) < 1.0e-9)
                continue;
            changes.push_back (changed);
            const auto candidate = proposedIndex.find (id);
            if (candidate != proposedIndex.end())
                proposedEdits[candidate->second] = changed;
            else
            {
                proposedIndex[id] = proposedEdits.size();
                proposedEdits.push_back (changed);
            }
        }

        auto structuredAnalysis = analysis;
        structuredAnalysis.notes = current.notes;
        dsp::vocal::RenderPlanOptions options;
        options.automaticEditing = false;
        const auto plan = dsp::vocal::buildRenderPlan (
            structuredAnalysis, renderEdits (proposedEdits), durationSeconds, options);
        if (! plan.canRender())
        {
            result.renderPlanRejected = true;
            return result;
        }
        for (const auto& change : changes)
            if (! setClipNoteEdit (clip, fingerprint, change, undo))
                return result;
        result.changedNotes = changes.size();
        result.applied = true;
        return result;
    }

    inline dsp::vocal::Analysis applyStructure (
        const dsp::vocal::Analysis& analysis, const StructuredNotesResult& structure)
    {
        auto result = analysis;
        if (structure.ok()) result.notes = structure.notes;
        return result;
    }

    struct ClipRenderState
    {
        dsp::vocal::Analysis analysis;
        std::vector<dsp::vocal::NoteRenderEdit> edits;
        bool bypassed = false;
        bool stale = false;
        juce::String error;
        bool ok() const noexcept { return ! stale && error.isEmpty(); }
    };

    inline ClipRenderState resolveClipRenderState (
        const juce::ValueTree& clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& sourceAnalysis)
    {
        ClipRenderState result;
        result.analysis = sourceAnalysis;
        if (! clip.hasType (ids::Clip) || fingerprint.isEmpty())
        {
            result.error = "Invalid vocal clip render request.";
            return result;
        }
        const auto structure = structuredNotes (clip, fingerprint, sourceAnalysis);
        if (structure.stale)
        {
            result.stale = true;
            return result;
        }
        if (! structure.ok())
        {
            result.error = structure.error;
            return result;
        }
        const auto persisted = clipEdits (clip, fingerprint);
        if (persisted.stale)
        {
            result.stale = true;
            return result;
        }
        result.analysis = applyStructure (sourceAnalysis, structure);
        if (! persisted.ok())
        {
            result.error = persisted.error;
            return result;
        }
        if (! editTargetsResolve (persisted, result.analysis.notes))
        {
            result.error = "Vocal edit targets an unresolved note ID.";
            return result;
        }
        result.bypassed = ! persisted.enabled;
        result.edits = renderEdits (persisted);
        return result;
    }

    namespace detail
    {
    // Both consumers need the same clip-edge timing projection. Only playback
    // drops bypassed edits; the editor must retain them for display and editing.
    inline ClipRenderState resolveClipWindowProjection (
        const juce::ValueTree& clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& sourceAnalysis,
        double sourceStartSeconds, double sourceLengthSeconds,
        bool includeBypassedEdits)
    {
        ClipRenderState result;
        result.analysis = sourceAnalysis;
        const auto window = resolveClipWindowState (
            clip, fingerprint, sourceAnalysis, sourceStartSeconds, sourceLengthSeconds);
        if (window.stale)
        {
            result.stale = true;
            return result;
        }
        if (! window.ok())
        {
            result.error = window.error;
            return result;
        }
        result.analysis = window.analysis;
        result.bypassed = window.bypassed;
        const bool projectEdits = ! window.bypassed || includeBypassedEdits;
        auto localEdits = window.edits;
        const auto structured = structuredNotes (clip, fingerprint, sourceAnalysis);
        if (projectEdits && ! result.analysis.notes.empty()
            && std::abs (result.analysis.notes.front().startSeconds) < 1.0e-9)
        {
            const auto original = std::find_if (structured.notes.begin(), structured.notes.end(),
                [&result] (const auto& note)
                {
                    return note.id == result.analysis.notes.front().id;
                });
            auto firstEdit = std::find_if (localEdits.begin(), localEdits.end(),
                [&result] (const auto& edit)
                {
                    return edit.noteId == result.analysis.notes.front().id;
                });
            // A clip cut through a moved/stretched note has no access to audio
            // before its decoded window. Pin that cut to output zero, then
            // shift only structurally contiguous inherited pieces by the same
            // amount so their affine map stays continuous. The source-relative
            // project edit remains untouched and reappears when the edge extends.
            if (original != structured.notes.end()
                && original->startSeconds < sourceStartSeconds - 1.0e-9
                && firstEdit != localEdits.end())
            {
                const double boundaryDisplacement = firstEdit->timingOffsetSeconds;
                NoteEdit priorOriginal = *firstEdit;
                firstEdit->timingOffsetSeconds -= boundaryDisplacement;
                for (size_t noteIndex = 1; noteIndex < result.analysis.notes.size(); ++noteIndex)
                {
                    const auto& priorNote = result.analysis.notes[noteIndex - 1];
                    const auto& note = result.analysis.notes[noteIndex];
                    if (std::abs (priorNote.endSeconds - note.startSeconds) > 1.0e-8)
                        break;
                    auto edit = std::find_if (localEdits.begin(), localEdits.end(),
                        [&note] (const auto& candidate) { return candidate.noteId == note.id; });
                    if (edit == localEdits.end()
                        || ! timingMapsConnect (priorOriginal, *edit,
                                                priorNote.startSeconds, note.startSeconds))
                        break;
                    priorOriginal = *edit;
                    edit->timingOffsetSeconds -= boundaryDisplacement;
                }
            }
        }
        if (projectEdits && ! result.analysis.notes.empty()
            && std::abs (result.analysis.notes.back().endSeconds
                         - sourceLengthSeconds) < 1.0e-8)
        {
            const double sourceEndSeconds = sourceStartSeconds + sourceLengthSeconds;
            const auto original = std::find_if (structured.notes.begin(), structured.notes.end(),
                [&result] (const auto& note)
                {
                    return note.id == result.analysis.notes.back().id;
                });
            auto lastEdit = std::find_if (localEdits.begin(), localEdits.end(),
                [&result] (const auto& edit)
                {
                    return edit.noteId == result.analysis.notes.back().id;
                });
            // Symmetrically pin a cut through the trailing timing group to the
            // exact decoded-buffer end. If the same continuous group spans
            // both hard edges, no source audio exists on either side, so local
            // timing becomes identity while its tonal controls remain active.
            if (original != structured.notes.end()
                && original->endSeconds > sourceEndSeconds + 1.0e-9
                && lastEdit != localEdits.end())
            {
                size_t groupStart = result.analysis.notes.size() - 1;
                while (groupStart > 0)
                {
                    const auto& priorNote = result.analysis.notes[groupStart - 1];
                    const auto& note = result.analysis.notes[groupStart];
                    if (std::abs (priorNote.endSeconds - note.startSeconds) > 1.0e-8)
                        break;
                    const auto priorEdit = std::find_if (localEdits.begin(), localEdits.end(),
                        [&priorNote] (const auto& edit) { return edit.noteId == priorNote.id; });
                    const auto edit = std::find_if (localEdits.begin(), localEdits.end(),
                        [&note] (const auto& candidate) { return candidate.noteId == note.id; });
                    if (priorEdit == localEdits.end() || edit == localEdits.end()
                        || ! timingMapsConnect (*priorEdit, *edit,
                                                priorNote.startSeconds, note.startSeconds))
                        break;
                    --groupStart;
                }
                const auto& firstGroupNote = result.analysis.notes[groupStart];
                const auto originalFirst = std::find_if (
                    structured.notes.begin(), structured.notes.end(),
                    [&firstGroupNote] (const auto& note)
                    {
                        return note.id == firstGroupNote.id;
                    });
                const bool crossesBothEdges = groupStart == 0
                    && std::abs (firstGroupNote.startSeconds) < 1.0e-9
                    && originalFirst != structured.notes.end()
                    && originalFirst->startSeconds < sourceStartSeconds - 1.0e-9;
                if (crossesBothEdges)
                {
                    for (size_t noteIndex = groupStart;
                         noteIndex < result.analysis.notes.size(); ++noteIndex)
                    {
                        const int id = result.analysis.notes[noteIndex].id;
                        const auto edit = std::find_if (localEdits.begin(), localEdits.end(),
                            [id] (const auto& candidate) { return candidate.noteId == id; });
                        if (edit != localEdits.end())
                        {
                            edit->timingOffsetSeconds = 0.0;
                            edit->timingScale = 1.0f;
                        }
                    }
                }
                else
                {
                    const auto& lastNote = result.analysis.notes.back();
                    const double mappedEnd = lastNote.startSeconds
                        + lastEdit->timingOffsetSeconds
                        + (lastNote.endSeconds - lastNote.startSeconds)
                            * lastEdit->timingScale;
                    const double endDisplacement = sourceLengthSeconds - mappedEnd;
                    for (size_t noteIndex = groupStart;
                         noteIndex < result.analysis.notes.size(); ++noteIndex)
                    {
                        const int id = result.analysis.notes[noteIndex].id;
                        const auto edit = std::find_if (localEdits.begin(), localEdits.end(),
                            [id] (const auto& candidate) { return candidate.noteId == id; });
                        if (edit != localEdits.end())
                            edit->timingOffsetSeconds += endDisplacement;
                    }
                }
            }
        }
        result.edits = projectEdits ? renderEdits (localEdits)
                                   : std::vector<dsp::vocal::NoteRenderEdit> {};
        return result;
    }
    } // namespace detail

    inline ClipRenderState resolveClipWindowRenderState (
        const juce::ValueTree& clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& sourceAnalysis,
        double sourceStartSeconds, double sourceLengthSeconds)
    {
        return detail::resolveClipWindowProjection (
            clip, fingerprint, sourceAnalysis, sourceStartSeconds, sourceLengthSeconds, false);
    }

    inline ClipRenderState resolveClipWindowEditorState (
        const juce::ValueTree& clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& sourceAnalysis,
        double sourceStartSeconds, double sourceLengthSeconds)
    {
        return detail::resolveClipWindowProjection (
            clip, fingerprint, sourceAnalysis, sourceStartSeconds, sourceLengthSeconds, true);
    }

    inline dsp::vocal::NoteEditRenderResult renderClipNoteEdits (
        const juce::AudioBuffer<float>& input, double sampleRate,
        const juce::ValueTree& clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& sourceAnalysis,
        dsp::vocal::RenderPlanOptions planOptions = {},
        dsp::vocal::RenderOptions renderOptions = {})
    {
        const auto resolved = resolveClipRenderState (clip, fingerprint, sourceAnalysis);
        if (resolved.ok())
            return dsp::vocal::renderNoteEdits (input, sampleRate, resolved.analysis,
                                                resolved.edits, planOptions, renderOptions);
        dsp::vocal::NoteEditRenderResult result;
        result.audio.makeCopyOf (input);
        result.plan.invalidAnalysis = true;
        return result;
    }

    inline dsp::vocal::NoteEditRenderResult renderClipWindowNoteEdits (
        const juce::AudioBuffer<float>& input, double sampleRate,
        const juce::ValueTree& clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& sourceAnalysis, double sourceStartSeconds,
        dsp::vocal::RenderPlanOptions planOptions = {},
        dsp::vocal::RenderOptions renderOptions = {})
    {
        dsp::vocal::NoteEditRenderResult dry;
        if (renderOptions.shouldCancel && renderOptions.shouldCancel())
        {
            dry.cancelled = true;
            return dry;
        }
        if (! std::isfinite (sampleRate) || sampleRate <= 0.0
            || input.getNumChannels() <= 0 || input.getNumSamples() <= 0)
        {
            dry.audio.makeCopyOf (input);
            dry.plan.invalidAnalysis = true;
            return dry;
        }
        const double sourceLengthSeconds = input.getNumSamples() / sampleRate;
        const auto resolved = resolveClipWindowRenderState (
            clip, fingerprint, sourceAnalysis, sourceStartSeconds, sourceLengthSeconds);
        if (! resolved.ok())
        {
            dry.audio.makeCopyOf (input);
            dry.plan.invalidAnalysis = true;
            return dry;
        }
        return dsp::vocal::renderNoteEdits (
            input, sampleRate, resolved.analysis, resolved.edits,
            planOptions, renderOptions);
    }

    struct AutomaticCorrectionPreviewResult
    {
        AutomaticCorrectionResult correction;
        dsp::vocal::NoteEditRenderResult render;
        bool ok() const noexcept
        {
            return correction.applied && ! correction.blocked && render.rendered;
        }
    };

    inline AutomaticCorrectionPreviewResult previewAutomaticClipCorrections (
        const juce::AudioBuffer<float>& decodedWindow, double sampleRate,
        const juce::ValueTree& clip, const juce::String& fingerprint,
        const dsp::vocal::Analysis& sourceAnalysis, double sourceStartSeconds,
        AutomaticCorrectionOptions options = {},
        dsp::vocal::RenderOptions renderOptions = {})
    {
        AutomaticCorrectionPreviewResult result;
        if (renderOptions.shouldCancel && renderOptions.shouldCancel())
        {
            result.render.cancelled = true;
            return result;
        }
        auto previewClip = clip.createCopy();
        result.correction = applyAutomaticClipCorrections (
            previewClip, fingerprint, sourceAnalysis, options, nullptr);
        if (! result.correction.applied || result.correction.blocked)
        {
            result.render.audio.makeCopyOf (decodedWindow);
            result.render.plan.invalidAnalysis = true;
            return result;
        }
        dsp::vocal::RenderPlanOptions planOptions;
        planOptions.automaticEditing = true;
        result.render = renderClipWindowNoteEdits (
            decodedWindow, sampleRate, previewClip, fingerprint, sourceAnalysis,
            sourceStartSeconds, planOptions, renderOptions);
        return result;
    }
}
