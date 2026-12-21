#pragma once

#include <juce_audio_basics/juce_audio_basics.h>   // MidiMessage (controllerToMidi)
#include "Ids.h"
#include "LauncherFollowActions.h"
#include "MusicMath.h"
#include "SlicePlan.h"
#include <optional>
#include <vector>

namespace dishsoap
{
    struct ProjectMetadata
    {
        juce::String title;
        juce::String artist;
        juce::String isrc;

        bool operator== (const ProjectMetadata& other) const
        {
            return title == other.title && artist == other.artist && isrc == other.isrc;
        }
    };

    // Plugin slot tags for a Track > Plugins > Plugin node's `slot` property.
    // Signal order per track: clip/live MIDI → midifx → instrument → audiofx.
    namespace pluginslot
    {
        inline constexpr const char* midifx     = "midifx";
        inline constexpr const char* instrument = "instrument";
        inline constexpr const char* audiofx    = "audiofx";
    }

    // The project document: a thin, typed API over a juce::ValueTree.
    //
    // Why a wrapper instead of passing raw trees around? Three jobs live here:
    //   1. Schema — only this class knows how nodes/properties are arranged.
    //   2. Undo — every edit goes through the UndoManager, so app-wide
    //      undo/redo is consistent across all model edits.
    //   3. Invariants — e.g. a Clip's contentRef must point at a real Source.
    //
    // The engine never touches this directly; it gets a rebuilt snapshot when
    // the model changes (see engine/PlaybackEngine). UI components attach
    // ValueTree::Listeners to `state` and refresh on callbacks.
    //
    // This class has no UI or audio dependencies — it links against
    // juce_data_structures only, so offline tests stay fast and headless.
    class ProjectModel
    {
    public:
        static constexpr int currentSchemaVersion = 4;
        ProjectModel();                      // a fresh project: one audio track

        // ── Document state ────────────────────────────────────────────────────
        juce::ValueTree     state;           // root: ids::Project
        // The whole session's history. A default juce::UndoManager is not
        // unlimited: it keeps about 30 steps once steps are large, and adding
        // a plug-in (with its whole saved state) is large. The Undo history
        // setting can lower this (MainComponent); "Unlimited" is what stands
        // here: far more steps than a session makes, bounded only so the
        // manager's own counting cannot overflow.
        static constexpr int undoStepsKept = 100000;
        static constexpr int undoUnitsKept = 1 << 30;
        juce::UndoManager   undo { undoUnitsKept, undoStepsKept };

        // Model methods that open an undo step of their own ("Add marker",
        // "Move plugin"...) call beginUndoStep(). While a ScopedUndoStep is
        // alive those calls join the caller's step instead, so a compound edit
        // (one agent request, for example) stays exactly one Undo.
        void beginUndoStep (const juce::String& name);
        class ScopedUndoStep
        {
        public:
            ScopedUndoStep (ProjectModel& m, const juce::String& name);
            ~ScopedUndoStep();

        private:
            ProjectModel& model;
            JUCE_DECLARE_NON_COPYABLE (ScopedUndoStep)
        };
        bool isInsideUndoStep() const noexcept { return undoStepDepth > 0; }

        juce::ValueTree tracks()  const      { return state.getChildWithName (ids::Tracks); }
        // The master bus as a plugin host: reuses the same Plugins/Automation
        // machinery as a track, so the FX panel + engine slots work unchanged.
        juce::ValueTree master() const       { return state.getChildWithName (ids::Master); }
        juce::ValueTree sources() const      { return state.getChildWithName (ids::ClipSources); }
        juce::ValueTree clipTray() const     { return state.getChildWithName (ids::ClipTray); }

        // Permanent native Master strip.
        enum class NativeModule { eq, compressor, limiter };
        static bool supportsNativeStrip (const juce::ValueTree& owner);
        static juce::ValueTree getNativeStrip (const juce::ValueTree& owner);
        static juce::ValueTree getNativeModule (const juce::ValueTree& owner,
                                                NativeModule module);
        static bool getNativeModuleEnabled (const juce::ValueTree& owner,
                                            NativeModule module);
        void setNativeModuleEnabled (juce::ValueTree owner, NativeModule module,
                                     bool enabled);
        // Stable, collision-free automation identity. Unlike hosted plug-ins,
        // fixed modules do not need a per-instance UUID because Master has
        // exactly one module of each kind.
        static juce::String nativeParamRef (NativeModule module,
                                            const juce::String& parameterId);
        static bool parseNativeParamRef (const juce::String& paramRef,
                                         NativeModule& module,
                                         juce::String& parameterId);

        // Global performance switch used by Fill / Not Fill note conditions.
        // It is saved with the project so export and playback always agree.
        void setFillMode (bool enabled);
        bool getFillMode() const { return (bool) state.getProperty (ids::fillMode, false); }

        // ── Edits (all undoable) ──────────────────────────────────────────────
        juce::ValueTree addAudioTrack (const juce::String& name);
        juce::ValueTree addBusTrack (const juce::String& name);     // group bus
        juce::ValueTree addReturnTrack (const juce::String& name);  // send target
        juce::ValueTree addMidiTrack (const juce::String& name);    // + default drum map
        juce::ValueTree addFolderTrack (const juce::String& name);  // visual hierarchy, no audio

        static juce::String getTrackFolder (const juce::ValueTree& track)
        {
            return track.getProperty (ids::folderRef, juce::String()).toString();
        }
        bool canSetTrackFolder (const juce::ValueTree& track,
                                const juce::String& folderTrackId) const;
        bool setTrackFolder (juce::ValueTree track, const juce::String& folderTrackId);

        // A VCA carries no audio. It is a fader that scales the faders of the
        // tracks assigned to it, which is what makes it different from a bus:
        // a bus SUMS its members (so their sends and inserts run into one
        // signal), a VCA leaves every member where it is and only moves their
        // gain. That is why you can VCA tracks that feed different buses.
        juce::ValueTree addVcaTrack (const juce::String& name);
        void setTrackVca (juce::ValueTree track, const juce::String& vcaTrackId);

        // ── Automation mode (per track) ───────────────────────────────────────
        //   off   - ignore the lanes entirely; the fader is yours
        //   read  - follow the lanes (the default, and what every track did
        //           before this existed)
        //   touch - write while you hold a control, read again when you let go
        //   latch - the first touch keeps writing until the transport stops
        //   write - write continuously while rolling, whether you touch or not
        //   trim  - write a separate additive layer; preserve the base pass
        // Stored as a string so the file stays readable and an unknown value
        // degrades to "read" rather than to a number nobody can interpret.
        enum class AutoMode { off, read, touch, latch, write, trim };
        void setTrackAutoMode (juce::ValueTree track, AutoMode mode);
        void setMasterAutoMode (AutoMode mode) { setTrackAutoMode (master(), mode); }

        // Pre-fade listen. Solo here is AFL by construction (muting the others
        // leaves the soloed track at its fader); PFL answers the other
        // question - what is ARRIVING, before you balanced it - which is what
        // you need when checking a mic that is currently faded down.
        void setTrackPfl (juce::ValueTree track, bool on);
        static bool getTrackPfl (const juce::ValueTree& track)
        {
            return (bool) track.getProperty (ids::pfl, false);
        }
        static AutoMode getTrackAutoMode (const juce::ValueTree& track)
        {
            const auto s = track.getProperty (ids::autoMode).toString();
            if (s == "off")   return AutoMode::off;
            if (s == "touch") return AutoMode::touch;
            if (s == "latch") return AutoMode::latch;
            if (s == "write") return AutoMode::write;
            if (s == "trim")  return AutoMode::trim;
            return AutoMode::read;
        }
        AutoMode getMasterAutoMode() const { return getTrackAutoMode (master()); }
        static juce::String autoModeName (AutoMode m)
        {
            switch (m)
            {
                case AutoMode::off:   return "Off";
                case AutoMode::touch: return "Touch";
                case AutoMode::latch: return "Latch";
                case AutoMode::write: return "Write";
                case AutoMode::trim:  return "Trim";
                case AutoMode::read:
                default:              return "Read";
            }
        }
        static juce::String getTrackVca (const juce::ValueTree& track)
        {
            return track.getProperty (ids::vcaRef).toString();
        }

        // Reorder a track within the list. Routing survives untouched: outputs
        // and sends reference tracks by stable id, not position, so only the
        // render order (rebuilt from child order) changes. No-op if indices are
        // out of range or equal. Caller owns the undo transaction.
        void moveTrack (int fromIndex, int toIndex);
        // Deep-copy one track directly after its source. Content and native
        // state are preserved, while track/clip/plugin/modulator identities and
        // every plugin automation/modulation reference are regenerated.
        juce::ValueTree duplicateTrack (const juce::ValueTree& track);

        // Remove a track and everything that pointed at it, in one undoable
        // step: its clips (with the usual Source ref-count GC), any launcher
        // slots on it, sends aimed at it, and tracks whose OUTPUT was it (they
        // fall back to master rather than being left routed into nothing).
        // Refuses to remove the last remaining track - a project with no tracks
        // has no usable state.
        void removeTrack (juce::ValueTree track);

