#pragma once

#include <juce_data_structures/juce_data_structures.h>

// ─────────────────────────────────────────────────────────────────────────────
//  The project model's vocabulary: every ValueTree node type and property name
//  used in a Dish Soap project, in one place.
//
//  A juce::Identifier is an interned string — comparisons are pointer-fast, and
//  using named constants (instead of raw "strings" scattered around) means a
//  typo becomes a compile error, not a silently-wrong project file.
//
//  Schema (see docs/ARCHITECTURE.md "Project model"):
//    Project { name, masterGainDb }
//      Tracks > Track { id, name, kind }                 kind: audio|midi|bus|return
//        Clips > Clip { id, name, start, length,         musical times in quarter-note beats
//                       contentRef, contentOffset,
//                       gain, fadeIn, fadeOut, fadeCurve }
//      ClipSources > Source { id, type, file }           type: audio|midi
//      ClipTray > TrayClip { name, contentRef }          (arrives Phase 4)
// ─────────────────────────────────────────────────────────────────────────────
namespace dishsoap::ids
{
    #define DISHSOAP_DECLARE_ID(name) inline const juce::Identifier name { #name };

    // Node types
    DISHSOAP_DECLARE_ID (Project)
    DISHSOAP_DECLARE_ID (version)         // project schema version (absent/1 = legacy
                                          // seconds; 2 = beats; 3 = tempo/meter maps;
                                          // 4 = permanent native Master strip)
    DISHSOAP_DECLARE_ID (incrementalBackup) // backup file resolves media from its parent project folder
    DISHSOAP_DECLARE_ID (backupProjectFile) // original filename used when restoring a backup
    DISHSOAP_DECLARE_ID (namedVersion)      // manual snapshot in <project>/Versions
    DISHSOAP_DECLARE_ID (versionName)       // user-facing label removed after restore
    DISHSOAP_DECLARE_ID (Tracks)
    DISHSOAP_DECLARE_ID (Track)
    DISHSOAP_DECLARE_ID (FreezeState)  // Track > FreezeState: reversible original clips/inserts
    DISHSOAP_DECLARE_ID (Clips)
    DISHSOAP_DECLARE_ID (Clip)
    DISHSOAP_DECLARE_ID (Takes)       // stash of inactive comp takes (parallel to Clips)
    DISHSOAP_DECLARE_ID (takeGroup)   // links a clip's alternative takes
    DISHSOAP_DECLARE_ID (compSegment) // active clip is one region of a quick-swipe comp
    DISHSOAP_DECLARE_ID (ClipSources)
    DISHSOAP_DECLARE_ID (Source)
    DISHSOAP_DECLARE_ID (WarpMarkers)  // Source > WarpMarkers > WarpMarker
    DISHSOAP_DECLARE_ID (WarpMarker)
    DISHSOAP_DECLARE_ID (VocalAnalysis) // Source-level derived monophonic analysis cache
    DISHSOAP_DECLARE_ID (VocalPitchEdits) // Clip-local non-destructive vocal corrections
    DISHSOAP_DECLARE_ID (VocalNoteAnalysis)
    DISHSOAP_DECLARE_ID (VocalNoteEdit)
    DISHSOAP_DECLARE_ID (VocalUnpitched)
    DISHSOAP_DECLARE_ID (VocalNoteStructure) // clip-local split/join region map
    DISHSOAP_DECLARE_ID (VocalNoteRegion)

    // Shared properties
    DISHSOAP_DECLARE_ID (id)
    DISHSOAP_DECLARE_ID (name)

