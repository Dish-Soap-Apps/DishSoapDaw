#pragma once

#include "VocalAnalysisCoordinator.h"
#include "../model/VocalPitchProjectState.h"
#include "../model/VocalPitchEditorViewState.h"
#include "../model/VocalPitchEditorCommands.h"
#include "../model/VocalPitchEditorInspector.h"
#include "../model/VocalPitchEditorSnapshot.h"
#include "../model/VocalPitchEditorFrame.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_set>
#include <vector>

namespace dishsoap
{
    // Whether a Source still points at the audio a vocal editor bound to.
    //
    // Saving a project collects its media into the project folder, which
    // rewrites the Source's path to a byte-identical COPY. Comparing paths alone
    // made the editor declare its own source foreign and lock itself the moment
    // you saved - same Source id, same clip, same audio, new folder.
    //
    // A relocated file keeps its size; a Source repointed at a different
    // recording essentially never matches byte-for-byte, so that is still
    // rejected. This relaxes WHERE the audio lives, never WHAT it is: everything
    // that renders stays keyed to the analysis fingerprint of the decoded audio.
    namespace vocal_editor_identity
    {
        inline bool boundSourceFileMatches (const juce::String& boundPath,
                                            juce::int64 boundBytes,
                                            const juce::String& currentPath,
                                            bool currentExists,
                                            juce::int64 currentBytes)
        {
            if (boundPath.isEmpty())
                return false;
            if (currentPath == boundPath)
                return true;
            if (currentPath.isEmpty() || boundBytes <= 0 || ! currentExists)
                return false;
            return currentBytes == boundBytes;
        }
    }

    class VocalEditorSession
    {
    public:
        enum class State { idle, analysing, ready, cancelled, failed };

        struct Snapshot
        {
            State state = State::idle;
            VocalAnalysisCoordinator::Ticket ticket;
            juce::String fingerprint;
            float progress = 0.0f;
            bool fromProjectCache = false;
            bool fromCoordinatorCache = false;
            bool clipStateStale = false;
            juce::String clipStateError;
            juce::String error;
            std::shared_ptr<const dsp::vocal::Analysis> analysis;

            bool finished() const noexcept
            {
                return state == State::ready || state == State::cancelled
                    || state == State::failed;
            }

            bool canEdit() const noexcept
            {
                return state == State::ready && analysis != nullptr
                    && ! clipStateStale && clipStateError.isEmpty();
            }
        };

        struct Identity
        {
            juce::String sourceId;
            juce::String clipId;
            juce::String fingerprint;

            bool valid() const noexcept
            {
                return sourceId.isNotEmpty() && clipId.isNotEmpty()
                    && fingerprint.isNotEmpty();
            }
        };

        explicit VocalEditorSession (VocalAnalysisCoordinator& owner)
            : coordinator (owner) {}

        ~VocalEditorSession() { cancel(); }

        // Construct only through prepare(): the fingerprint and cache check are
        // inseparable from their immutable audio, not caller-supplied claims.
        class PreparedSource
        {
        public:
            static std::shared_ptr<const PreparedSource> prepare (
                juce::AudioBuffer<float> audio, double rate,
                const juce::ValueTree& cachedAnalysis = {},
                const std::function<bool()>& shouldCancel = {},
                const std::function<void (float)>& progress = {})
            {
                if ((double) audio.getNumChannels() * audio.getNumSamples() > 100000000.0)
                    return {};
                auto prepared = std::shared_ptr<PreparedSource> (new PreparedSource);
                prepared->fingerprint = vocal_project::fingerprintDecodedAudio (audio, rate, shouldCancel);
                if (prepared->fingerprint.isEmpty() || (shouldCancel && shouldCancel())) return {};
                if (progress) progress (.5f);
                const auto cached = vocal_project::decodeAnalysis (cachedAnalysis, prepared->fingerprint);
                if (cached.ok() && analysisMatchesDecodedAudio (cached.analysis, audio, rate))
                    prepared->analysis = std::make_shared<const dsp::vocal::Analysis> (cached.analysis);
                if (shouldCancel && shouldCancel()) return {};
                prepared->decoded = std::move (audio);
                prepared->sampleRate = rate;
                if (progress) progress (1.0f);
                return prepared;
            }

