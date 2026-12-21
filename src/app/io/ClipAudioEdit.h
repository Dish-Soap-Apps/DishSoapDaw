#pragma once

#include "SampleCache.h"
#include "../model/ProjectModel.h"
#include "../model/VocalPitchProjectState.h"
#include "core/ExportFileTransaction.h"
#include "core/AudioEditOps.h"
#include "dsp/StretchRender.h"
#include <cmath>
#include <limits>
#include <functional>

namespace dishsoap::clip_audio_edit
{
    // Capture on the message thread. Offline readers/renderers only inspect
    // these detached trees, never the live project while a progress dialog runs.
    struct Snapshot
    {
        juce::ValueTree clip, source, tempo;
        ProjectModel::ClipWarpMap warp;
        juce::File file;
        juce::Time modified;
        juce::int64 fileBytes = 0;
        double offset = 0.0, bpm = 0.0;
        bool looped = false;
    };

    inline Snapshot capture (const ProjectModel& model, const juce::ValueTree& clip)
    {
        Snapshot s;
        s.clip = clip.createCopy();
        s.source = model.getSourceById (clip[ids::contentRef]).createCopy();
        s.tempo = model.state.getChildWithName (ids::TempoMap).createCopy();
        s.warp = model.clipWarpMap (clip, s.source);
        s.offset = model.clipOffsetSeconds (clip);
        s.bpm = model.getBpm();
        s.looped = model.clipLoopLengthSeconds (clip) > 0.0;
        s.file = juce::File (s.source[ids::file].toString());
        s.modified = s.file.getLastModificationTime();
        s.fileBytes = s.file.getSize();
        return s;
    }

    inline bool mediaUnchanged (const Snapshot& s)
    {
        return s.file.existsAsFile() && s.file.getSize() == s.fileBytes
            && s.file.getLastModificationTime() == s.modified;
    }

    inline bool canCommit (const ProjectModel& model, const juce::ValueTree& clip,
                           const Snapshot& s)
    {
        return clip.isAChildOf (model.state) && clip.isEquivalentTo (s.clip)
            && model.getSourceById (clip[ids::contentRef]).isEquivalentTo (s.source)
            && model.state.getChildWithName (ids::TempoMap).isEquivalentTo (s.tempo)
            && juce::exactlyEqual (model.getBpm(), s.bpm) && mediaUnchanged (s);
    }

    struct Rendered
    {
        juce::AudioBuffer<float> audio;
        juce::String error;
        bool ok() const { return error.isEmpty() && audio.getNumSamples() > 0; }
    };

    inline bool finiteAudio (const juce::AudioBuffer<float>& audio)
    {
        if (audio.getNumChannels() <= 0 || audio.getNumSamples() <= 0) return false;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            for (int i = 0; i < audio.getNumSamples(); ++i)
                if (! std::isfinite (audio.getSample (ch, i))) return false;
        return true;
    }