    // Project
    DISHSOAP_DECLARE_ID (loopRegionOn)    // the ruler's loop region, written at save (seconds)
    DISHSOAP_DECLARE_ID (loopRegionStart)
    DISHSOAP_DECLARE_ID (loopRegionEnd)
    DISHSOAP_DECLARE_ID (masterGainDb)
    DISHSOAP_DECLARE_ID (title)           // delivery metadata; distinct from project filename/name
    DISHSOAP_DECLARE_ID (artist)
    DISHSOAP_DECLARE_ID (isrc)            // normalized 12-character recording code
    DISHSOAP_DECLARE_ID (fillMode)        // performance fill switch for conditional MIDI notes
    DISHSOAP_DECLARE_ID (panLaw)          // project-wide pan law (dsp::PanLaw); absent = -3 dB constant power
    DISHSOAP_DECLARE_ID (Master)        // master bus node: holds a Plugins insert chain

    // Fixed native Master strip. These nodes are separate from Plugins: they
    // are permanent Master modules, cannot be reordered/removed, and default
    // bypassed so old and new projects remain bit-identical until enabled.
    // Older files may still contain inert NativeStrip children on tracks.
    DISHSOAP_DECLARE_ID (NativeStrip)
    DISHSOAP_DECLARE_ID (NativeEq)
    DISHSOAP_DECLARE_ID (NativeCompressor)
    DISHSOAP_DECLARE_ID (NativeLimiter)
    DISHSOAP_DECLARE_ID (NativeEqBand)
    DISHSOAP_DECLARE_ID (frequencyHz)
    DISHSOAP_DECLARE_ID (q)
    DISHSOAP_DECLARE_ID (filterType)
    DISHSOAP_DECLARE_ID (nativeHpHz)
    DISHSOAP_DECLARE_ID (nativeLpHz)
    DISHSOAP_DECLARE_ID (outputDb)
    DISHSOAP_DECLARE_ID (thresholdDb)
    DISHSOAP_DECLARE_ID (ratio)
    DISHSOAP_DECLARE_ID (kneeDb)
    DISHSOAP_DECLARE_ID (makeupDb)
    DISHSOAP_DECLARE_ID (ceilingDb)
    DISHSOAP_DECLARE_ID (inputGainDb)

    // Track
    DISHSOAP_DECLARE_ID (kind)            // "audio" | "midi" | "bus" | "return"
    DISHSOAP_DECLARE_ID (colour)          // optional per-track ARGB int; absent = auto-by-index
    DISHSOAP_DECLARE_ID (gainDb)          // fader, decibels (0 = unity)
    DISHSOAP_DECLARE_ID (trackDelayMs)    // signed playback offset, -200..+200 ms; absent = 0
    DISHSOAP_DECLARE_ID (pan)             // -1 (hard left) … 0 … +1 (hard right)
    DISHSOAP_DECLARE_ID (panLeft)         // dual-pan: left input position; absent = hard left
    DISHSOAP_DECLARE_ID (panRight)        // dual-pan: right input position; absent = hard right
    DISHSOAP_DECLARE_ID (mute)
    DISHSOAP_DECLARE_ID (solo)
    DISHSOAP_DECLARE_ID (soloSafe)        // stays audible while OTHER tracks are soloed
    DISHSOAP_DECLARE_ID (output)          // track id this one feeds; "" = master
    DISHSOAP_DECLARE_ID (armed)           // record-armed (audio tracks)
    DISHSOAP_DECLARE_ID (inputChannel)    // audio record input: zero-based first device channel
    DISHSOAP_DECLARE_ID (inputChannels)   // audio record input width: 1 (mono) or 2 (stereo)
    DISHSOAP_DECLARE_ID (recordSource)    // audio record source: absent=device, "master", or bus track id
    DISHSOAP_DECLARE_ID (pluginRef)       // mixer source: hosted instrument Plugin node id
    DISHSOAP_DECLARE_ID (pluginBus)       // mixer source: zero-based auxiliary output bus index
    DISHSOAP_DECLARE_ID (height)          // optional arrangement lane height in px; absent = default
    DISHSOAP_DECLARE_ID (trimDb)          // input stage: gain before the insert chain (0 = unity)
    DISHSOAP_DECLARE_ID (polarity)        // input stage: invert polarity (phase flip)
    DISHSOAP_DECLARE_ID (hpHz)            // input stage: high-pass cutoff in Hz; absent/0 = off
    DISHSOAP_DECLARE_ID (panMode)         // "balance" (default), "stereo", or "dual"
    DISHSOAP_DECLARE_ID (vcaRef)          // id of the VCA track controlling this one; "" = none
    DISHSOAP_DECLARE_ID (folderRef)       // visual-only parent folder; never changes audio routing
    DISHSOAP_DECLARE_ID (autoMode)        // "off"|"read"|"touch"|"latch"|"write"|"trim"; absent = read
    DISHSOAP_DECLARE_ID (pfl)             // pre-fade listen (checks the source, not the balance)
    DISHSOAP_DECLARE_ID (midiOutDevice)      // external hardware MIDI output identifier; absent = none
    DISHSOAP_DECLARE_ID (midiOutChannel)     // 0 = keep note channel, 1..16 = force channel
    DISHSOAP_DECLARE_ID (hwInsertOn)         // hardware audio insert enabled (bool)
    DISHSOAP_DECLARE_ID (hwInsertOutChannel) // zero-based physical first send output channel (-1 = none)
    DISHSOAP_DECLARE_ID (hwInsertInChannel)  // zero-based physical first return input channel (-1 = none)
    DISHSOAP_DECLARE_ID (hwInsertChannels)   // 1 = mono, 2 = stereo (default 2)
    DISHSOAP_DECLARE_ID (hwInsertSendDb)     // hardware send trim in dB (-24..+12)
    DISHSOAP_DECLARE_ID (hwInsertReturnDb)   // hardware return trim in dB (-24..+12)
    DISHSOAP_DECLARE_ID (hwInsertMix)        // hardware wet/dry mix (0..1, default 1)
    DISHSOAP_DECLARE_ID (hwInsertLatency)    // round-trip hardware compensation latency in samples