            const juce::AudioBuffer<float>& audio() const noexcept { return decoded; }
            double rate() const noexcept { return sampleRate; }
            const juce::String& identity() const noexcept { return fingerprint; }
            std::shared_ptr<const dsp::vocal::Analysis> cachedAnalysis() const noexcept { return analysis; }

        private:
            friend class VocalEditorSession;
            PreparedSource() = default;
            juce::AudioBuffer<float> decoded;
            double sampleRate = 0;
            juce::String fingerprint;
            std::shared_ptr<const dsp::vocal::Analysis> analysis;
        };

        Snapshot begin (juce::ValueTree sourceToUse, juce::ValueTree clipToUse,
                        const juce::AudioBuffer<float>& decodedAudio, double sampleRate)
        {
            return beginPrepared (sourceToUse, clipToUse, PreparedSource::prepare (
                juce::AudioBuffer<float> (decodedAudio), sampleRate,
                sourceToUse.getChildWithName (ids::VocalAnalysis)));
        }

        Snapshot beginPrepared (juce::ValueTree sourceToUse, juce::ValueTree clipToUse,
                                std::shared_ptr<const PreparedSource> prepared)
        {
            reset();
            if (prepared == nullptr || ! sourceToUse.hasType (ids::Source)
                || sourceToUse.getProperty (ids::type).toString() != "audio"
                || ! clipToUse.hasType (ids::Clip)
                || ! hasAttachedIdentity (sourceToUse, clipToUse)
                || clipToUse.getProperty (ids::contentRef).toString()
                    != sourceToUse.getProperty (ids::id).toString())
            {
                current.state = State::failed;
                current.error = "Vocal editing requires a matching audio source, clip and decoded buffer.";
                return current;
            }

            source = sourceToUse;
            clip = clipToUse;
            boundSourceId = source.getProperty (ids::id).toString();
            boundClipId = clip.getProperty (ids::id).toString();
            boundSourceFile = source.getProperty (ids::file).toString();
            boundSourceFileBytes = juce::File (boundSourceFile).getSize();
            current.fingerprint = prepared->fingerprint;
            if (prepared->analysis != nullptr)
            {
                current.state = State::ready;
                current.progress = 1.0f;
                current.fromProjectCache = true;
                current.analysis = prepared->analysis;
                refreshCompatibility();
                return current;
            }

            current.ticket = coordinator.request ({
                current.fingerprint, {}, prepared->sampleRate, {},
                std::shared_ptr<const juce::AudioBuffer<float>> (prepared, &prepared->audio()) });
            current.state = State::analysing;
            return poll();
        }

        Snapshot poll()
        {
            if (current.state != State::analysing) return current;
            const auto background = coordinator.snapshot();
            if (background.ticket.generation != current.ticket.generation
                || background.ticket.fingerprint != current.ticket.fingerprint)
            {
                current.state = State::cancelled;
                current.error = "Vocal analysis was superseded by another request.";
                current.analysis.reset();
                return current;
            }
            current.progress = std::clamp (background.progress, 0.0f, 1.0f);
            current.fromCoordinatorCache = background.fromCache;
            if (background.state == VocalAnalysisCoordinator::State::cancelled)
            {
                current.state = State::cancelled;
                current.error = background.error;
            }
            else if (background.state == VocalAnalysisCoordinator::State::failed)
            {
                current.state = State::failed;
                current.error = background.error;
            }
            else if (background.state == VocalAnalysisCoordinator::State::complete)
            {
                if (background.analysis == nullptr || ! hasBoundIdentity()
                    || ! vocal_project::storeAnalysis (
                        source, *background.analysis, current.fingerprint))
                {
                    current.state = State::failed;
                    current.error = "Completed vocal analysis could not be persisted.";
                    current.analysis.reset();
                    return current;
                }
                current.state = State::ready;
                current.progress = 1.0f;
                current.analysis = background.analysis;
                refreshCompatibility();
            }
            return current;
        }