        // ── Channel-strip presets ─────────────────────────────────────────────
        // A strip preset is the track's SOUND, not its content: fader, pan, the
        // input stage (trim / polarity / high-pass) and the whole plugin chain
        // with each plugin's saved state. Deliberately NOT included: name,
        // colour, clips, automation, routing or sends - those belong to this
        // project's arrangement, and pasting them onto another track is how a
        // "recall my vocal chain" turns into a wrecked session.
        static juce::ValueTree captureStripState (const juce::ValueTree& track);
        void applyStripState (juce::ValueTree track, const juce::ValueTree& strip);

        // Rename a track (undoable). Views refresh via the property listener.
        void setTrackName (juce::ValueTree track, const juce::String& name);

        // ── Starter templates (onboarding) ────────────────────────────────────
        // Replace the current tracks with a ready-to-play starter set, in one
        // undoable step. MIDI tracks play through the built-in synth, so the
        // electronic template makes sound with no plugin setup. Ids:
        // "blank" | "electronic" | "band" | "podcast".
        void newFromTemplate (const juce::String& templateId);

        // ── MIDI content ──────────────────────────────────────────────────────
        // A midi Source owns a Notes list; note times are seconds relative to
        // the Source start. Because clips reference Sources by id, a cloned
        // MIDI clip sees every note edit instantly — same tree, no copying.
        juce::String addMidiSource();
        static juce::ValueTree getNotes (const juce::ValueTree& midiSource);

        // Materialise a slice plan as a drum-style MIDI track. Notes retain the
        // source clip's exact timeline spacing across tempo changes, while the
        // caller supplies the sampler instrument and its opaque state.
        // `padNames` labels the drum-map rows (default "Slice n"); without
        // `withClip` the track gets the labelled rows but no MIDI clip.
        juce::ValueTree addSliceTriggerTrack (const juce::String& name,
                                              double clipStartSeconds,
                                              double clipLengthSeconds,
                                              const std::vector<sliceplan::Segment>& segments,
                                              const juce::StringArray& padNames = {},
                                              bool withClip = true);

        // One MIDI clip on `track` that replays `segments` (each on its own
        // note) at their timeline spacing, starting at `clipStartSeconds`.
        juce::ValueTree addSliceTriggerClip (juce::ValueTree track, const juce::String& clipName,
                                             double clipStartSeconds, double clipLengthSeconds,
                                             const std::vector<sliceplan::Segment>& segments);

        // Name the drum-map rows for these notes, adding rows that are
        // missing, so a drum track's grid shows what each pad now plays.
        void labelDrumPads (juce::ValueTree track,
                            const std::vector<std::pair<int, juce::String>>& notesAndNames);

        // Distribute one audio clip's non-destructive slice plan onto newly
        // created audio tracks immediately below its current lane. Each slice
        // retains the shared Source, exact warped offset, gain, colour and
        // outer fades; the original clip is removed in the same undo step.
        juce::Array<juce::ValueTree> sliceAudioClipToNewTracks (
            juce::ValueTree audioClip,
            const std::vector<sliceplan::Segment>& segments);

        // Drum-pattern variations reuse the ordinary Notes schema. Variation 0
        // is the MIDI Source itself (legacy projects therefore already have A);
        // additional variations are Source > DrumPatterns > DrumPattern nodes.
        static int getDrumVariationCount (const juce::ValueTree& midiSource);
        static juce::ValueTree getDrumVariation (const juce::ValueTree& midiSource,
                                                 int variationIndex);
        juce::ValueTree addDrumVariation (juce::ValueTree midiSource,
                                          int copyFromVariation);
        void removeDrumVariation (juce::ValueTree midiSource, int variationIndex);

        // A clip's chain is independent of other clips that clone the same
        // Source. Missing/malformed chains degrade to { 0 }.
        std::vector<int> getDrumPatternChain (const juce::ValueTree& clip) const;
        void setDrumPatternChain (juce::ValueTree clip, const std::vector<int>& chain);
        int getDrumPatternEdit (const juce::ValueTree& clip) const;
        void setDrumPatternEdit (juce::ValueTree clip, int variationIndex);

        // MIDI controllers: Source > Controllers > Lane{paramRef} > Point{time,value}.
        // Points reuse the automation Point ops (addAutomationPoint / moveAutomationPoint /
        // removeAutomationPoint / writeAutomationPoint) - lane-agnostic. A channel-1
        // paramRef is "ccN" | "pitchbend" | "chanpress" | "keypressM". Channels
        // 2-16 use the backwards-compatible "chN:<paramRef>" prefix.
        static juce::ValueTree getControllers (const juce::ValueTree& midiSource);
        static juce::ValueTree getControllerLane (const juce::ValueTree& midiSource,
                                                  const juce::String& paramRef);
        juce::ValueTree getOrCreateControllerLane (juce::ValueTree midiSource,
                                                   const juce::String& paramRef);

        struct RenderedControllerPoint
        {
            double quarter = 0.0;
            float value = 0.0f;
        };
        // Turn a point lane into a bounded stream of curved, MIDI-resolution
        // values. Identical quantised values are collapsed, which keeps smooth
        // curves light enough for realtime playback and exported files.
        static std::vector<RenderedControllerPoint> renderControllerLane (
            const juce::ValueTree& lane, double windowStartQuarter,
            double windowEndQuarter, double maxStepQuarter = 1.0 / 64.0);
        // Ramer-Douglas-Peucker thinning in controller-value space. Endpoints
        // and intentional curved-segment anchors are always retained.
        int thinControllerLane (juce::ValueTree lane, float tolerance);

        static juce::String controllerParamRef (const juce::String& baseParamRef,
                                                int channel);
        static juce::String controllerBaseParamRef (const juce::String& paramRef);
        static int controllerChannel (const juce::String& paramRef);

        // Convert a controller lane's channel-aware paramRef + normalised value
        // (0..1) to a MIDI message. Shared by engine playback + MIDI export.
        // Returns no value for an unrecognised or malformed paramRef.
        static std::optional<juce::MidiMessage> controllerToMidi (
            const juce::String& paramRef, float value01);

        // Inverse: a controller MIDI message -> (paramRef, 0..1). Returns false
        // if the message isn't a controller/pitch-bend/aftertouch. For recording.
        static bool midiToController (const juce::MidiMessage& m,
                                      juce::String& paramRefOut, float& value01Out);

        // MPE track configuration. Disabled by default, preserving ordinary
        // channel-1 MIDI. Lower/15 members/48 semitones is the conventional
        // full-zone default when enabled.
        void setTrackMpeEnabled (juce::ValueTree track, bool enabled);
        void setTrackMpeZone (juce::ValueTree track, bool upper);
        void setTrackMpeMembers (juce::ValueTree track, int members);
        void setTrackMpePitchRange (juce::ValueTree track, int semitones);
        static music::MpeZone getTrackMpeZone (const juce::ValueTree& track);

        // Note-local expression curves. Point offsets are raw source quarter
        // notes, 0..note length; values are normalised (pitch centre = 0.5).
        static juce::ValueTree getNoteExpressions (const juce::ValueTree& note);
        static juce::ValueTree getNoteExpressionLane (const juce::ValueTree& note,
                                                       const juce::String& expression);
        juce::ValueTree getOrCreateNoteExpressionLane (juce::ValueTree note,
                                                        const juce::String& expression);
        juce::ValueTree addNoteExpressionPoint (juce::ValueTree note,
                                                 const juce::String& expression,
                                                 double offsetQuarter, float value01);
        void moveNoteExpressionPoint (juce::ValueTree point,
                                      double offsetQuarter, float value01);
        void removeNoteExpressionPoint (juce::ValueTree point);
        void clearNoteExpression (juce::ValueTree note, const juce::String& expression);

        static juce::MidiMessage noteExpressionToMidi (const juce::String& expression,
                                                        int channel, float value01);

        juce::ValueTree addNote (juce::ValueTree midiSource, int noteNumber,
                                 double startSeconds, double lengthSeconds,
                                 float velocity);
        juce::ValueTree addNoteBeats (juce::ValueTree midiSource, int noteNumber,
                                      double startQuarter, double lengthQuarters,
                                      float velocity);
        juce::ValueTree duplicateNote (juce::ValueTree midiSource,
                                       const juce::ValueTree& note,
                                       double startSeconds);
        juce::ValueTree duplicateNoteBeats (juce::ValueTree midiSource,
                                            const juce::ValueTree& note,
                                            double startQuarter);
        void moveNote (juce::ValueTree note, int noteNumber, double startSeconds);
        void moveNoteBeats (juce::ValueTree note, int noteNumber, double startQuarter);
        void resizeNote (juce::ValueTree note, double lengthSeconds);
        void resizeNoteBeats (juce::ValueTree note, double lengthQuarters);
        void setNoteVelocity (juce::ValueTree note, float velocity);