    // Phase-locked multi-track edit & comp groups: Project > EditGroups > EditGroup
    DISHSOAP_DECLARE_ID (EditGroups)
    DISHSOAP_DECLARE_ID (EditGroup)
    DISHSOAP_DECLARE_ID (editGroupRef)       // Track property: id of EditGroup; absent = ungrouped
    DISHSOAP_DECLARE_ID (phaseLock)          // EditGroup: bool (default true) - sample-accurate alignment
    DISHSOAP_DECLARE_ID (linkEdit)           // EditGroup: bool (default true) - split/trim/move/delete/warp
    DISHSOAP_DECLARE_ID (linkComp)           // EditGroup: bool (default true) - quick-swipe comping & takes

    // Sends:  Track > Sends > Send
    DISHSOAP_DECLARE_ID (Sends)
    DISHSOAP_DECLARE_ID (Send)
    DISHSOAP_DECLARE_ID (dest)            // id of the receiving (return/bus) track
    DISHSOAP_DECLARE_ID (level)           // decibels
    DISHSOAP_DECLARE_ID (prePost)         // "pre" | "post" (fader)
    DISHSOAP_DECLARE_ID (on)

    // Automation:  Track > Automation > Lane > Point
    DISHSOAP_DECLARE_ID (Automation)
    DISHSOAP_DECLARE_ID (Lane)
    DISHSOAP_DECLARE_ID (paramRef)        // gain/pan, pl_<node>_<idx>, or native_<module>:<id>;
                                         // "trim_" prefix = additive layer
    DISHSOAP_DECLARE_ID (Point)
    DISHSOAP_DECLARE_ID (time)            // absolute quarter-note beat (or source beat for controllers)
    DISHSOAP_DECLARE_ID (value)           // param units (dB for gainDb, -1..1 for pan)
    DISHSOAP_DECLARE_ID (baseValue)       // static plugin value captured by an additive trim lane
    DISHSOAP_DECLARE_ID (curve)           // segment bend toward the next point (-1..1, 0=linear)