        void cancel()
        {
            if (current.state == State::analysing && current.ticket.isValid())
                coordinator.cancel (current.ticket);
            if (current.state == State::analysing)
            {
                current.state = State::cancelled;
                current.error = "Vocal analysis cancelled.";
                current.analysis.reset();
            }
        }

        void reset()
        {
            cancel();
            source = {};
            clip = {};
            boundSourceId.clear();
            boundClipId.clear();
            boundSourceFile.clear();
            boundSourceFileBytes = 0;
            current = {};
        }

        Snapshot snapshot() const { return current; }

        Identity identity() const
        {
            if (! hasBoundIdentity()) return {};
            return {
                boundSourceId,
                boundClipId,
                current.fingerprint
            };
        }

        uint64_t clipRevision() const
        {
            if (! hasBoundIdentity()) return 0;
            vocal_editor_frame::RevisionBuilder revision;
            revision.add (clip.toXmlString().toStdString());
            return revision.value();
        }

        uint64_t recoveryRevision() const
        {
            if (current.state != State::ready || ! clip.hasType (ids::Clip)
                || current.fingerprint.isEmpty() || ! hasBoundIdentity())
                return 0;
            vocal_editor_frame::RevisionBuilder revision;
            revision.add (current.state);
            revision.add (current.fingerprint.toStdString());
            revision.add (current.clipStateStale);
            revision.add (current.clipStateError.toStdString());
            revision.add (clip.toXmlString().toStdString());
            return revision.value();
        }

        Snapshot revalidate()
        {
            refreshCompatibility();
            return current;
        }

        bool discardIncompatibleClipState (juce::UndoManager* undo)
        {
            if (current.state != State::ready || ! current.clipStateStale
                || current.fingerprint.isEmpty())
                return false;
            if (! vocal_project::discardStaleClipVocalEditing (
                    clip, current.fingerprint, undo))
                return false;
            refreshCompatibility();
            return current.canEdit();
        }

        vocal_project::ClipWindowState resolveWindow (
            double sourceStartSeconds, double sourceLengthSeconds) const
        {
            if (current.state == State::ready && current.analysis != nullptr)
                return vocal_project::resolveClipWindowState (
                    clip, current.fingerprint, *current.analysis,
                    sourceStartSeconds, sourceLengthSeconds);
            vocal_project::ClipWindowState result;
            result.error = "Vocal analysis is not ready.";
            return result;
        }

        dsp::vocal::NoteEditRenderResult renderWindow (
            const juce::AudioBuffer<float>& decodedWindow, double sampleRate,
            double sourceStartSeconds,
            dsp::vocal::RenderPlanOptions planOptions = {},
            dsp::vocal::RenderOptions renderOptions = {}) const
        {
            if (current.state == State::ready && current.analysis != nullptr)
                return vocal_project::renderClipWindowNoteEdits (
                    decodedWindow, sampleRate, clip, current.fingerprint,
                    *current.analysis, sourceStartSeconds, planOptions, renderOptions);
            dsp::vocal::NoteEditRenderResult result;
            result.audio.makeCopyOf (decodedWindow);
            result.plan.invalidAnalysis = true;
            return result;
        }

        vocal_editor_view::Layout editorLayout (
            double sourceStartSeconds, double sourceLengthSeconds,
            vocal_editor_view::Viewport viewport) const
        {
            if (! current.canEdit())
            {
                vocal_editor_view::Layout result;
                result.viewport = viewport;
                result.invalid = true;
                result.error = "Vocal editing state is not ready.";
                return result;
            }
            const auto resolved = vocal_project::resolveClipWindowEditorState (
                clip, current.fingerprint, *current.analysis,
                sourceStartSeconds, sourceLengthSeconds);
            if (! resolved.ok())
            {
                vocal_editor_view::Layout result;
                result.viewport = viewport;
                result.invalid = true;
                result.error = resolved.stale
                    ? "Vocal editor layout belongs to stale audio."
                    : resolved.error.toStdString();
                return result;
            }
            return vocal_editor_view::makeLayout (
                resolved.analysis, resolved.edits, viewport, sourceLengthSeconds);
        }