        // Step-sequencer fields. Probability is the chance the note sounds on a
        // given pass (1 = always); ratchet retriggers it N times inside its own
        // length (1 = once). Both are absent by default, so old projects and
        // every existing note behave exactly as before.
        // Per-note MIDI channel (1..16). Absent means channel 1, so nothing
        // that already exists changes meaning. This is what a multi-timbral
        // instrument splits on, and the foundation MPE needs.
        void setNoteChannel (juce::ValueTree note, int channel);
        static int getNoteChannel (const juce::ValueTree& note)
        {
            return juce::jlimit (1, 16, (int) note.getProperty (ids::channel, 1));
        }

        void setNoteProbability (juce::ValueTree note, double p);
        void setNoteRatchet (juce::ValueTree note, int count);
        void setNoteCondition (juce::ValueTree note, music::NoteCondition condition,
                               int cycle = 2);
        static double getNoteProbability (const juce::ValueTree& note)
        {
            return juce::jlimit (0.0, 1.0, (double) note.getProperty (ids::probability, 1.0));
        }
        static int getNoteRatchet (const juce::ValueTree& note)
        {
            return juce::jlimit (1, 8, (int) note.getProperty (ids::ratchet, 1));
        }
        static music::NoteCondition getNoteCondition (const juce::ValueTree& note)
        {
            const auto value = note.getProperty (ids::condition).toString();
            if (value == "fill")        return music::NoteCondition::fill;
            if (value == "notFill")     return music::NoteCondition::notFill;
            if (value == "oneIn")       return music::NoteCondition::oneIn;
            if (value == "previous")    return music::NoteCondition::previous;
            if (value == "notPrevious") return music::NoteCondition::notPrevious;
            return music::NoteCondition::always;
        }
        static int getNoteConditionCycle (const juce::ValueTree& note)
        {
            return juce::jlimit (2, 8, (int) note.getProperty (ids::conditionCycle, 2));
        }
        void removeNote (juce::ValueTree note);

        // Split a note at a source time STRICTLY inside it; returns the right
        // half (same pitch and velocity), or an invalid tree when the time is
        // at or outside the note's edges - there is nothing to split there.
        juce::ValueTree splitNote (juce::ValueTree note, double atSeconds);

        // Glue: within each MIDI Source and channel, for each pitch present, one note
        // spanning from the earliest start to the latest end (gaps included -
        // predictable, and how join works elsewhere). The earliest note
        // survives with its velocity; other Sources/channels/pitches stay separate.
        void glueNotes (const juce::Array<juce::ValueTree>& notesToGlue);

        // Tape-style punch clearing, for replace-mode recording: remove the
        // notes that START in [startSeconds, endSeconds), and truncate a note
        // that began earlier but sustains into the range so it ends where the
        // range begins. Notes starting after the range are untouched.
        void clearNotesInRange (juce::ValueTree midiSource,
                                double startSeconds, double endSeconds);
        // Same idea for one controller lane's points (points have no length,
        // so it is a plain remove of those inside the range).
        void clearLanePointsInRange (juce::ValueTree lane,
                                     double startSeconds, double endSeconds);

        // The piano↔drum toggle is a VIEW flag on the track — flipping it must
        // never touch any Source (that's the no-data-loss guarantee).
        void setEditorMode (juce::ValueTree track, const juce::String& mode); // piano|score|drum
        static juce::String getEditorMode (const juce::ValueTree& track);
        static juce::ValueTree getDrumMap (const juce::ValueTree& track);

        // Per-pad mute/solo, stored on the DrumMap's Pad nodes (reusing the
        // track property names). Solo wins over mute, exactly like the mixer:
        // if ANY pad is soloed, only soloed pads play.
        void setPadMuted (juce::ValueTree pad, bool muted);
        void setPadSoloed (juce::ValueTree pad, bool soloed);
        static bool getPadMuted  (const juce::ValueTree& pad) { return (bool) pad.getProperty (ids::mute, false); }
        static bool getPadSoloed (const juce::ValueTree& pad) { return (bool) pad.getProperty (ids::solo, false); }
        static bool anyPadSoloed (const juce::ValueTree& drumMap);

        // Choke group: pads sharing a non-zero group cut each other off (the
        // classic closed-hat-kills-open-hat behaviour). 0 = no group.
        void setPadChokeGroup (juce::ValueTree pad, int group);
        static int getPadChokeGroup (const juce::ValueTree& pad) { return (int) pad.getProperty (ids::chokeGroup, 0); }
        // The choke group of whichever pad plays `padNote`, or 0.
        static int chokeGroupForNote (const juce::ValueTree& drumMap, int padNote);

        // Pad management. Removing a pad does NOT delete the notes on it - they
        // become hidden (the grid already reports a hidden-note count), so
        // reinstating the pad brings the part back. Non-destructive by default.
        juce::ValueTree addPad (juce::ValueTree track, int noteNumber, const juce::String& name);
        void removePad (juce::ValueTree pad);
        void movePad (juce::ValueTree drumMap, int fromIndex, int toIndex);
        void setPadNote (juce::ValueTree pad, int noteNumber);
        void setPadName (juce::ValueTree pad, const juce::String& name);
        // The lowest MIDI note not already used by a pad in this map (for "add pad").
        static int firstFreePadNote (const juce::ValueTree& drumMap);

        // Would a note on `padNote` be heard, given the map's mute/solo state?
        // Used by the engine snapshot and the drum grid's dimming.
        static bool isPadAudible (const juce::ValueTree& drumMap, int padNote);

        double getBpm() const;
        void setBpm (double);

        // Tempo/meter/key maps. The legacy getBpm()/getTimeSig() pair returns the
        // value at song start; position-aware callers use the map or `*AtSeconds`.
        // Points are stored in absolute quarter-note beats and all edits are
        // undoable. The point at beat zero is permanent.
        music::TempoMap tempoMap() const;
        music::TimeSignatureMap timeSignatureMap() const;
        music::KeySignatureMap keySignatureMap() const;
        juce::ValueTree tempoPoints() const;
        juce::ValueTree timeSignaturePoints() const;
        juce::ValueTree keySignaturePoints() const;

        double getBpmAtSeconds (double seconds) const;
        music::TimeSig getTimeSigAtSeconds (double seconds) const;

        juce::ValueTree addTempoPoint (double quarter, double bpm,
                                       bool rampFromPrevious = false,
                                       bool beginUndoTransaction = true);
        void setTempoPoint (juce::ValueTree point, double quarter, double bpm);
        void setTempoPointRampToNext (juce::ValueTree point, bool linear);
        void removeTempoPoint (juce::ValueTree point);

        juce::ValueTree addTimeSignaturePoint (double quarter, int numerator, int denominator);
        void setTimeSignaturePoint (juce::ValueTree point, double quarter,
                                    int numerator, int denominator);
        void removeTimeSignaturePoint (juce::ValueTree point);

        juce::ValueTree addKeySignaturePoint (double quarter, int root, int mode);
        void setKeySignaturePoint (juce::ValueTree point, double quarter,
                                   int root, int mode);
        void removeKeySignaturePoint (juce::ValueTree point);

        // Project-start time signature (default 4/4). Existing callers retain
        // their behaviour; new timeline-aware code uses getTimeSigAtSeconds().
        music::TimeSig getTimeSig() const;
        void setTimeSig (int numerator, int denominator);

        // ── Musical time (beats ↔ seconds) ────────────────────────────────────
        // Musical positions (clip/note/automation/marker times) are STORED in
        // quarter-note beats; these helpers expose them as seconds at the current
        // tempo, and write seconds back as beats. Everything outside the model
        // works in seconds and goes through here, so changing the tempo re-times
        // the song with no stored position rewritten. Setters take the
        // UndoManager explicitly (pass &undo for user edits, nullptr for
        // construction/migration) to preserve each call site's undo behaviour.
        double beatsToSeconds (double beats) const;
        double secondsToBeats (double seconds) const;
        double beatSpanToSeconds (double startBeat, double lengthBeats) const;
        double secondsSpanToBeats (double startSeconds, double lengthSeconds) const;

        double clipStartSeconds   (const juce::ValueTree& clip) const;
        double clipLengthSeconds  (const juce::ValueTree& clip) const;
        double clipOffsetSeconds  (const juce::ValueTree& clip) const;  // audio: source seconds
        double songSecondsToMidiSourceSeconds (const juce::ValueTree& clip,
                                                double songSeconds) const;
        double midiSourceSecondsToSongSeconds (const juce::ValueTree& clip,
                                                double sourceSeconds) const;
        double midiClipSourceLengthSeconds (const juce::ValueTree& clip) const;
        void setMidiClipSourceLengthSeconds (juce::ValueTree clip, double sourceSeconds,
                                              juce::UndoManager* um);
        double midiClipSourceLoopLengthSeconds (const juce::ValueTree& clip) const;
        void setMidiClipSourceLoopLengthSeconds (juce::ValueTree clip, double sourceSeconds);
        double clipFadeInSeconds  (const juce::ValueTree& clip) const;
        double clipFadeOutSeconds (const juce::ValueTree& clip) const;
        void setClipStartSeconds   (juce::ValueTree clip, double s, juce::UndoManager* um);
        void setClipLengthSeconds  (juce::ValueTree clip, double s, juce::UndoManager* um);
        void setClipOffsetSeconds  (juce::ValueTree clip, double s, juce::UndoManager* um);
        void setClipFadeInSeconds  (juce::ValueTree clip, double s, juce::UndoManager* um);
        void setClipFadeOutSeconds (juce::ValueTree clip, double s, juce::UndoManager* um);