    // Print only the source stage: vocal corrections OR elastic timing. Clip
    // gain, fades and local automation remain editable and are not applied twice.
    // This intentionally shares the production vocal renderer's fingerprint,
    // window and no-automatic-edit policy. Never silently substitute dry audio.
    inline Rendered render (const Snapshot& s, const LoadedSample& loaded)
    {
        auto fail = [] (const juce::String& reason) -> Rendered { return { {}, reason }; };
        if (! s.clip.hasType (ids::Clip) || s.source[ids::type].toString() != "audio"
            || ! mediaUnchanged (s))
            return fail ("The source file is missing or changed. Reopen the clip before processing.");
        if (s.looped)
            return fail ("Consolidate looped clips before offline processing or external editing.");

        const double rate = loaded.sampleRate;
        const auto count = loaded.getNumSamples();
        const int channels = loaded.getNumChannels();
        constexpr double maximumCells = 100000000.0;
        if (! std::isfinite (rate) || rate <= 0.0 || channels <= 0
            || channels > vocal_project::maximumDecodedChannels || count <= 0
            || ! std::isfinite (s.offset) || s.offset < 0.0
            || ! std::isfinite (s.warp.sourceSpanSeconds) || s.warp.sourceSpanSeconds <= 0.0
            || ! std::isfinite (s.warp.outputSpanSeconds) || s.warp.outputSpanSeconds <= 0.0
            || s.offset * rate > (double) count
            || s.warp.sourceSpanSeconds * rate * channels > maximumCells
            || s.warp.outputSpanSeconds * rate * channels > maximumCells)
            return fail ("This clip exceeds the safe offline render size or has invalid timing. Split it first.");
        const auto first = (juce::int64) std::llround (s.offset * rate);
        const int frames = (int) std::llround (s.warp.sourceSpanSeconds * rate);
        const int outputFrames = (int) std::llround (s.warp.outputSpanSeconds * rate);
        if (frames <= 0 || outputFrames <= 0 || first > count - frames)
            return fail ("The clip extends beyond its source audio. Trim it before processing.");

        const auto edits = s.clip.getChildWithName (ids::VocalPitchEdits);
        const bool vocal = edits.isValid() && (bool) edits.getProperty (ids::enabled, true)
            && edits.getNumChildren() > 0;
        if (vocal && s.warp.needsWarp)
            return fail ("Vocal corrections and elastic timing cannot be printed together. Resolve them in the vocal editor first.");

        bool readOK = false;
        juce::AudioBuffer<float> audio;
        if (vocal)
        {
            if (count > vocal_project::maximumDecodedSamples
                || (double) count * channels > maximumCells || count > std::numeric_limits<int>::max())
                return fail ("The vocal source is too large to verify safely. Split or consolidate it first.");
            const auto fingerprint = edits[ids::analysisFingerprint].toString();
            const auto analysis = vocal_project::decodeAnalysis (
                s.source.getChildWithName (ids::VocalAnalysis), fingerprint);
            if (fingerprint.isEmpty() || ! analysis.ok())
                return fail ("Vocal analysis is stale or invalid. Recover it in the vocal editor before processing.");
            const auto decoded = loaded.readRange (0, (int) count, &readOK);
            if (! readOK || vocal_project::fingerprintDecodedAudio (decoded, rate) != fingerprint)
                return fail ("The audio no longer matches its vocal edits. Recover it in the vocal editor first.");
            audio.setSize (channels, frames);
            for (int ch = 0; ch < channels; ++ch)
                audio.copyFrom (ch, 0, decoded, ch, (int) first, frames);
            dsp::vocal::RenderPlanOptions options;
            options.automaticEditing = false;
            auto corrected = vocal_project::renderClipWindowNoteEdits (
                audio, rate, s.clip, fingerprint, analysis.analysis, s.offset, options);
            if (! corrected.rendered || ! corrected.plan.canRender()
                || corrected.audio.getNumSamples() != frames || corrected.audio.getNumChannels() != channels)
                return fail ("The vocal corrections could not be rendered. The clip has not been changed.");
            audio = std::move (corrected.audio);
        }
        else
        {
            // Streamed recordings decode only the clip's source window using a
            // separate blocking reader, independent of playback's page cache.
            audio = loaded.readRange (first, frames, &readOK);
            if (! readOK) return fail ("The clip audio could not be read completely. Nothing was changed.");
        }
        if (s.warp.needsWarp)
        {
            if (s.warp.points.size() < 2) return fail ("The clip's warp map is invalid.");
            std::vector<dsp::WarpAnchor> anchors;
            for (const auto& p : s.warp.points)
            {
                if (! std::isfinite (p.sourceSeconds) || ! std::isfinite (p.outputSeconds)
                    || (! anchors.empty() && (p.sourceSeconds <= anchors.back().sourceSeconds
                                             || p.outputSeconds <= anchors.back().outputSeconds)))
                    return fail ("The clip's warp map is invalid.");
                anchors.push_back ({ p.sourceSeconds, p.outputSeconds });
            }
            audio = dsp::renderTimeMap (audio, rate, anchors,
                dsp::stretchModeFromIndex (ProjectModel::getClipStretchMode (s.clip)));
        }
        if (audio.getNumSamples() != outputFrames || audio.getNumChannels() != channels
            || ! finiteAudio (audio) || ! mediaUnchanged (s))
            return fail ("The rendered audio is incomplete, invalid, or its source changed. Nothing was changed.");
        return { std::move (audio), {} };
    }