        vocal_editor_inspector::Inspector editorInspector (
            double sourceStartSeconds, double sourceLengthSeconds,
            std::vector<int> selectedNoteIds) const
        {
            if (! current.canEdit())
            {
                vocal_editor_inspector::Inspector result;
                result.invalid = true;
                result.error = "Vocal editing state is not ready.";
                return result;
            }
            const auto resolved = vocal_project::resolveClipWindowEditorState (
                clip, current.fingerprint, *current.analysis,
                sourceStartSeconds, sourceLengthSeconds);
            if (! resolved.ok())
            {
                vocal_editor_inspector::Inspector result;
                result.invalid = true;
                result.error = resolved.stale
                    ? "Vocal inspector belongs to stale audio."
                    : resolved.error.toStdString();
                return result;
            }
            return vocal_editor_inspector::makeInspector (
                resolved.analysis, resolved.edits, std::move (selectedNoteIds));
        }

        vocal_editor_snapshot::Snapshot editorSnapshot (
            double sourceStartSeconds, double sourceLengthSeconds,
            vocal_editor_view::Viewport viewport,
            std::vector<int> selectedNoteIds,
            vocal_editor_grid::Options gridOptions = {}) const
        {
            if (! current.canEdit())
            {
                vocal_editor_snapshot::Snapshot result;
                result.invalid = true;
                result.error = "Vocal editing state is not ready.";
                return result;
            }
            const auto resolved = vocal_project::resolveClipWindowEditorState (
                clip, current.fingerprint, *current.analysis,
                sourceStartSeconds, sourceLengthSeconds);
            if (! resolved.ok())
            {
                vocal_editor_snapshot::Snapshot result;
                result.invalid = true;
                result.error = resolved.stale
                    ? "Vocal editor snapshot belongs to stale audio."
                    : resolved.error.toStdString();
                return result;
            }
            return vocal_editor_snapshot::makeSnapshot (
                resolved.analysis, resolved.edits, sourceLengthSeconds,
                viewport, std::move (selectedNoteIds), gridOptions,
                resolved.bypassed);
        }

        vocal_editor_frame::Frame editorFrame (
            double sourceStartSeconds, double sourceLengthSeconds,
            vocal_editor_view::Viewport viewport,
            std::vector<int> selectedNoteIds, int focusedNoteId,
            vocal_editor_grid::Options gridOptions = {}) const
        {
            auto result = vocal_editor_frame::makeFrame (
                editorSnapshot (sourceStartSeconds, sourceLengthSeconds,
                    viewport, std::move (selectedNoteIds), gridOptions),
                focusedNoteId);
            if (! result.ok()) return result;
            vocal_editor_frame::RevisionBuilder revision;
            revision.add (result.revision);
            revision.add (current.fingerprint.toStdString());
            revision.add (sourceStartSeconds);
            revision.add (sourceLengthSeconds);
            result.revision = revision.value();
            return result;
        }

        vocal_editor_commands::Result applyEditorIntent (
            const vocal_editor_interaction::Intent& intent,
            const vocal_editor_commands::Options& options,
            juce::UndoManager* undo)
        {
            if (! current.canEdit()) return {};
            const auto result = vocal_editor_commands::applyIntent (
                clip, current.fingerprint, *current.analysis,
                intent, options, undo);
            // The clip can be changed externally between snapshots. Recheck
            // compatibility after every attempt so a newly observed stale or
            // malformed edit layer closes subsequent session operations.
            refreshCompatibility();
            return result;
        }