        double noteStartSeconds  (const juce::ValueTree& note) const;
        double noteLengthSeconds (const juce::ValueTree& note) const;
        void setNoteStartSeconds  (juce::ValueTree note, double s, juce::UndoManager* um);
        void setNoteLengthSeconds (juce::ValueTree note, double s, juce::UndoManager* um);

        double pointTimeSeconds  (const juce::ValueTree& point) const;
        double markerTimeSeconds (const juce::ValueTree& marker) const;
        void setPointTimeSeconds  (juce::ValueTree point,  double s, juce::UndoManager* um);
        void setMarkerTimeSeconds (juce::ValueTree marker, double s, juce::UndoManager* um);

        // ── Arrangement markers / locators (project level) ────────────────────
        juce::ValueTree markers() const;     // the Markers node (created on demand)
        juce::ValueTree addMarker (double timeSeconds, const juce::String& name);
        void renameMarker (juce::ValueTree marker, const juce::String& name);

        // ── Sections ──────────────────────────────────────────────────────────
        // A section is a marker with a LENGTH: "Verse 1" covering bars 5-12
        // rather than a flag at bar 5. Same node type on purpose - a section is
        // a marker that happens to span time, and splitting them into two lists
        // would double the ruler code and the save format for no gain.
        // length absent or 0 = a plain point marker, which is what every
        // existing marker is, so old projects need no migration.
        juce::ValueTree addSection (double startSeconds, double lengthSeconds,
                                    const juce::String& name);
        void setMarkerLengthSeconds (juce::ValueTree marker, double lengthSeconds);
        double markerLengthSeconds (const juce::ValueTree& marker) const;
        static bool isSection (const juce::ValueTree& marker)
        {
            return (double) marker.getProperty (ids::length, 0.0) > 0.0;
        }

        // Marker colour, reusing ids::colour (ARGB int) exactly as clips and
        // tracks do. Absent = the default accent, so old projects look the same
        // and a project only gains colour where someone asked for it.
        void setMarkerColourArgb (juce::ValueTree marker, int argb);
        void clearMarkerColour (juce::ValueTree marker);
        static bool hasMarkerColour (const juce::ValueTree& marker)
        {
            return marker.hasProperty (ids::colour);
        }
        void removeMarker (juce::ValueTree marker);

        // ── Project chord track ──────────────────────────────────────────────
        // Chord regions are stored in musical beats like clips and markers, so
        // tempo changes move/resize them with the song. Setters join the
        // caller's current undo transaction; add/remove begin their own.
        juce::ValueTree chords() const;
        juce::ValueTree addChord (double startSeconds, double lengthSeconds,
                                  int rootPitchClass, const juce::String& quality,
                                  int inversion = 0, const juce::String& customName = {});
        void setChordSpanSeconds (juce::ValueTree chord, double startSeconds,
                                  double lengthSeconds);
        void setChordDefinition (juce::ValueTree chord, int rootPitchClass,
                                 const juce::String& quality, int inversion,
                                 const juce::String& customName = {});
        double chordStartSeconds (const juce::ValueTree& chord) const;
        double chordLengthSeconds (const juce::ValueTree& chord) const;
        juce::ValueTree chordAtSeconds (double songSeconds) const;
        void removeChord (juce::ValueTree chord);

        // ── Project groove library ──────────────────────────────────────────
        // Groove offsets are normalized fractions of a grid step, so the feel
        // survives tempo changes. stepBeats records the intended grid and lets
        // the MIDI editor switch to it when a template is recalled.
        juce::ValueTree grooves() const;
        juce::ValueTree addGrooveTemplate (const juce::String& name,
                                           double stepBeats,
                                           const music::GrooveTemplate& groove);
        static music::GrooveTemplate grooveTemplate (const juce::ValueTree& groove);
        static double grooveStepBeats (const juce::ValueTree& groove);
        void removeGrooveTemplate (juce::ValueTree groove);

        // ── Plugin insert chains ──────────────────────────────────────────────
        // A Plugin node stores the plugin's IDENTITY (PluginDescription XML)
        // and, after a save, its opaque state blob. The live instance lives in
        // the engine layer; the model only describes it.
        // slot tags the staged-hosting position (see pluginslot). Adding an
        // "instrument" replaces any existing one — one instrument per track.
        // New instruments require a MIDI track; other destinations return an
        // invalid node without changing the chain or undo history.
        static bool canAddInstrument (const juce::ValueTree& track);
        juce::ValueTree addPlugin (juce::ValueTree track, const juce::String& descXml,
                                   const juce::String& displayName,
                                   const juce::String& slot = pluginslot::audiofx,
                                   const juce::String& initialStateBlob = {});
        void removePlugin (juce::ValueTree pluginNode);
        // Reorder a plugin within its slot (delta -1 = earlier, +1 = later).
        void movePlugin (juce::ValueTree pluginNode, int delta);
        void setPluginEnabled (juce::ValueTree pluginNode, bool enabled);
        // External key input for an insert. Returns false when the source does
        // not exist, is the insert's own track, or would create a routing cycle.
        bool setPluginSidechain (juce::ValueTree pluginNode,
                                 const juce::String& sourceTrackId);
        bool canSetPluginSidechain (const juce::ValueTree& pluginNode,
                                    const juce::String& sourceTrackId) const;
        static juce::String getPluginSidechain (const juce::ValueTree& pluginNode);
        void setPluginStateBlob (juce::ValueTree pluginNode, const juce::String& base64);
        static juce::ValueTree getPlugins (const juce::ValueTree& track);   // may be invalid
        static juce::ValueTree getInstrument (const juce::ValueTree& track); // slot=instrument, else invalid
        juce::ValueTree getPluginNodeById (const juce::String& nodeId) const;
        // A normal mixer/bus track whose input is one auxiliary output bus of
        // a plugin. One track per (plugin,bus); bus zero remains on
        // the owning MIDI track and is never duplicated.
        juce::ValueTree addPluginOutputTrack (juce::ValueTree pluginNode,
                                              int busIndex,
                                              const juce::String& busName);
        juce::ValueTree getPluginOutputTrack (const juce::String& pluginNodeId,
                                              int busIndex) const;
        static juce::String getTrackPluginRef (const juce::ValueTree& track);
        static int getTrackPluginBus (const juce::ValueTree& track);

        // ── Routing ───────────────────────────────────────────────────────────
        // A track's output: the id of the bus/return it feeds, or "" = master.
        void setTrackOutput (juce::ValueTree track, const juce::String& destTrackId);
        static juce::String getTrackOutput (const juce::ValueTree& track);

        juce::ValueTree addSend (juce::ValueTree track, const juce::String& destTrackId);
        void removeSend (juce::ValueTree send);
        void setSendLevelDb (juce::ValueTree send, float dB);
        void setSendOn (juce::ValueTree send, bool on);
        void setSendPreFader (juce::ValueTree send, bool pre);
        // Where the send lands in the return's stereo field (-1..+1, 0 = centre).
        void setSendPan (juce::ValueTree send, float pan);
        static juce::ValueTree getSends (const juce::ValueTree& track);  // may be invalid

        juce::ValueTree getTrackById (const juce::String& trackId) const;

        // The Track that owns a clip — works for BOTH timeline clips (parent is
        // the track's Clips node) AND Dumpster/launcher slots (parent is
        // ClipLauncher; resolved via the slot's trackRef). Invalid if neither.
        juce::ValueTree trackForClip (const juce::ValueTree& clip) const;

        // ── Automation ────────────────────────────────────────────────────────
        // One Lane per (track, param). Points stay sorted by time. paramRef is
        // a string: "gainDb", "pan", or "pl_<pluginNodeId>_<paramIndex>".
        juce::ValueTree getOrCreateLane (juce::ValueTree track, const juce::String& paramRef);

        // The paramRef for a hosted plugin parameter's automation lane. The chain
        // menu and the inspector's Automate picker both create lanes, and they must
        // agree exactly or one parameter ends up with two lanes that each hold half
        // its curve. `parameterIndex` is the raw index into the instance's parameter
        // list, which is what the engine resolves the ref back to.
        static juce::String pluginParameterLaneId (const juce::String& nodeId,
                                                   int parameterIndex)
        { return "pl_" + nodeId + "_" + juce::String (parameterIndex); }
        static juce::ValueTree getLane (const juce::ValueTree& track, const juce::String& paramRef);
        static juce::String trimParamRef (const juce::String& paramRef)
        {
            return "trim_" + paramRef;
        }
        static bool isTrimParamRef (const juce::String& paramRef)
        {
            return paramRef.startsWith ("trim_");
        }