    // MIDI controllers:  Source > Controllers > Lane{paramRef} > Point{time,value}
    //   paramRef = "ccN" (N 0..127) | "pitchbend" | "chanpress" | "keypressM".
    //   Reuses Lane / Point / paramRef / time / value; value is normalised 0..1
    //   (0.5 = pitch-bend centre). Point time is beats, like automation.
    DISHSOAP_DECLARE_ID (Controllers)

    // MPE: configuration belongs to the MIDI track; expression belongs to the
    // note, because a member channel is only a temporary playback allocation.
    // NoteExpressions reuses Lane/Point with paramRef = pitch|pressure|timbre;
    // point time is an offset in quarter notes from the note start.
    DISHSOAP_DECLARE_ID (NoteExpressions)
    DISHSOAP_DECLARE_ID (mpeEnabled)
    DISHSOAP_DECLARE_ID (mpeZone)         // "lower" (master ch 1) | "upper" (master ch 16)
    DISHSOAP_DECLARE_ID (mpeMembers)      // 1..15 member channels
    DISHSOAP_DECLARE_ID (mpePitchRange)   // per-note pitch-bend range, semitones

    // Modulation (the mod matrix):  Track > Modulators > Modulator > Target
    //   Modulator = one LFO/envelope/follower/step/macro source; its Targets
    //   each route it to a parameter.
    //   shape    = "sine"|"triangle"|"saw"|"square"|"random"
    //   sync     = true → rate in beats (tempo-locked); false → rate in Hz
    //   rateBeats/rateHz = the period in the active unit
    //   phase    = start phase 0..1
    //   bipolar  = true → swings ±depth around the base; false → only adds
    //   Target { paramRef, depth, curve }  — paramRef matches automation;
    //   curve = linear|easeIn|easeOut|sCurve
    //     ("gainDb" | "pan" | "pl_<nodeId>_<idx>" | "native_<module>:<id>");
    //     depth is the peak deviation
    //     in normalized units (engine scales per param).
    DISHSOAP_DECLARE_ID (Modulators)
    DISHSOAP_DECLARE_ID (Modulator)
    DISHSOAP_DECLARE_ID (Target)
    DISHSOAP_DECLARE_ID (sourceType)      // lfo|envelope|follower|step|macro
    DISHSOAP_DECLARE_ID (shape)
    DISHSOAP_DECLARE_ID (sync)
    DISHSOAP_DECLARE_ID (rateBeats)
    DISHSOAP_DECLARE_ID (rateHz)
    DISHSOAP_DECLARE_ID (phase)
    DISHSOAP_DECLARE_ID (bipolar)
    DISHSOAP_DECLARE_ID (depth)           // mod target: peak deviation, normalized
    DISHSOAP_DECLARE_ID (attackMs)        // envelope/follower rise time
    DISHSOAP_DECLARE_ID (releaseMs)       // envelope/follower fall time
    DISHSOAP_DECLARE_ID (sensitivity)     // follower input gain, dB
    DISHSOAP_DECLARE_ID (macroValue)      // macro source position, 0..1
    DISHSOAP_DECLARE_ID (stepValues)      // eight normalized CSV values

    // Persistent live-controller mappings: Project > MidiMappings > MidiMapping.
    // controllerRef = ccN|pitchbend|chanpress|keypressN|noteN; channel 0 means any.
    // targetType = macro|plugin|command; targetId is the stable node/command id.
    DISHSOAP_DECLARE_ID (MidiMappings)
    DISHSOAP_DECLARE_ID (MidiMapping)
    DISHSOAP_DECLARE_ID (controllerRef)
    DISHSOAP_DECLARE_ID (targetType)
    DISHSOAP_DECLARE_ID (targetId)
    DISHSOAP_DECLARE_ID (targetParam)
    DISHSOAP_DECLARE_ID (sourceDevice)    // stable MIDI input identifier; empty = any
    DISHSOAP_DECLARE_ID (minValue)
    DISHSOAP_DECLARE_ID (maxValue)