        struct EditorDragResult
        {
            vocal_editor_interaction::DragUpdateStatus status =
                vocal_editor_interaction::DragUpdateStatus::invalid;
            vocal_editor_commands::Result command;
        };

        EditorDragResult applyEditorDragUpdate (
            vocal_editor_interaction::ContinuousDrag& drag,
            const vocal_editor_interaction::Intent& absoluteIntent,
            const vocal_editor_commands::Options& options,
            juce::UndoManager* undo)
        {
            EditorDragResult result;
            const auto update = drag.next (absoluteIntent);
            result.status = update.status;
            if (update.status
                != vocal_editor_interaction::DragUpdateStatus::change)
                return result;
            result.command = applyEditorIntent (
                update.incrementalIntent, options, undo);
            drag.acknowledge (result.command.accepted);
            return result;
        }

        vocal_editor_commands::Result applyEditorControls (
            std::vector<int> selectedNoteIds,
            const vocal_project::NoteControlPatch& patch,
            juce::UndoManager* undo)
        {
            if (! current.canEdit()) return {};
            const auto result = vocal_editor_commands::applyControlPatch (
                clip, current.fingerprint, *current.analysis,
                std::move (selectedNoteIds), patch, undo);
            refreshCompatibility();
            return result;
        }

        vocal_editor_commands::Result resetEditorSelection (
            std::vector<int> selectedNoteIds, juce::UndoManager* undo)
        {
            if (! current.canEdit()) return {};
            const auto result = vocal_editor_commands::resetSelection (
                clip, current.fingerprint, *current.analysis,
                std::move (selectedNoteIds), undo);
            refreshCompatibility();
            return result;
        }

        vocal_editor_commands::Result setEditorBypassed (
            bool bypassed, juce::UndoManager* undo)
        {
            if (! current.canEdit()) return {};
            const auto result = vocal_editor_commands::setBypassed (
                clip, current.fingerprint, *current.analysis, bypassed, undo);
            refreshCompatibility();
            return result;
        }

        vocal_project::AutomaticCorrectionResult applyAutomatic (
            vocal_project::AutomaticCorrectionOptions options,
            juce::UndoManager* undo)
        {
            if (! current.canEdit())
            {
                vocal_project::AutomaticCorrectionResult result;
                result.blocked = true;
                result.error = "Vocal editing state is not ready.";
                return result;
            }
            const auto result = vocal_project::applyAutomaticClipCorrections (
                clip, current.fingerprint, *current.analysis, options, undo);
            refreshCompatibility();
            return result;
        }

        vocal_project::AutomaticCorrectionPreviewResult previewAutomatic (
            const juce::AudioBuffer<float>& decodedWindow, double sampleRate,
            double sourceStartSeconds,
            vocal_project::AutomaticCorrectionOptions options = {},
            dsp::vocal::RenderOptions renderOptions = {}) const
        {
            if (current.canEdit())
                return vocal_project::previewAutomaticClipCorrections (
                    decodedWindow, sampleRate, clip, current.fingerprint,
                    *current.analysis, sourceStartSeconds, options, renderOptions);
            vocal_project::AutomaticCorrectionPreviewResult result;
            result.correction.blocked = true;
            result.correction.error = "Vocal editing state is not ready.";
            result.render.audio.makeCopyOf (decodedWindow);
            result.render.plan.invalidAnalysis = true;
            return result;
        }

    private:
        VocalAnalysisCoordinator& coordinator;
        juce::ValueTree source;
        juce::ValueTree clip;
        juce::String boundSourceId;
        juce::String boundClipId;
        juce::String boundSourceFile;
        juce::int64 boundSourceFileBytes = 0;
        Snapshot current;

        void refreshCompatibility()
        {
            current.clipStateStale = false;
            current.clipStateError.clear();
            if (current.state != State::ready || current.analysis == nullptr) return;
            if (! hasBoundIdentity())
            {
                current.clipStateError =
                    "Vocal editor source or clip identity changed or no longer belongs to its project.";
                return;
            }
            const auto resolved = vocal_project::resolveClipRenderState (
                clip, current.fingerprint, *current.analysis);
            current.clipStateStale = resolved.stale;
            current.clipStateError = resolved.error;
        }