        juce::ValueTree getOrCreateLane (juce::ValueTree track, const juce::Identifier& param)
        {
            return getOrCreateLane (track, param.toString());
        }
        static juce::ValueTree getLane (const juce::ValueTree& track, const juce::Identifier& param)
        {
            return getLane (track, param.toString());
        }

        juce::ValueTree addAutomationPoint (juce::ValueTree lane, double timeSeconds, float value);
        juce::ValueTree addControllerPointBeats (juce::ValueTree lane,
                                                  double sourceQuarter, float value);
        void moveAutomationPoint (juce::ValueTree point, double timeSeconds, float value);
        void removeAutomationPoint (juce::ValueTree point);

        // Bend the segment LEAVING this point toward the next (-1..1, 0 = linear).
        void setAutomationPointCurve (juce::ValueTree point, float curve);

        // Write-mode helper: replaces any point within ±windowSeconds of t,
        // so recording a fader ride doesn't pile up thousands of points.
        void writeAutomationPoint (juce::ValueTree lane, double t, float value,
                                   double windowSeconds = 0.05);

        // Simplify any ordinary automation lane in its native parameter units
        // (dB, pan, normalized plugin value...). Endpoints and authored curve
        // anchors survive. Caller starts the undo transaction.
        int thinAutomationLane (juce::ValueTree lane, float tolerance);

        // ── Clip-owned gain/pan envelopes ───────────────────────────────────
        // Reuses Clip > Automation > Lane > Point, but point time is LOCAL
        // quarter-note offset into the clip. Moving a clip therefore carries
        // its envelope; splitting/trimming windows it with boundary anchors.
        static juce::ValueTree getClipLane (const juce::ValueTree& clip,
                                            const juce::String& paramRef);
        juce::ValueTree getOrCreateClipLane (juce::ValueTree clip,
                                             const juce::String& paramRef);
        juce::ValueTree addClipAutomationPoint (juce::ValueTree clip,
                                                const juce::String& paramRef,
                                                double localSeconds, float value);
        void moveClipAutomationPoint (juce::ValueTree clip, juce::ValueTree point,
                                      double localSeconds, float value);
        double clipAutomationPointSeconds (const juce::ValueTree& clip,
                                           const juce::ValueTree& point) const;
        void clearClipAutomationLane (juce::ValueTree clip,
                                      const juce::String& paramRef);

        // ── Modulation (sources → params; the mod matrix) ───────────────────────
        // Each Track holds Modulators; each Modulator holds Targets that
        // route it to a paramRef ("gainDb" | "pan" | "pl_<nodeId>_<idx>" |
        // "native_<module>:<id>", same addressing as automation). A source +
        // N targets forms the matrix. Native refs are reserved here even where
        // a modulation destination is not yet exposed by the engine/UI.
        static juce::ValueTree getModulators (const juce::ValueTree& track);   // may be invalid
        juce::ValueTree addModulator (juce::ValueTree track);                  // new LFO, sensible defaults
        void removeModulator (juce::ValueTree modulator);

        juce::ValueTree addModTarget (juce::ValueTree modulator,
                                      const juce::String& paramRef, float depth = 0.25f);
        static juce::ValueTree getModTarget (const juce::ValueTree& modulator,
                                             const juce::String& paramRef);
        void removeModTarget (juce::ValueTree target);
        void setModTargetDepth (juce::ValueTree target, float depth);
        void setModTargetCurve (juce::ValueTree target, const juce::String& curveName);

        // Source parameter setters (all undoable):
        void setModSourceType (juce::ValueTree mod, const juce::String& sourceType);
        void setModShape   (juce::ValueTree mod, const juce::String& shape);
        void setModSync    (juce::ValueTree mod, bool tempoSynced);
        void setModRateHz  (juce::ValueTree mod, double hz);
        void setModRateBeats (juce::ValueTree mod, double beats);
        void setModPhase   (juce::ValueTree mod, double phase01);
        void setModBipolar (juce::ValueTree mod, bool bipolar);
        void setModEnabled (juce::ValueTree mod, bool on);
        void setModAttackMs (juce::ValueTree mod, double milliseconds);
        void setModReleaseMs (juce::ValueTree mod, double milliseconds);
        void setModSensitivity (juce::ValueTree mod, float decibels);
        void setModMacroValue (juce::ValueTree mod, float value01);
        void setModStepValues (juce::ValueTree mod, const juce::String& csvValues);

        // ── MIDI learn / parameter mappings ───────────────────────────────────
        juce::ValueTree midiMappings();
        static juce::ValueTree getMidiMappings (const juce::ValueTree& project);
        juce::ValueTree addMidiMapping (const juce::String& controllerRef,
                                        int channel, const juce::String& targetType,
                                        const juce::String& targetId, int targetParam = -1,
                                        const juce::String& sourceDevice = {});
        static juce::ValueTree getMidiMappingForTarget (const juce::ValueTree& project,
                                                        const juce::String& targetType,
                                                        const juce::String& targetId,
                                                        int targetParam = -1);
        void removeMidiMapping (juce::ValueTree mapping);
        void clearMidiMappings();
        void setMidiMappingChannel (juce::ValueTree mapping, int channel);
        void setMidiMappingRange (juce::ValueTree mapping, float minimum, float maximum);
        static float applyMidiMapping (const juce::ValueTree& mapping, float input01);

        // Controller moves are performance state, not undo history. They still
        // update the project tree so the normal snapshot rebuild sees the macro.
        void setModMacroValueFromController (juce::ValueTree mod, float value01);

        // ── Clip editing ──────────────────────────────────────────────────────
        void setClipName (juce::ValueTree clip, const juce::String& name);
        void moveClip (juce::ValueTree clip, double newStartSeconds);
        // Move only between compatible content lanes (audio→audio, MIDI→MIDI).
        // Returns true when the clip actually changed tracks; malformed/imported
        // data and bus/VCA destinations are rejected without touching the tree.
        bool moveClipToTrack (juce::ValueTree clip, juce::ValueTree destTrack);
        // Move the source window under a stationary clip. Timeline position,
        // duration and routing are deliberately left untouched.
        void slipClipContent (juce::ValueTree clip, double newContentOffsetSeconds);
        // Gesture form: translate a horizontal timeline-time drag into the
        // Source's native domain. MIDI uses quarter notes, so a tempo change
        // must not make one dragged beat become two beats of source movement.
        void slipClipContentByTimelineDelta (juce::ValueTree clip,
                                             double originalContentOffsetSeconds,
                                             double timelineStartSeconds,
                                             double timelineDeltaSeconds);
        // Move a shared edit point while preserving the pair's outer bounds.
        // The right clip's source window follows its new start so its content
        // remains anchored on the timeline. Returns false for unrelated clips.
        bool rollClipBoundary (juce::ValueTree leftClip, juce::ValueTree rightClip,
                               double newBoundarySeconds);
        void trimClip (juce::ValueTree clip, double newStart, double newLength,
                       double newContentOffset);
        // Lane height in the arrangement. Absent = the view's default; clamped
        // so a track can never be dragged to something unusable.
        void setTrackHeight (juce::ValueTree track, int px);
        static int getTrackHeight (const juce::ValueTree& track, int fallback)
        {
            const int h = (int) track.getProperty (ids::height, 0);
            return h > 0 ? h : fallback;
        }
        static constexpr int minTrackHeight = 44, maxTrackHeight = 320;   // 44: a 36 px button plus breathing room

        // Clip content looping: repeat the first `loopLength` seconds of content
        // for the whole clip length, instead of going silent past the end.
        // Enabling captures the clip's CURRENT length as the repeat unit - "it
        // repeats what you can see" - so stretching the clip afterwards adds
        // repetitions. 0 / absent = play once.
        void setClipLoopEnabled (juce::ValueTree clip, bool on);
        // Set the repeat unit explicitly, in seconds. This is what a drum
        // PATTERN length is: "one bar, repeated" rather than "whatever the clip
        // happens to be". Extends the clip when it is shorter than one pattern,
        // because a pattern you cannot hear once through is not a pattern.
        // 0 turns looping off.
        void setClipLoopLengthSeconds (juce::ValueTree clip, double seconds);
        double clipLoopLengthSeconds (const juce::ValueTree& clip) const;
        static bool getClipLooping (const juce::ValueTree& clip)
        {
            return (double) clip.getProperty (ids::loopLength, 0.0) > 0.0;
        }