    // Clip — musical times are quarter-note beats; gain is linear (1.0 = unity)
    DISHSOAP_DECLARE_ID (start)
    DISHSOAP_DECLARE_ID (length)
    DISHSOAP_DECLARE_ID (contentRef)      // id of the Source this clip plays
    DISHSOAP_DECLARE_ID (contentOffset)   // seconds into the Source where playback starts
    DISHSOAP_DECLARE_ID (gain)
    DISHSOAP_DECLARE_ID (fadeIn)
    DISHSOAP_DECLARE_ID (fadeOut)
    DISHSOAP_DECLARE_ID (fadeCurve)
    DISHSOAP_DECLARE_ID (autoFadeIn)      // true = fadeIn was set by auto-crossfade
    DISHSOAP_DECLARE_ID (autoFadeOut)     //  (cleared again when the overlap goes)
    DISHSOAP_DECLARE_ID (loopLength)      // clips: seconds of content to repeat; absent/0 = play once
    DISHSOAP_DECLARE_ID (followTempo)     // audio clips: time-stretch to follow BPM
                                          //  (default true; absent = true. MIDI always follows)
    DISHSOAP_DECLARE_ID (originalBpm)     // audio clips: the tempo the samples sit at
    DISHSOAP_DECLARE_ID (stretchRatio)    // audio clips: manual time-stretch (1.0 = none),
                                          //  multiplies on top of any tempo follow
    DISHSOAP_DECLARE_ID (stretchMode)     // 0=poly(default), 1=beats, 2=texture, 3=tape
    DISHSOAP_DECLARE_ID (analysisFingerprint) // decoded-audio content fingerprint
    DISHSOAP_DECLARE_ID (analysisVersion) // vocal analyser/cache protocol
    DISHSOAP_DECLARE_ID (analysisSampleRate)
    DISHSOAP_DECLARE_ID (analysisSuitability)
    DISHSOAP_DECLARE_ID (analysisSuitabilityIssues)
    DISHSOAP_DECLARE_ID (analysisSuitabilityConfidence)
    DISHSOAP_DECLARE_ID (analysisVoicedActiveRatio)
    DISHSOAP_DECLARE_ID (analysisAmbiguousFrameRatio)
    DISHSOAP_DECLARE_ID (analysisDiscontinuityRate)
    DISHSOAP_DECLARE_ID (analysisOctaveCorrectionRate)
    DISHSOAP_DECLARE_ID (analysisRobustPitchRange)
    DISHSOAP_DECLARE_ID (analysisOctaveCorrectedFrames)
    DISHSOAP_DECLARE_ID (noteId)
    DISHSOAP_DECLARE_ID (centerMidi)
    DISHSOAP_DECLARE_ID (confidence)
    DISHSOAP_DECLARE_ID (pitchCurve)      // compact base64 time/pitch/clarity cache
    DISHSOAP_DECLARE_ID (spanKind)        // vocal unpitched frame kind
    DISHSOAP_DECLARE_ID (useTarget)
    DISHSOAP_DECLARE_ID (targetMidi)
    DISHSOAP_DECLARE_ID (pitchCenter)
    DISHSOAP_DECLARE_ID (pitchDrift)
    DISHSOAP_DECLARE_ID (pitchModulation)
    DISHSOAP_DECLARE_ID (formantShift)
    DISHSOAP_DECLARE_ID (noteGainDb)
    DISHSOAP_DECLARE_ID (timingOffset)
    DISHSOAP_DECLARE_ID (timingScale)
    DISHSOAP_DECLARE_ID (transitionAmount)
    DISHSOAP_DECLARE_ID (structureVersion)

    // Source-level elastic grid. A marker says that a transient at sourceTime
    // belongs to warpBeat on the source's musical ruler. warpBpm supplies the
    // unmarked/default ruler and makes the map stable across cloned clips.
    DISHSOAP_DECLARE_ID (sourceTime)
    DISHSOAP_DECLARE_ID (warpBeat)
    DISHSOAP_DECLARE_ID (warpBpm)