        static juce::ValueTree rootOf (juce::ValueTree tree)
        {
            while (tree.getParent().isValid()) tree = tree.getParent();
            return tree;
        }

        static bool analysisMatchesDecodedAudio (
            const dsp::vocal::Analysis& analysis,
            const juce::AudioBuffer<float>& decodedAudio,
            double sampleRate)
        {
            std::uint64_t analysisRateBits = 0;
            std::uint64_t decodedRateBits = 0;
            static_assert (sizeof (analysisRateBits) == sizeof (analysis.sampleRate));
            static_assert (sizeof (decodedRateBits) == sizeof (sampleRate));
            std::memcpy (&analysisRateBits, &analysis.sampleRate,
                         sizeof (analysis.sampleRate));
            std::memcpy (&decodedRateBits, &sampleRate, sizeof (sampleRate));
            if (analysis.cancelled || ! std::isfinite (analysis.sampleRate)
                || analysisRateBits != decodedRateBits
                || decodedAudio.getNumSamples() <= 0
                || ! std::isfinite (sampleRate) || sampleRate <= 0.0
                || analysis.notes.size() > vocal_project::maximumNotes
                || analysis.unpitched.size()
                    > vocal_project::maximumProtectionSpans
                || analysis.octaveCorrectedFrames < 0)
                return false;

            const auto& suitability = analysis.suitability;
            const int suitabilityLevel = (int) suitability.level;
            constexpr std::uint32_t knownSuitabilityIssues =
                dsp::vocal::tooLittlePitchedAudio
                | dsp::vocal::competingPitchCandidates
                | dsp::vocal::unstablePitchTrack
                | dsp::vocal::frequentOctaveRepair
                | dsp::vocal::excessivePitchRange;
            const auto unitValue = [] (float value)
            {
                return std::isfinite (value)
                    && value >= 0.0f && value <= 1.0f;
            };
            if (suitabilityLevel < (int) dsp::vocal::SuitabilityLevel::suitable
                || suitabilityLevel > (int) dsp::vocal::SuitabilityLevel::unsuitable
                || (suitability.issues & ~knownSuitabilityIssues) != 0u
                || ! unitValue (suitability.confidence)
                || ! unitValue (suitability.voicedActiveRatio)
                || ! unitValue (suitability.ambiguousFrameRatio)
                || ! unitValue (suitability.discontinuityRate)
                || ! unitValue (suitability.octaveCorrectionRate)
                || ! std::isfinite (suitability.robustPitchRangeSemitones)
                || suitability.robustPitchRangeSemitones < 0.0f
                || suitability.robustPitchRangeSemitones > 127.0f)
                return false;

            const double duration = decodedAudio.getNumSamples() / sampleRate;
            const double endTolerance = 1.0 / sampleRate;
            std::unordered_set<int> noteIds;
            size_t curvePoints = 0;
            double previousNoteStart = -1.0;
            double previousNoteEnd = -1.0;
            for (const auto& note : analysis.notes)
            {
                if (note.id <= 0 || ! noteIds.insert (note.id).second
                    || ! std::isfinite (note.startSeconds)
                    || ! std::isfinite (note.endSeconds)
                    || note.startSeconds < 0.0
                    || note.endSeconds <= note.startSeconds
                    || note.endSeconds > duration + endTolerance
                    || note.startSeconds < previousNoteStart
                    || note.startSeconds < previousNoteEnd - 0.001
                    || ! std::isfinite (note.centerMidi)
                    || note.centerMidi < 0.0f || note.centerMidi > 127.0f
                    || ! std::isfinite (note.confidence)
                    || note.confidence < 0.0f || note.confidence > 1.0f
                    || note.curve.empty())
                    return false;
                previousNoteStart = note.startSeconds;
                curvePoints += note.curve.size();
                if (curvePoints > vocal_project::maximumCurvePoints)
                    return false;
                double previousPoint = -1.0;
                for (const auto& point : note.curve)
                {
                    if (! std::isfinite (point.seconds)
                        || point.seconds < 0.0
                        || point.seconds > duration + endTolerance
                        || point.seconds < note.startSeconds - 0.001
                        || point.seconds > note.endSeconds + 0.001
                        || point.seconds < previousPoint
                        || ! std::isfinite (point.midi)
                        || point.midi < 0.0f || point.midi > 127.0f
                        || ! std::isfinite (point.clarity)
                        || point.clarity < 0.0f || point.clarity > 1.0f)
                        return false;
                    previousPoint = point.seconds;
                }
                previousNoteEnd = note.endSeconds;
            }

            double previousSpanStart = -1.0;
            double previousSpanEnd = -1.0;
            for (const auto& span : analysis.unpitched)
            {
                const int kind = (int) span.kind;
                if (! std::isfinite (span.startSeconds)
                    || ! std::isfinite (span.endSeconds)
                    || span.startSeconds < 0.0
                    || span.endSeconds <= span.startSeconds
                    || span.endSeconds > duration + endTolerance
                    || span.startSeconds < previousSpanStart
                    || span.startSeconds < previousSpanEnd
                    || kind < (int) dsp::vocal::FrameKind::unvoiced
                    || kind > (int) dsp::vocal::FrameKind::sibilant)
                    return false;
                previousSpanStart = span.startSeconds;
                previousSpanEnd = span.endSeconds;
            }
            return true;
        }