        // Per-clip mute and colour. Both reuse the Track property names on the
        // Clip node - same meaning, one level down. Colour is optional: absent
        // means "inherit the track colour", which is the default look.
        void setClipMuted (juce::ValueTree clip, bool muted);
        static bool getClipMuted (const juce::ValueTree& clip) { return (bool) clip.getProperty (ids::mute, false); }
        // Stored as a plain ARGB int, not a juce::Colour: the model layer stays
        // free of juce_graphics, so the UI does the conversion.
        void setClipColourArgb (juce::ValueTree clip, juce::uint32 argb);
        void clearClipColour (juce::ValueTree clip);
        static bool hasClipColour (const juce::ValueTree& clip) { return clip.hasProperty (ids::colour); }
        static juce::uint32 getClipColourArgb (const juce::ValueTree& clip)
        {
            return (juce::uint32) (int) clip.getProperty (ids::colour, 0);
        }

        void setClipFadeCurve (juce::ValueTree clip, int curve);   // dsp::FadeCurve
        void setClipGainDb (juce::ValueTree clip, float dB);       // clip trim (stored linear)
        static float getClipGainDb (const juce::ValueTree& clip);
        // Audio clips: when on (default), the clip time-stretches to follow the
        // project tempo; when off it's pinned (fixed position + real length).
        void setClipFollowTempo (juce::ValueTree clip, bool follow);
        static bool getClipFollowTempo (const juce::ValueTree& clip);
        // Manual time-stretch factor (1.0 = none; >1 = longer/slower, pitch kept).
        // Multiplies on top of tempo follow. Clamped to a sane range.
        void setClipStretchRatio (juce::ValueTree clip, double ratio);
        static double getClipStretchRatio (const juce::ValueTree& clip);
        void setClipStretchMode (juce::ValueTree clip, int mode);
        static int getClipStretchMode (const juce::ValueTree& clip);

        // Assign an analysed tempo to an audio Source and retime every linked
        // follow-tempo clip so it still represents the same source span (and
        // the same repeat count for looped clips). One source, one truth.
        void setAudioSourceTempo (juce::ValueTree source, double bpm);

        struct WarpMarkerPoint
        {
            juce::ValueTree tree;
            double sourceSeconds = 0.0;
            double beat = 0.0;
        };

        // Warp markers belong to the Source, so clones and launcher copies see
        // the same transient grid. Getters return a source-time-sorted,
        // monotonic view; edits are undoable and preserve that invariant.
        static std::vector<WarpMarkerPoint> getWarpMarkers (const juce::ValueTree& source);
        juce::ValueTree addWarpMarker (juce::ValueTree source, double sourceSeconds,
                                       double beat, double baseBpm);
        void setWarpMarkerSourceSeconds (juce::ValueTree marker, double sourceSeconds);
        void removeWarpMarker (juce::ValueTree marker);
        void clearWarpMarkers (juce::ValueTree source);

        // Clip-context warp marker edits: propagate identically (offset-aligned)
        // across phase-locked EditGroup peer clips so multi-mic recordings stay
        // phase-coherent when warped.
        juce::ValueTree addWarpMarkerForClip (juce::ValueTree clip, double sourceSeconds,
                                              double beat, double baseBpm);
        void moveWarpMarkerForClip (juce::ValueTree clip, int markerIndex,
                                    double newSourceSeconds);
        void removeWarpMarkerForClip (juce::ValueTree clip, int markerIndex);
        void clearWarpMarkersForClip (juce::ValueTree clip);
        static double getSourceWarpBpm (const juce::ValueTree& source, double fallbackBpm);
        static double sourceBeatAtTime (const juce::ValueTree& source, double sourceSeconds,
                                        double fallbackBpm);
        static double sourceTimeAtBeat (const juce::ValueTree& source, double beat,
                                        double fallbackBpm);
        struct ClipWarpPoint
        {
            double sourceSeconds = 0.0;
            double outputSeconds = 0.0;
        };
        struct ClipWarpMap
        {
            std::vector<ClipWarpPoint> points;
            double sourceSpanSeconds = 0.0;
            double outputSpanSeconds = 0.0;
            bool needsWarp = false;
        };
        ClipWarpMap clipWarpMap (const juce::ValueTree& clip,
                                 const juce::ValueTree& source) const;
        double clipSourceOffsetAtOutput (const juce::ValueTree& clip,
                                         double outputSecondsIntoClip) const;
        void setClipFades (juce::ValueTree clip, double fadeIn, double fadeOut,
                           bool markAuto = false);
        void removeClip (juce::ValueTree clip);    // also GCs orphaned Sources
        // Remove `clip` and any phase-locked EditGroup peer clips in one pass
        // (caller owns the undo transaction). Returns the affected tracks.
        juce::Array<juce::ValueTree> removeClipWithEditGroup (juce::ValueTree clip);

        // ── Phase-locked multi-track edit & comp groups ───────────────────────
        // Project > EditGroups > EditGroup { id, name, enabled, phaseLock,
        // linkEdit, linkComp }. Orthogonal to visual folders, buses, and VCAs.
        juce::ValueTree editGroups() const;
        juce::ValueTree addEditGroup (const juce::String& name,
                                      bool phaseLock = true,
                                      bool linkEdit = true,
                                      bool linkComp = true);
        void removeEditGroup (juce::ValueTree group);
        void setEditGroupName (juce::ValueTree group, const juce::String& name);
        void setEditGroupEnabled (juce::ValueTree group, bool enabled);
        void setEditGroupPhaseLock (juce::ValueTree group, bool phaseLock);
        void setEditGroupLinkEdit (juce::ValueTree group, bool linkEdit);
        void setEditGroupLinkComp (juce::ValueTree group, bool linkComp);
        juce::ValueTree getEditGroupById (const juce::String& groupId) const;
        static bool isEditGroupEnabled (const juce::ValueTree& group);
        static bool isEditGroupPhaseLocked (const juce::ValueTree& group);
        static bool isEditGroupEditLinked (const juce::ValueTree& group);
        static bool isEditGroupCompLinked (const juce::ValueTree& group);

        void setTrackEditGroup (juce::ValueTree track, const juce::String& groupId);
        static juce::String getTrackEditGroup (const juce::ValueTree& track);
        juce::Array<juce::ValueTree> tracksInEditGroup (const juce::String& groupId) const;
        juce::Array<juce::ValueTree> activeEditGroupPeers (const juce::ValueTree& track,
                                                           bool forComp = false) const;
        // Returns `clip` followed by aligned clips on sibling tracks in its
        // active edit-linked EditGroup (or just `{ clip }` when ungrouped).
        juce::Array<juce::ValueTree> findEditGroupPeerClips (const juce::ValueTree& clip) const;

        // Glue a selection of MIDI clips on ONE track into a single clip
        // spanning from the earliest start to the latest end, with every note
        // and controller point rewritten to its position in the new clip. Gaps
        // between the originals are preserved as silence - the result sounds
        // identical, which is the whole contract of a glue.
        //
        // A fresh Source is created rather than reusing one of the originals,
        // so any OTHER clip that shared a glued Source (a clone) is untouched.
        // Returns the new clip, or an invalid tree when the selection is not
        // gluable (fewer than two clips, mixed tracks, or any non-MIDI clip -
        // audio needs an offline render, which is a different operation).
        juce::ValueTree glueClips (const juce::Array<juce::ValueTree>& clips);

        // Commit an already-rendered clip selection to a clean audio track
        // immediately below its source track. The caller owns rendering; this
        // method makes the model swap one undoable operation and deliberately
        // removes only the selected originals (overlapping unselected clips
        // remain untouched). Returns the new audio clip, or invalid when the
        // selection spans tracks / is stale / has no usable range.
        juce::ValueTree replaceClipsWithBounce (
            const juce::Array<juce::ValueTree>& clips,
            const juce::File& renderedAudio,
            double startSeconds, double lengthSeconds,
            double sourceOffsetSeconds = 0.0);

        // Reversible track freeze. The rendered file contains the input stage
        // and insert/instrument chain only; fader/pan automation, sends and
        // routing remain live. Original clips/plugins are retained inside the
        // project and survive save/load. Plugins added while frozen are kept
        // after the restored chain when unfreezing.
        static bool isTrackFrozen (const juce::ValueTree& track);
        juce::ValueTree freezeTrackWithAudio (
            juce::ValueTree track, const juce::File& renderedAudio,
            double lengthSeconds, double sourceOffsetSeconds = 0.0);
        bool unfreezeTrack (juce::ValueTree track);

        // ── Comp takes: alternative recordings for the same region ────────────
        // The ACTIVE take is a normal clip in Clips (so the engine plays it);
        // inactive takes live in a parallel Takes node and don't render.
        static juce::ValueTree getTakes (const juce::ValueTree& track);   // may be invalid
        void stashAsTake (juce::ValueTree clip, const juce::String& group);     // Clips → Takes
        void recordTakeStash (juce::ValueTree track, juce::ValueTree newClip);  // stash overlapping clips as takes
        void activateTake (juce::ValueTree takeClip);    // swap a stashed take in for the active one
        // Promote only [from,to) from a stashed full take. The current active
        // pass is archived before the first swipe; active clips become linked
        // comp segments while every original full take remains recoverable.
        juce::ValueTree compTakeRange (juce::ValueTree takeClip, double from, double to);
        // Ripple delete: remove the clip and pull every later clip on the same
        // track earlier by its length, closing the gap (one undoable step).
        void rippleDeleteClip (juce::ValueTree clip);