    // Internal editable copies use float WAV: no clipping, dither or repeated
    // 24-bit quantisation. Check final header/flush failures before publication.
    inline bool write (const juce::AudioBuffer<float>& audio, double rate, const juce::File& file)
    {
        if (! finiteAudio (audio) || ! std::isfinite (rate) || rate <= 0.0) return false;
        ExportFileTransaction transaction (file);
        auto stream = transaction.createStream();
        if (stream == nullptr) return false;
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions()
            .withSampleRate (rate).withNumChannels (audio.getNumChannels()).withBitsPerSample (32)
            .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (writer == nullptr) return false;
        const bool ok = writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        writer.reset();
        return ok && transaction.commit();
    }

    using Operation = std::function<juce::AudioBuffer<float> (juce::AudioBuffer<float>, double)>;

    inline Operation withinSelection (Operation operation, double firstFraction, double lastFraction)
    {
        return [op = std::move (operation), firstFraction, lastFraction]
            (juce::AudioBuffer<float> audio, double rate) -> juce::AudioBuffer<float>
        {
            if (! std::isfinite (firstFraction) || ! std::isfinite (lastFraction)
                || firstFraction < 0.0 || lastFraction > 1.0 || lastFraction <= firstFraction)
                return {};
            const int first = (int) (firstFraction * audio.getNumSamples());
            const int count = (int) (lastFraction * audio.getNumSamples()) - first;
            if (count <= 0) return {}; // Never broaden an empty/sub-sample selection.
            auto part = op (audioedit::extract (audio, first, count), rate);
            if (part.getNumChannels() != audio.getNumChannels() || part.getNumSamples() != count)
                return {};
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                audio.copyFrom (ch, first, part, ch, 0, count);
            return audio;
        };
    }

    // The complete worker pipeline is independent of native dialogs so its
    // ordering/failure behavior is also testable on headless CI hosts.
    inline Rendered process (const Snapshot& captured, const LoadedSample& source,
                              const Operation& op = {}, const juce::File& file = {})
    {
        try
        {
            auto result = render (captured, source);
            if (! result.ok()) return result;
            if (op) result.audio = op (std::move (result.audio), source.sampleRate);
            if (! finiteAudio (result.audio))
                return { {}, "Processing produced empty or invalid audio; nothing was changed." };
            if (file != juce::File() && ! write (result.audio, source.sampleRate, file))
                return { {}, "Could not finish writing the editable audio copy; nothing was changed." };
            return result;
        }
        catch (const std::exception&)
        {
            return { {}, "The clip could not be processed safely. Try a shorter region." };
        }
    }

    // Message thread only; one Undo restores the original source, vocal edit
    // metadata and elastic settings. Linked clips still reference the original.
    inline juce::String commit (ProjectModel& model, juce::ValueTree clip, const Snapshot& s,
                                const juce::File& file, double duration,
                                const juce::String& transactionName)
    {
        if (! canCommit (model, clip, s) || ! file.existsAsFile()
            || file == s.file || ! std::isfinite (duration) || duration <= 0.0)
            return {};
        model.undo.beginNewTransaction (transactionName);
        const auto oldSourceId = clip[ids::contentRef].toString();
        auto oldSource = model.getSourceById (oldSourceId);
        const auto id = model.addAudioSource (file);
        clip.setProperty (ids::contentRef, id, &model.undo);
        model.setClipOffsetSeconds (clip, 0.0, &model.undo);
        model.setClipLengthSeconds (clip, duration, &model.undo);
        model.setClipFollowTempo (clip, false);
        model.setClipStretchRatio (clip, 1.0);
        model.setClipLoopEnabled (clip, false);
        for (const auto& type : { ids::VocalPitchEdits, ids::VocalNoteStructure })
            if (auto child = clip.getChildWithName (type); child.isValid())
                clip.removeChild (child, &model.undo);
        if (oldSource.isValid() && model.countSourceRefs (oldSourceId) == 0)
            model.sources().removeChild (oldSource, &model.undo);
        return id;
    }
}