        static bool hasAttachedIdentity (
            const juce::ValueTree& sourceTree,
            const juce::ValueTree& clipTree)
        {
            const auto sourceParent = sourceTree.getParent();
            const auto clips = clipTree.getParent();
            const auto track = clips.getParent();
            const auto tracks = track.getParent();
            const auto sourceId =
                sourceTree.getProperty (ids::id).toString();
            const auto clipId = clipTree.getProperty (ids::id).toString();
            return sourceTree.hasType (ids::Source)
                && clipTree.hasType (ids::Clip)
                && sourceId.isNotEmpty() && clipId.isNotEmpty()
                && sourceParent.hasType (ids::ClipSources)
                && clips.hasType (ids::Clips)
                && track.hasType (ids::Track)
                && tracks.hasType (ids::Tracks)
                && rootOf (sourceTree).hasType (ids::Project)
                && rootOf (sourceTree) == rootOf (clipTree)
                && clipTree.getProperty (ids::contentRef).toString()
                    == sourceId;
        }

        bool hasBoundIdentity() const
        {
            return boundSourceId.isNotEmpty() && boundClipId.isNotEmpty()
                && hasAttachedIdentity (source, clip)
                && source.getProperty (ids::id).toString() == boundSourceId
                && clip.getProperty (ids::id).toString() == boundClipId
                && source.getProperty (ids::type).toString() == "audio"
                && boundSourceFileIsIntact();
        }

        // Saving a project collects its media into the project folder, which
        // rewrites the Source's path to a byte-identical COPY. Comparing the
        // path alone made the editor declare its own source foreign and lock
        // itself the moment you saved: same Source id, same clip, same audio.
        //
        // A moved file keeps its size; a Source repointed at a different
        // recording (a relink, say) essentially never matches byte-for-byte, so
        // that is still rejected. This only relaxes WHERE the audio lives, never
        // WHAT it is - everything that renders is still keyed to the analysis
        // fingerprint of the decoded audio, and the host separately invalidates
        // cached renders when a Source is relinked.
        bool boundSourceFileIsIntact() const
        {
            const auto path = source.getProperty (ids::file).toString();
            const juce::File current (path);
            return vocal_editor_identity::boundSourceFileMatches (
                boundSourceFile, boundSourceFileBytes, path,
                current.existsAsFile(), current.existsAsFile() ? current.getSize() : 0);
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalEditorSession)
    };
}