        // Copy = a fresh independent Source; clone = the SAME Source (linked).
        // Both land right after the original on the same track.
        juce::ValueTree duplicateClipCopy  (juce::ValueTree clip);
        juce::ValueTree duplicateClipClone (juce::ValueTree clip);

        // ── Clip clipboard (Cmd+C / X / V on the timeline) ────────────────────
        // Holds detached copies, so it survives deleting the originals (that is
        // what makes cut work) and is never written to the project file.
        // Paste follows the copy rule: each distinct copied Source is duplicated,
        // so edits never touch the original while intentional links within the
        // pasted group remain linked. Musical-time and relative-track offsets
        // are preserved, which is what makes copying a 3-track chorus and
        // pasting it as a second chorus work across tempo regions.
        void copyClipsToClipboard (const juce::Array<juce::ValueTree>& clips);
        bool clipboardHasClips() const   { return clipboard.getNumChildren() > 0; }
        int  clipboardNumClips() const   { return clipboard.getNumChildren(); }
        juce::Array<juce::ValueTree> pasteClipboard (juce::ValueTree destTrack,
                                                     double atSeconds);

        // Split a clip in two at an absolute time (must be strictly inside it).
        // Both halves window the SAME Source (a clone split); returns the new
        // right-hand clip, or an invalid tree if the time is out of range.
        juce::ValueTree splitClip (juce::ValueTree clip, double atSeconds);

        // Replace only [from, to) inside one audio clip with an already-rendered
        // clip-level file. Material either side survives as source-linked split
        // clips; the middle becomes a pinned, unity, unfaded independent Source
        // because those clip-level properties are already printed into it.
        // Caller starts the undo transaction. Returns the rendered middle.
        juce::ValueTree replaceClipRegionWithRender (
            juce::ValueTree clip, const juce::File& renderedAudio,
            double fromSecondsIntoClip, double toSecondsIntoClip);

        // Tape-style clear for REPLACE recording: make [from, to) empty on this
        // track. Clips wholly inside go; clips overlapping an edge are trimmed
        // back to it; a clip spanning the whole range is split so the middle can
        // be removed and both ends survive. Nothing outside the range moves -
        // this is a punch, not a ripple. Caller owns the undo transaction.
        void clearClipRange (juce::ValueTree track, double from, double to);

        // Arrangement time edits across ALL tracks (one undoable step each):
        //  insertTime — open a gap of `durationSeconds` at `atSeconds`: clips
        //    starting at/after it move later; a clip straddling it is split.
        //  removeTime — delete the range [startSeconds, endSeconds): clips inside
        //    it are removed, clips after it pull earlier, straddling clips are
        //    split at the boundaries. (Cut time / delete time.)
        void insertTime (double atSeconds, double durationSeconds);
        void removeTime (double startSeconds, double endSeconds);

        // How many clips (+ tray entries) reference this Source?
        int countSourceRefs (const juce::String& sourceId) const;

        // ── Auto-crossfade ────────────────────────────────────────────────────
        // Where two clips on `track` overlap, fade the earlier out and the
        // later in across the overlap (equal-power in the engine). Fades it
        // created are marked auto and removed again when the overlap goes;
        // manual fades are never touched.
        void applyAutoCrossfades (juce::ValueTree track);

        // ── Clip tray / bin (LEGACY — migrates into the launcher on load) ─────
        juce::ValueTree stashClipToTray (juce::ValueTree clip,
                                         const juce::String& category = {},
                                         const juce::String& nameOverride = {});   // keeps the clip
        void removeTrayClip (juce::ValueTree trayClip);
        void setTrayClipName     (juce::ValueTree trayClip, const juce::String& name);
        void setTrayClipCategory (juce::ValueTree trayClip, const juce::String& category);
        juce::ValueTree placeTrayClip (juce::ValueTree trayClip, juce::ValueTree track,
                                       double startSeconds, bool asClone);

        // ── Clip launcher (playable grid: track columns × scene rows) ─────────
        // A LauncherSlot is a clip snapshot minus timeline position (same shape
        // as the old TrayClip) plus its cell coordinates. Sources are shared +
        // reference-counted exactly like clips, so stashing copies no audio.
        juce::ValueTree clipLauncher() const { return state.getChildWithName (ids::ClipLauncher); }

        // Stash a timeline clip into cell (trackId, sceneIndex) — the original
        // stays on the timeline. An occupied cell is replaced (undoably).
        juce::ValueTree addLauncherSlot (juce::ValueTree clip, const juce::String& trackId,
                                         int sceneIndex, const juce::String& nameOverride = {});

        // Create a slot straight from a Source (browser file drops, fresh MIDI
        // clips) — no timeline clip involved. Replaces an occupied cell.
        juce::ValueTree addLauncherSlotRaw (const juce::String& trackId, int sceneIndex,
                                            const juce::String& sourceId,
                                            const juce::String& name, double lengthSeconds);
        void removeLauncherSlot   (juce::ValueTree slot);
        void setLauncherSlotName  (juce::ValueTree slot, const juce::String& name);
        void setLauncherFollowAction (juce::ValueTree slot, LauncherFollowAction action,
                                      int afterLoops = 1, double chance = 1.0,
                                      int targetScene = -1);
        static LauncherFollowAction getLauncherFollowAction (const juce::ValueTree& slot)
        {
            return sanitiseLauncherFollowAction (
                (int) slot.getProperty (ids::followAction, 0));
        }
        static int getLauncherFollowLoops (const juce::ValueTree& slot)
        {
            return juce::jlimit (1, 64, (int) slot.getProperty (ids::followLoops, 1));
        }
        static double getLauncherFollowChance (const juce::ValueTree& slot)
        {
            return juce::jlimit (0.0, 1.0,
                (double) slot.getProperty (ids::followChance, 1.0));
        }
        static int getLauncherFollowTarget (const juce::ValueTree& slot)
        {
            return juce::jmax (-1, (int) slot.getProperty (ids::followTarget, -1));
        }
        juce::ValueTree launcherSlotAt (const juce::String& trackId, int sceneIndex) const;
        int  firstFreeScene (const juce::String& trackId) const;   // lowest empty row in a column

        // Place a slot's content onto the timeline (linked clone or fresh copy).
        juce::ValueTree placeLauncherSlot (juce::ValueTree slot, juce::ValueTree track,
                                           double startSeconds, bool asClone);

        // One-time migration: legacy ClipTray entries become launcher cells on
        // the first compatible track (audio→audio, midi→midi), one per scene
        // row; the tray node is then removed. Not undoable (load-time
        // normalization, not a user edit). Safe to call when there's no tray.
        void migrateTrayToLauncher();

        // Per-track mix controls. Defaults if the property is absent:
        // gain 0 dB, pan centre, not muted, not soloed.
        void  setTrackGainDb (juce::ValueTree track, float dB);
        void  setTrackDelayMs (juce::ValueTree track, float milliseconds);
        void  setTrackPan    (juce::ValueTree track, float pan);    // -1..+1
        void  setTrackMute   (juce::ValueTree track, bool mute);
        void  setTrackSolo   (juce::ValueTree track, bool solo);

        // Solo-safe: this track keeps playing while OTHER tracks are soloed.
        // The case it exists for is a reverb return - soloing the vocal that
        // feeds it should not also mute the reverb you are trying to judge.
        void setTrackSoloSafe (juce::ValueTree track, bool safe);
        static bool getTrackSoloSafe (const juce::ValueTree& track)
        {
            return (bool) track.getProperty (ids::soloSafe, false);
        }

        static float getTrackGainDb (const juce::ValueTree& track);
        static float getTrackDelayMs (const juce::ValueTree& track);
        static float getTrackPan    (const juce::ValueTree& track);
        static bool  getTrackMute   (const juce::ValueTree& track);
        static bool  getTrackSolo   (const juce::ValueTree& track);

        // Input stage: trim and polarity invert, applied BEFORE the insert
        // chain (so trim drives the plugins). Defaults: 0 dB, not inverted.
        void  setTrackTrimDb   (juce::ValueTree track, float dB);
        void  setTrackPolarity (juce::ValueTree track, bool invert);

        // Input high-pass: a rumble / handling-noise filter ahead of the
        // inserts, so a compressor is not reacting to sub-bass nobody can hear.
        // 0 = off, usable band 20..400 Hz. Absent = off, so nothing changes by
        // default and old projects sound identical.
        void  setTrackHighPassHz (juce::ValueTree track, float hz);
        static float getTrackHighPassHz (const juce::ValueTree& track)
        {
            const float hz = (float) track.getProperty (ids::hpHz, 0.0f);
            return hz <= 0.0f ? 0.0f : juce::jlimit (20.0f, 400.0f, hz);
        }
        static float getTrackTrimDb   (const juce::ValueTree& track)
        {
            return (float) track.getProperty (ids::trimDb, 0.0f);
        }
        static bool  getTrackPolarity (const juce::ValueTree& track)
        {
            return (bool) track.getProperty (ids::polarity, false);
        }