    // Clip tray (LEGACY):  Project > ClipTray > TrayClip — the old passive
    // "Clip Dump" shelf. Kept in the schema so old projects still parse; on
    // load its entries migrate into the ClipLauncher and the node is removed.
    DISHSOAP_DECLARE_ID (ClipTray)
    DISHSOAP_DECLARE_ID (TrayClip)
    DISHSOAP_DECLARE_ID (category)        // legacy bin grouping (dropped on migration)

    // Clip launcher:  Project > ClipLauncher > LauncherSlot — a playable grid
    // of reusable clips (track columns × scene rows). A slot references a
    // Source (reference-counted like any clip) plus its cell coordinates; the
    // engine plays slots as looping, launch-quantized voices.
    DISHSOAP_DECLARE_ID (ClipLauncher)
    DISHSOAP_DECLARE_ID (LauncherSlot)    // { id, trackRef, sceneIndex, contentRef, name }
    DISHSOAP_DECLARE_ID (trackRef)        // id of the track column this slot belongs to
    DISHSOAP_DECLARE_ID (sceneIndex)      // 0-based scene row
    DISHSOAP_DECLARE_ID (followAction)    // LauncherFollowAction integer; absent = none
    DISHSOAP_DECLARE_ID (followLoops)     // completed clip loops before attempting the action
    DISHSOAP_DECLARE_ID (followChance)    // 0..1 deterministic chance per action attempt
    DISHSOAP_DECLARE_ID (followTarget)    // target action: 0-based scene row

    // Source
    DISHSOAP_DECLARE_ID (type)            // "audio" | "midi"
    DISHSOAP_DECLARE_ID (file)            // audio: path to the media file

    // MIDI content:  Source > Notes > Note
    // Note times are quarter-note beats relative to the Source start (same
    // musical unit as clips). The tempo map projects them to timeline seconds.
    DISHSOAP_DECLARE_ID (Notes)
    DISHSOAP_DECLARE_ID (Note)
    DISHSOAP_DECLARE_ID (note)            // MIDI note number 0..127
    DISHSOAP_DECLARE_ID (velocity)        // 0..1
    DISHSOAP_DECLARE_ID (channel)         // note: MIDI channel 1..16; absent = 1
    DISHSOAP_DECLARE_ID (scoreVoice)      // note: score-only voice override 0..3; absent = auto
    DISHSOAP_DECLARE_ID (scoreStaff)      // note: 0 treble, 1 bass; absent = automatic clef
    DISHSOAP_DECLARE_ID (scoreBeamGroup)  // note: positive manual beam-group id; absent = automatic
    DISHSOAP_DECLARE_ID (scoreTuplets)    // note: comma-separated group:number:in-time-of memberships
    DISHSOAP_DECLARE_ID (scoreSlurs)      // note: comma-separated positive phrase/slur group ids
    DISHSOAP_DECLARE_ID (scoreText)       // note-attached lyric or expression text
    DISHSOAP_DECLARE_ID (scoreTextPlacement) // "above" expression or "below" lyric
    DISHSOAP_DECLARE_ID (scoreArticulation) // note: staccato|tenuto|accent|marcato; absent = none
    DISHSOAP_DECLARE_ID (scoreDynamic)    // note: pp|p|mp|mf|f|ff; absent = velocity-derived
    DISHSOAP_DECLARE_ID (probability)     // note: 0..1 chance of sounding; absent = 1 (always)
    DISHSOAP_DECLARE_ID (ratchet)         // note: retrigger count within its length; absent/1 = once
    DISHSOAP_DECLARE_ID (condition)       // note: always|fill|notFill|oneIn|previous|notPrevious
    DISHSOAP_DECLARE_ID (conditionCycle)  // oneIn: fires on the first pass of each 2..8-pass cycle
    // Drum variations: variation A is the Source's normal Notes child. Extra
    // variations live here, while each Clip owns its chain order independently.
    DISHSOAP_DECLARE_ID (DrumPatterns)    // Source > DrumPatterns > DrumPattern > Notes
    DISHSOAP_DECLARE_ID (DrumPattern)
    DISHSOAP_DECLARE_ID (patternChain)    // clip: comma-separated zero-based variation indices
    DISHSOAP_DECLARE_ID (patternEdit)     // clip: variation currently shown in the drum editor