        // How pan controls treat a STEREO source.
        //   balance (default) - turns one side down. Panning hard right throws
        //                       the left channel's content away entirely.
        //   stereo            - moves the whole image. The two input channels
        //                       are placed at pan-1 and pan+1 (clamped), so
        //                       hard right collapses the image to the right
        //                       instead of deleting half of it.
        //   dual              - independently position the left and right input
        //                       channels. Defaults to L100/R100, exact unity.
        // Balance stays the default so every existing project sounds identical.
        enum class TrackPanMode { balance, stereo, dual };
        void setTrackPanMode (juce::ValueTree track, TrackPanMode mode);
        void setTrackPanMode (juce::ValueTree track, bool stereo);
        static TrackPanMode getTrackPanMode (const juce::ValueTree& track)
        {
            const auto value = track.getProperty (ids::panMode).toString();
            if (value == "dual")   return TrackPanMode::dual;
            if (value == "stereo") return TrackPanMode::stereo;
            return TrackPanMode::balance;
        }
        static bool getTrackStereoPan (const juce::ValueTree& track)
        {
            return getTrackPanMode (track) == TrackPanMode::stereo;
        }
        static bool getTrackDualPan (const juce::ValueTree& track)
        { return getTrackPanMode (track) == TrackPanMode::dual; }
        void setTrackPanLeft  (juce::ValueTree track, float pan);
        void setTrackPanRight (juce::ValueTree track, float pan);
        static float getTrackPanLeft (const juce::ValueTree& track)
        { return (float) track.getProperty (ids::panLeft, -1.0f); }
        static float getTrackPanRight (const juce::ValueTree& track)
        { return (float) track.getProperty (ids::panRight, 1.0f); }
        static constexpr float minTrimDb = -24.0f, maxTrimDb = 24.0f;

        void setTrackArmed (juce::ValueTree track, bool armed);
        // Device-input route captured when recording starts. Absent properties
        // mean stereo inputs 1/2, preserving every existing project's sound.
        // The host captures up to 16 active inputs at once, selected from as
        // many as 64 physical interface channels. Keeping the physical number
        // in the project makes routing stable when the enabled mask changes.
        static constexpr int maxTrackInputChannels = 64;
        void setTrackInput (juce::ValueTree track, int firstChannel, int numChannels);
        static int getTrackInputChannel (const juce::ValueTree& track);
        static int getTrackInputChannels (const juce::ValueTree& track);
        // Empty = hardware input; "master" or a bus/return track id records
        // the post-fader internal output in stereo.
        void setTrackRecordSource (juce::ValueTree track, const juce::String& sourceId);
        static juce::String getTrackRecordSource (const juce::ValueTree& track);

        // External hardware MIDI output (MIDI tracks only). Empty identifier = none.
        // Channel 0 preserves each note/controller's own channel; 1..16 forces all
        // channel-voice messages onto that channel.
        void setTrackMidiOutput (juce::ValueTree track, const juce::String& deviceIdentifier,
                                 int channel = 0);
        static juce::String getTrackMidiOutDevice (const juce::ValueTree& track);
        static int getTrackMidiOutChannel (const juce::ValueTree& track);

        // Per-track external hardware audio insert (send out -> analog/outboard ->
        // return in) with wet/dry blend and Ping-measured PDC latency compensation.
        struct HardwareInsertConfig
        {
            bool  enabled        = false;
            int   outChannel     = -1;    // zero-based physical first output channel
            int   inChannel      = -1;    // zero-based physical first input channel
            int   numChannels    = 2;     // 1 = mono, 2 = stereo
            float sendDb         = 0.0f;  // -24..+12 dB
            float returnDb       = 0.0f;  // -24..+12 dB
            float mix            = 1.0f;  // 0..1
            int   latencySamples = 0;     // 0..48000 samples

            bool isConfigured() const noexcept
            {
                return outChannel >= 0 && inChannel >= 0;
            }
            bool isActive() const noexcept
            {
                return enabled && isConfigured();
            }
        };
        static constexpr int maxHardwareInsertLatencySamples = 48000;
        void setTrackHardwareInsert (juce::ValueTree track, const HardwareInsertConfig& config);
        void setTrackHardwareInsertEnabled (juce::ValueTree track, bool enabled);
        void setTrackHardwareInsertLatency (juce::ValueTree track, int latencySamples);
        static HardwareInsertConfig getTrackHardwareInsert (const juce::ValueTree& track);
        // Per-track colour (timeline header/clips + mixer), as an ARGB int — the
        // model stays free of juce_graphics. Clear = auto-by-index.
        void setTrackColour (juce::ValueTree track, juce::uint32 argb);
        void clearTrackColour (juce::ValueTree track);
        static bool getTrackArmed (const juce::ValueTree& track);

        // Registers `audioFile` as a Source and returns its id. If the same
        // file is already registered, returns the existing Source (so two clips
        // of one file share content — the clip≠source split doing its job).
        juce::String addAudioSource (const juce::File& audioFile);
        // Import may discover that a nominal audio file is unreadable after it
        // has been registered. Remove that still-unreferenced Source so a
        // rejected OS drop cannot leave hidden project debris.
        void discardUnusedAudioSource (const juce::String& sourceId);

        juce::ValueTree addClip (juce::ValueTree track,
                                 const juce::String& sourceId,
                                 double startSeconds,
                                 double lengthSeconds,
                                 const juce::String& clipName);

        void setMasterGainDb (float dB);
        float getMasterGainDb() const;

        ProjectMetadata getProjectMetadata() const;
        void setProjectMetadata (const ProjectMetadata&);
        static juce::String normalizeIsrc (juce::String text);
        static bool isValidIsrc (const juce::String& normalized);

        // Pan law applies to the whole project (it is a mix convention, not a
        // per-track choice). Stored as the dsp::PanLaw index; absent = -3 dB.
        void setPanLawIndex (int law);
        int  getPanLawIndex() const;

        // ── Lookups ───────────────────────────────────────────────────────────
        juce::ValueTree getSourceById (const juce::String& sourceId) const;

        // ── Persistence (XML; round-trips the whole document) ─────────────────
        bool saveTo (const juce::File&, juce::StringArray* uncollectedMedia = nullptr);
        bool saveSnapshotTo (const juce::File&);   // raw XML, absolute paths — for autosave
        bool loadFrom (const juce::File&);   // false (and state untouched) on bad file
        juce::StringArray missingAudioFiles() const;   // audio Sources whose file is gone

        // Relink: for each missing audio Source, search `searchFolder`
        // recursively for an unambiguous filename. Multiple candidates OR
        // different missing originals sharing a name require explicit selection.
        // Returns the ids of the Sources that were relinked, so the caller can
        // invalidate their cached decodes.
        juce::StringArray relinkMissingAudio (const juce::File& searchFolder,
                                             juce::StringArray* ambiguousSources = nullptr);
        bool relinkMissingAudioFile (const juce::String& sourceId, const juce::File& chosenFile);
        juce::StringArray collectMediaInto (const juce::File& projectDir); // returns missing/uncopied paths

        static juce::String newId()         { return juce::Uuid().toString(); }

    private:
        juce::ValueTree addTrack (const juce::String& name, const juce::String& kind);
        static juce::ValueTree makeDefaultProject();
        static juce::ValueTree makeNativeStrip (bool includeLimiter);
        static void ensureNativeStrip (juce::ValueTree owner, bool includeLimiter,
                                       juce::UndoManager* undoManager);
        void normalizeNativeStrips();

        // Split with NO transaction of its own, so the time-edit ops can compose
        // many splits into a single undoable step. splitClip() wraps this.
        juce::ValueTree splitClipImpl (juce::ValueTree clip, double atSeconds);
        void activateTakeSingle (juce::ValueTree takeClip);
        juce::ValueTree compTakeRangeSingle (juce::ValueTree takeClip, double from, double to);
        juce::Array<juce::ValueTree> findEditGroupPeerTakes (const juce::ValueTree& takeClip) const;
        static void shiftClipAutomationPoints (juce::ValueTree clip,
                                               double deltaQuarter,
                                               juce::UndoManager* undo);

        // The ONE place beats↔seconds happens — every musical-time helper routes
        void migrateSecondsToBeats (double fileBpm);   // load migration (schema v1→v2)
        void migrateToTempoMap();                      // schema v2→v3
        void normalizeMidiSources();                   // repair missing editable containers on load

        // Detached on purpose: not a child of `state`, so it is outside undo and
        // outside the saved file. Each child is a Clip copy carrying its Source
        // copy and the track offset it was taken from.
        juce::ValueTree clipboard { "ClipClipboard" };

        int undoStepDepth = 0;   // live ScopedUndoSteps

        JUCE_DECLARE_NON_COPYABLE (ProjectModel)
    };
}