    // Project
    DISHSOAP_DECLARE_ID (bpm)
    DISHSOAP_DECLARE_ID (timeSigNum)      // beats per bar (default 4)
    DISHSOAP_DECLARE_ID (timeSigDen)      // beat unit: 4 = quarter (default 4)
    DISHSOAP_DECLARE_ID (TempoMap)        // TempoMap > TempoPoint { time,bpm,curve }
    DISHSOAP_DECLARE_ID (TempoPoint)      // time is an absolute quarter-note beat
    DISHSOAP_DECLARE_ID (TimeSignatures)  // TimeSignatures > TimeSignature { time,num,den }
    DISHSOAP_DECLARE_ID (TimeSignature)
    DISHSOAP_DECLARE_ID (num)
    DISHSOAP_DECLARE_ID (den)
    DISHSOAP_DECLARE_ID (KeySignatures)   // KeySignatures > KeySignature { time,root,mode }
    DISHSOAP_DECLARE_ID (KeySignature)
    DISHSOAP_DECLARE_ID (mode)            // 0 none, 1 major, 2 minor, then modal scale indices
    DISHSOAP_DECLARE_ID (Markers)         // arrangement markers/locators
    DISHSOAP_DECLARE_ID (Marker)          // { id, name, time, length?, colour? }
                                          //  length absent/0 = a point marker;
                                          //  > 0 = a SECTION (a named song block)
    DISHSOAP_DECLARE_ID (Chords)          // project harmony lane
    DISHSOAP_DECLARE_ID (Chord)           // { id,time,length,root,quality,inversion,name? }
    DISHSOAP_DECLARE_ID (root)            // pitch class 0=C .. 11=B
    DISHSOAP_DECLARE_ID (quality)         // major|minor|7|maj7|min7|dim|aug|sus2|sus4|power
    DISHSOAP_DECLARE_ID (inversion)       // zero=root position; 1..3 rotate the bass tone
    DISHSOAP_DECLARE_ID (Grooves)         // project library of reusable quantize feels
    DISHSOAP_DECLARE_ID (Groove)          // { id,name,stepBeats,cycle } > GrooveOffset
    DISHSOAP_DECLARE_ID (GrooveOffset)    // one normalized timing offset in slot order
    DISHSOAP_DECLARE_ID (stepBeats)       // groove grid unit in quarter-note beats
    DISHSOAP_DECLARE_ID (cycle)           // number of grid slots before the groove repeats

    // MIDI editor presentation (view only — never touches the Source):
    //   Track { editorMode: "piano"|"score"|"drum" } + Track > DrumMap > Pad {note,name}
    DISHSOAP_DECLARE_ID (editorMode)
    DISHSOAP_DECLARE_ID (DrumMap)
    DISHSOAP_DECLARE_ID (chokeGroup)      // pad: non-zero = pads sharing it cut each other
    DISHSOAP_DECLARE_ID (Pad)

    // Plugin insert chain:  Track > Plugins > Plugin
    //   desc  = the juce::PluginDescription as XML (identity + format)
    //   blob  = base64 of getStateInformation, captured on project save
    //   slot  = "midifx" | "instrument" | "audiofx" — staged hosting; the engine
    //           runs MIDI through midifx → instrument → audiofx (see pluginslot)
    DISHSOAP_DECLARE_ID (Plugins)
    DISHSOAP_DECLARE_ID (Plugin)
    DISHSOAP_DECLARE_ID (desc)
    DISHSOAP_DECLARE_ID (slot)
    DISHSOAP_DECLARE_ID (enabled)
    DISHSOAP_DECLARE_ID (blob)
    DISHSOAP_DECLARE_ID (sidechain)       // external key source track id; absent/"" = internal detector

    #undef DISHSOAP_DECLARE_ID
}
