# Dish Soap guide for agents

This guide is for AI agents working in Dish Soap through its MCP tools: how the
app is organised, how to build and mix a song with the tools, and what every
bundled plug-in sounds like and how to use it. The `get_guide` tool serves any
section by name, and `get_plugin_info` includes a bundled plug-in's entry.
People can read it too, at `docs/AGENT_GUIDE.md` in the source.

## Start here

- **Look before you edit.** `get_project_summary` gives the tempo, meter, key,
  markers, every track with its clips and plug-ins, and the ids the other tools
  take. `get_track_details` shows one track in depth, including every note.
- **Beats are quarter notes from the start of the song, counting from 0.** Bar 1
  starts at beat 0; in 4/4, bar 9 starts at beat 32. Note positions inside a
  clip are beats from the clip's start.
- **One call is one undo step** named "Agent: ...". The user can undo it like
  their own edits; you can `undo` and `redo` only your own steps. A call that
  changes nothing says `changed: false` and adds no step.
- **Choose sounds with this guide.** Each bundled plug-in has an entry below
  that says what it sounds like and how to play it. `list_installed_plugins`
  also shows third-party plug-ins the user has; `get_plugin_info` lists any
  plug-in's parameters and programs.
- **Levels vary a lot between instruments and programs.** Measure with
  `analyze_mix` (per track and the mix) and trim before you balance.
- **Some steps are the user's.** Saving, exporting and importing audio happen
  only when they confirm them (`request_save`, `request_export`,
  `request_import_audio`). You cannot load sample files, impulse responses or
  presets from disk, route a sidechain, or record audio.
- **Edits wait while the user is busy.** A dialog, a menu, a file chooser or a
  window such as Settings or Export makes edits refuse with the reason. Ask the
  user to close it, then try again.
- **Tell the user what you did.** They hear the result, you do not; describe the
  parts you wrote and ask them to listen (`set_transport` can loop a section and
  start playback).

## Helping someone who is new to this

Many people asking for help do not know mixing or production terms. Work so
they stay in control and learn as they go:

- **Ask what they want in their own words** before big changes: the feel, a
  genre or a song it should sound like, which part bothers them. Offer simple
  choices ("a subtle room or a big hall?") rather than parameter questions.
- **Explain each change in one plain sentence** as you make it: what you did,
  to which track, and what they should hear ("I added a little reverb to the
  vocal so it sounds less dry"). Define a term the first time you use it.
- **Make small steps and check.** A few changes, then a measurement or a listen,
  then the next. Never delete or replace their tracks, clips or plug-ins
  without asking.
- **Remind them nothing is permanent.** Every change you make is an undo step
  ("Agent: ..." in Edit > Undo, or Ctrl+Z), and you can undo your own steps.
- **Ask before playing.** Playback comes out of their speakers.
- **Hand over the steps that are theirs**: saving, exporting, importing audio,
  loading samples, and routing a sidechain. Say exactly where to click.

## Recipes for common requests

Each recipe uses tool calls with exact names. Track and plug-in ids come from
`get_project_summary`. Adjust amounts to the material, then measure.

### Add reverb to a track

1. If the project has no reverb return yet: `create_track` with `kind: "return"`
   and `name: "Reverb"`, then `add_plugin` (`track: "Reverb"`,
   `plugin: "Dish Soap Reverb"`).
2. `set_plugin_program` to suit the material: "Vocal Plate" for vocals,
   "Plate" for snare and leads, "Room" or "Drum Room" for drums and a natural
   feel, "Hall" for pads, strings and ballads, "Cathedral" for huge ambient
   space.
3. On a return the effect must be fully wet: `set_plugin_parameter` `Mix` with
   `value: 1`. Cut its low end so it doesn't muddy the mix: `Low Cut` with
   `displayValue: "200"`.
4. `set_send` from the track to "Reverb": `levelDb: -12` is noticeable, -18
   subtle, -8 obvious. Several tracks can share the same return.
5. Only one track and no return wanted? Insert Dish Soap Reverb on that track
   instead and set `Mix` to about 0.2-0.3.

### Add an echo or delay

Make an "Echo" return the same way with Dish Soap Ping-Pong ("Dotted Wide" for
a spacious bouncing echo, "Eighths" for rhythmic repeats, "Dub Tape" for a dark
fading echo) or Dish Soap Delay ("Slapback" for a short rockabilly double,
"Quarter" or "Dotted Eighth" for repeats in time). `Mix` to 1 on the return,
then `set_send` at about -14 dB. For an echo only on the last word of a phrase
("throw"), keep the send low and raise it with `set_automation` (`control:
"send"`, `sendTo: "Echo"`) for that beat.

### Mix my song

1. **Take stock.** `get_project_summary`: what each track is (drums, bass,
   vocal, lead, pad) and what is already on it. Ask what they like and dislike
   about the current sound.
2. **Gain stage.** `analyze_mix` with every track in `tracks`. Bring tracks
   that are far louder than the rest down with `set_track_mix` `gainDb` (or the
   instrument's output parameter) so the mix has room before the master.
3. **Balance and pan.** Kick, snare, bass and lead or vocal in the centre;
   spread hats, guitars, keys and backing parts with `pan` (about -0.4 to 0.4).
4. **Clean up the low end.** On tracks that are not bass or kick, add Dish Soap
   EQ and set `HP Freq` (about 80-150 Hz) to remove rumble. If `analyze_mix`
   shows the 125-250 Hz bands far above the rest, cut 2-4 dB around 250 Hz on
   pads and guitars (`Low Mid Frequency` / `Low Mid Gain`).
5. **Control dynamics.** Dish Soap Compressor: "Vocal" on vocals, "Bass
   Control" on bass, "Drum Punch" on drums or a drum bus, "Gentle Glue" on a
   bus. Set `Makeup` so the track is about as loud as before.
6. **Add space** with shared reverb and echo returns (recipes above).
7. **Finish on the master.** `set_plugin_enabled` `master:limiter` on, its
   `Ceiling` to -1 dB, then raise its `Gain` until `analyze_mix` on the whole
   song reads about -14 LUFS integrated with a true peak of -1 dBTP or lower.
   Optionally enable `master:compressor` with gentle settings (`Ratio` 1.5-2,
   `Threshold` so it reduces 1-2 dB).
8. **Report** what you changed, track by track, and ask them to listen.

### Make it louder

Raise the master limiter's `Gain` in 1 dB steps and re-measure. Stop around -14
to -10 LUFS integrated; past that it starts to sound squashed. Keep `Ceiling`
at -1 dB. If one track jumps out when everything gets louder, compress that
track rather than pushing the master harder.

### It sounds muddy, harsh or dull

Run `analyze_mix` and read the octave bands' `relativeDb`. Mud: too much at
125-500 Hz; high-pass and cut there on pads, guitars and keys (Dish Soap EQ
program "Mud Cut" is a starting point). Harsh: too much at 2-4 kHz; cut a few
dB there on the loudest bright track, or add Dish Soap De-esser to vocals.
Dull: little above 4 kHz; a gentle `High Gain` shelf (EQ programs "Air + Body"
or "Bright") on the lead or the master.

### Make the drums punchier

Dish Soap Transient on the drum track or bus (more attack), or Dish Soap
Compressor "Drum Punch". EQ programs "Kick Punch" and "Snare Crack" on separate
kick and snare tracks. Route drums to a bus (`create_track` `kind: "bus"`, then
`set_track_output` for each drum track) to process them together.

### Make the bass pump with the kick

Put Dish Soap Duck on the bass or pad and load "Four On The Floor" or "Gentle
Pump": it ducks in time with the song, no sidechain needed. For ducking that
follows the actual kick, load "Kick Sidechain" and ask the user to set the
Duck's sidechain input to the drum track in the app.

### Build-ups, drops and fades

- **Filter sweep:** Dish Soap Filter Lab on the part or a bus, then automate
  its cutoff over the build with `set_automation` (`pluginId`, `parameterName`).
- **Drop-out:** mute parts for a bar with `set_automation` `control: "mute"`,
  or leave a gap in the clips.
- **Fade out:** `set_automation` on `track: "master"`, `control: "gain"`, with a
  point at 0 dB where the fade starts and one at -60 where it ends.

### Start a song in a genre

Typical starting tempos: hip-hop and lo-fi 70-95 BPM; trap 130-160 (half-time
feel); pop 95-125; house 120-128; techno 125-135; drum and bass 165-175; rock
100-140; dark pop and industrial 90-115; ambient free-flowing (60-90). Pick a
key, set markers for the sections, then follow "Building a song" below and
choose instruments from the entries whose "Good for" lists the genre.

## How a project is organised

- **Tracks.** `create_midi_track` or `create_track` makes MIDI, audio, bus and
  return tracks. MIDI tracks hold MIDI clips and play an instrument; audio
  tracks hold audio clips (the user imports them, or you ask with
  `request_import_audio`). A **bus** sums tracks routed into it
  (`set_track_output`); a **return** receives **sends** (`set_send`) and is where
  shared reverb and delay go. Everything ends at the **master**.
- **The device chain** of a track runs in this order: MIDI effects, then the
  instrument (one per MIDI track), then audio effects. `add_plugin` puts a
  plug-in in the right slot by itself (`slot` overrides it; `replaceInstrument`
  swaps the instrument). `get_project_summary` lists them in that order.
- **The master strip** has a built-in EQ, compressor and limiter (ids
  `master:eq`, `master:compressor`, `master:limiter`), off until enabled with
  `set_plugin_enabled`; they take parameters like any plug-in. Further master
  inserts go after them.
- **Plug-in settings.** `set_plugin_program` loads a factory program by name or
  index (this resets the plug-in's other settings). `set_plugin_parameter` sets
  one parameter by name or index, with `value` (0-1, normalised) or
  `displayValue` (the text the plug-in shows, such as "-6 dB", "1/8D" or a
  choice name). Choices are refused if they are not in the list
  `get_plugin_info` gives.
- **Clips.** `add_midi_clip` writes a clip with its notes in one step;
  `duplicate_clip` repeats it (`linked: true` makes copies that change with the
  original); `move_clip`, `set_clip` (name, gain, mute, length), `edit_midi_notes`
  (remove, transpose, quantise, scale velocities, add) and `delete_clip` do the
  rest.
- **Timeline.** `set_tempo` (with `atBeat` and `rampToNext` for changes and
  ramps), `set_time_signature` (at a bar), `set_key_signature`, and `add_marker`
  (with `lengthBeats` it becomes a section the user can click to loop).
- **Automation.** `set_automation` writes points for a track's gain, pan, mute,
  a send, or any plug-in parameter (`pluginId` with `parameterName`), in beats,
  with `value` or `displayValue` and optional curves. Use it for filter sweeps,
  builds, fades and drops. A plug-in parameter that is automated follows its
  lane; `set_plugin_parameter` warns you when it is.

## Building a song

1. **Set the frame.** `set_tempo`, `set_time_signature` and `set_key_signature`
   before writing notes. Add section markers (`add_marker` with `lengthBeats`):
   intro, verse, chorus, and so on.
2. **Create the tracks you need** with clear names: drums, bass, chords or pad,
   lead, plus one or two returns ("Verb", "Echo") for shared effects.
3. **Pick an instrument per track** from the entries below, add it, and load a
   program that matches the part. Read the entry's "Playing it" before writing
   notes: range, velocity and note length matter.
4. **Write one pattern per part per section** with `add_midi_clip`, then
   `duplicate_clip` it across the section. Vary the second half of a section or
   the last bar before a change (a fill, a drop-out, a pickup).
5. **Shape the arrangement.** Not every part plays all the time: thin the
   verses, add parts into the chorus, drop out for a breakdown. Automate filter
   cutoff, send levels or gain for builds and transitions.
6. **Balance and mix** (next sections), then check with `analyze_mix` and ask
   the user to listen. Ask the user to save (`request_save`) when a stage is
   done.

## Writing parts

Notes are MIDI numbers: 60 is middle C, which Dish Soap labels C3.

- **Drums.** The drum instruments have note maps (General MIDI style: 36 kick,
  38 snare, 42 closed hat, 46 open hat, 49 crash; see each entry). Write short
  notes (a 16th or shorter). Velocity is dynamics: vary hats between about 60
  and 100 and accent the beat. Leave space: a kick on every beat (four on the
  floor) suits house and dance; kick on 1 and 3 with snare on 2 and 4 suits rock
  and pop; a half-time feel puts the snare on beat 3. A drum-mode MIDI track
  shows its pads in `get_track_details`.
- **Bass.** Mostly one note at a time, in MIDI notes about 28-52. Lock
  to the kick: same downbeats, short notes for punch, longer for weight. Root
  notes first, then passing notes into chord changes.
- **Chords and pads.** Three or four notes within about an octave, in the
  middle register (about 48-72). Move each voice as little as possible between
  chords. Pads want long, overlapping notes; stabs want short ones. Dish Soap
  Chord can build chords from single notes.
- **Leads and melodies.** One line, mostly in about 60-84. Repeat and vary a
  short motif; leave gaps for the vocal or other lead. Velocity changes tone on
  most instruments.
- **Arpeggios.** Put Dish Soap Arp before an instrument and hold chords; the arp
  plays them as patterns in time with the song.
- **Feel.** Dish Soap Humanize adds small timing and velocity variation. Write
  notes on the grid and let it loosen them, rather than placing them off-grid.
- **Note lengths.** Instruments release when the note ends, so a 1-beat note
  through a long-release pad still rings on. Held-note instruments (Drone
  Machine, pads) need notes as long as the sound you want.
- **Avoid the basic-MIDI sound.** Five quick habits turn robotic MIDI into a
  real production: (1) pick expressive, ready-to-mix instruments (`Electric
  Garden`, `Soap Bubbles`, `Dish Soap Bass`, `Dish Soap Organ`, `Wire Choir`,
  `Cabinet of Things`, `Breath Engine`, `Ghost Choir`, `Dish Soap DrumSynth`)
  rather than leaving `Sampler`/`DrumMachine` on starter tones; (2) **always**
  call `set_plugin_program` to load a fitting preset (`add_plugin` lists them)
  instead of leaving `Init`; (3) pair `Dish Soap Guitar` with `Dish Soap Amp`;
  (4) vary note velocities and add `Dish Soap Humanize` before instruments so
  patterns breathe; (5) route tracks to shared `Dish Soap Reverb` and `Dish Soap
  Ping-Pong` returns and shape tone/punch with `EQ`, `Compressor` and `Tape Machine`.

## Mixing and levels

- **Gain staging first.** Bundled instruments and programs range from about
  -22 dB to -2 dB of output for the same notes. After adding a part, run
  `analyze_mix` with `tracks` set to it and bring loud ones down with the
  plug-in's output parameter (named in its entry) or `set_track_mix` `gainDb`,
  so no single track is far louder than the rest before you balance.
- **Balance by role.** Kick and bass usually anchor the mix; vocal or lead sits
  on top; pads and textures sit under. Pan supporting parts (hats, guitars,
  keys) left and right; keep kick, snare, bass and lead centred.
- **Shared space.** Put reverb and delay on returns at 100% wet (their Mix
  parameter fully wet) and send tracks to them with `set_send` (around -12 to
  -18 dB to start). One reverb and one delay keep a mix coherent. Low-cut the
  returns so they don't muddy the bass.
- **EQ to make room**, not to fix level: cut low end from everything that isn't
  bass or kick, and cut a little where two parts clash.
- **Buses.** Route drums to a bus and compress it gently to glue them.
- **Ducking.** Dish Soap Duck can pump a bass or pad to the beat without a
  sidechain (tempo-synced modes); an external sidechain from the kick must be
  set up by the user in the app.
- **Master.** Leave the master fader at 0 dB and turn on the master strip at the
  end: a gentle EQ, light glue compression and the limiter. For streaming,
  aim around -14 LUFS integrated with a true peak of -1 dBTP or lower.
- **Automate** instead of compromising: ride a part up in the chorus, a send up
  on the last word of a phrase, a filter open over a build.

## Checking your work

- `analyze_mix` renders a range offline and reports integrated and maximum
  short-term loudness (LUFS), true peak and sample peak, an octave-band
  spectrum, and any samples over full scale. Give `tracks` to measure tracks
  one by one (each through its own routing to the master) and `includeMix` for
  the whole mix.
- Read the spectrum's `relativeDb`: a band far above its neighbours (often
  125-250 Hz) means mud; too little above 4 kHz means dull.
- Analysis renders run without sound on the speakers and can take a while for a
  long range. The user can cancel; if you disconnect, the render stops.
- `get_project_summary` after a batch of edits confirms what you built;
  `get_undo_history` shows your steps.
- You cannot hear the result. Tell the user what to listen for and loop the
  section for them: `set_transport` with `loop` and `action: play`.

## Limits and things to know

- **Files.** You cannot read or write files: no loading samples into Sampler,
  Particle Sampler, DrumMachine or Beats, no impulse responses for Convolution,
  no preset files. The user loads those; you can then set parameters.
- **Sidechains.** Routing a sidechain (Duck's external key, Filter Lab's
  sidechain envelope, a compressor key) is done by the user in the app.
- **Clips you cannot make:** audio clips come only from the user
  (`request_import_audio` asks them to pick a file). There is no clip reverse
  or fade tool.
- **Held-note instruments.** Dish Soap Drone Machine sounds only while notes
  (or the sustain pedal) are held unless its `Play` parameter is set to
  Always.
- **Programs replace settings.** Loading a program after you tuned parameters
  discards those changes; load the program first, then adjust.
- **A new plug-in starts on its first program**, the one `get_plugin_info`
  names as current. Load another with `set_plugin_program`.
- **Bypass with `set_plugin_enabled`**, not a parameter called "Bypass": some
  plug-ins have two parameters with that name.
- **Third-party plug-ins** can be inspected once inserted; this guide covers
  only Dish Soap's own.
- **The user's speakers.** Starting playback with `set_transport` plays out
  loud on their system; keep levels sensible and tell them before you start it.

## Bundled plug-ins

Dish Soap ships 59 plug-ins: instruments, MIDI effects that change notes before
an instrument, and audio effects. Each entry below says what it sounds like,
what it is good for, how to play it, its key parameters, programs to start
from, and how loud it is. Parameter and program names are exact; pass them to
`set_plugin_parameter` and `set_plugin_program`. A "default" below is the
parameter's own default; a new instance starts on its first program, which
may set a different value.

## Instruments

Instruments go in a MIDI track's instrument slot and play the notes you write. Synths first, then keys and guitar, acoustic-style and textural instruments, samplers, and drums.

| Plug-in | What it is |
| --- | --- |
| Dish Soap SubSynth | Polyphonic two-oscillator subtractive synth with sub, noise, resonant lowpass, glide and LFOs; good for bass, leads, pads. |
| Dish Soap WaveTable | Polyphonic wavetable synth with morphing tables, unison, filter envelope and LFOs; good for modern bass, leads and pads. |
| Dish Soap Circuit | Circuit-bent two-oscillator synth with sag, jitter, data rot, wave fold, feedback and mystery macros; good for odd leads. |
| Operator Arcade | Six-operator FM synth with free routing, mutation, filter and built-in chorus, delay and reverb; good for FM bells and bass. |
| Soap Bubbles | Four-layer morphing pad synth with slow motion, drift, shimmer and built-in diffuse reverb; good for lush evolving pads. |
| Dish Soap Bass | Monophonic bass synth with sub oscillator, legato glide, filter envelope, growl and pluck; good for basslines. |
| Dish Soap Organ | Tonewheel organ with nine drawbars, percussion, key click, scanner vibrato and rotary speaker; good for jazz, gospel, rock. |
| Dish Soap Drone Machine | Four-engine drone that plays while MIDI notes (or the sustain pedal) are held and fades out after them; notes move its pitch. Set Play to Always for a free-running drone latched at Base Note. |
| Dish Soap Keys | Keys synth with a six-operator FM engine (electric pianos, bells, mallets, basses) and a drawbar tonewheel organ engine. |
| Electric Garden | Modelled electric piano (tine, reed, clav) with amp, tremolo, chorus and room; good for classic EP and clav parts. |
| Dish Soap Guitar | Modelled electric guitar with strum, chug, chord and tuning modes; notes 24-27 are articulation keyswitches, not pitches. |
| Cabinet of Things | Modelled struck and plucked objects (kalimba, marimba, handpan, bell, harp, prepared) played chromatically; for melodies. |
| Wire Choir | String-machine ensemble synth with 16/8/4 foot registers, brass, ensemble chorus and phaser; good for vintage string pads. |
| Breath Engine | Modelled wind instruments (flute, clarinet, sax, brass, hybrid) with breath, reed, growl and vibrato; good for solo lines. |
| Ghost Choir | Formant choir and whisper synth with vowel motion, section size and crypt space; good for eerie vocal pads. |
| Dish Soap Sampler | Multi-zone sampler with filter, LFOs, looping and granular mode; starts with a synthesized starter tone until samples load. |
| Particle Sampler | Granular sampler played by MIDI; starts with a generated source and its editor can record up to 20 s of audio input. |
| Dish Soap DrumSynth | Synthesized 808/909-style drum kit (kick, snare, hats, toms, clap, rim) on the GM note map; no samples; for electronic beats. |
| Dish Soap DrumMachine | 16-pad sample drum machine with choke groups and reverb/delay sends; ships a synthesized starter kit; pads are remappable. |
| Dish Soap Beats | 16-pad groovebox with a step sequencer and factory grooves (runs with host transport, empty by default); MIDI plays pads. |

### Dish Soap SubSynth

**Type:** Instrument for the instrument slot of a MIDI track; polyphonic (8 voices). Stereo (with built-in stereo chorus; mono when `Stereo Chorus` is 0).

**Sound:** A classic analog-style subtractive synth: two detuned oscillators (Saw, Square, Triangle, Sine), a square sub an octave down, noise, optional pre-filter ADAA `Drive`, per-voice `Analog Drift`, and a built-in `Stereo Chorus`, feeding a resonant lowpass with an envelope. Clean and familiar at 0 drive/chorus, or lush, wide and analog-warm with `Drive`, `Analog Drift` and `Stereo Chorus` raised. Best at bass (fat, sub, acid, reese), analog polysynths, warm pads, plucks and leads. "Bass:" programs are dark (cutoff 340-800 Hz), "Lead:" bright (2.2-9 kHz), "Pad:" fade in over 0.4-1 s and out over 0.8-1.8 s. Velocity sets loudness directly (64 is about 6 dB below 127).

**Good for:** house, techno, acid and drum-and-bass basslines, 808 slides, leads, analog polysynths, pads, plucks, synthwave.

**Playing it:** Basses MIDI 28-52, leads 60-84, pad chords 48-72. Sustain pedal works; pitch bend ±2 semitones. Mod wheel, pressure and CC74 act only through Mod slots.

**Key parameters:**
- `Cutoff` (20-18000 Hz) / `Resonance` (0-1) - brightness and peak; 300-800 Hz for bass, resonance 0.6-0.8 for acid.
- `Filter Envelope Amount` (0-1) - envelope sweep, up to 4 octaves; high with low `Filter Sustain` for plucks.
- `Attack` / `Release` (0-4 s) - 0.005 / 0.15 for bass, 0.8 / 1.5 for pads.
- `Detune` (-50 to 50 cents) - 6-12 thickens; 20-30 for reese.
- `Sub Oscillator` (0-1) - adds weight and level; 0.3-0.6.
- `Drive` (0-1) - pre-filter analog saturation; 0.2-0.5 adds warmth and punch.
- `Analog Drift` (0-1) - organic per-voice pitch/filter micro-drift; 0.2-0.4 makes chords sound alive.
- `Stereo Chorus` (0-1) - vintage stereo ensemble chorus; 0.35-0.75 turns pads and polysynths lush and wide (keep 0 for sub bass).
- `Glide` (0-1000 ms) - 80-150 for slides.
- `Modulation 1 Source` / `Modulation 1 Destination` / `Modulation 1 Amount` (four slots) - route LFOs, envelopes, velocity or controllers to pitch, cutoff or level. LFO rates are Hz, not tempo-synced (120 BPM eighths = 4 Hz).

**Programs to start from:** (33 programs)
- "Analog: Warm Poly" - lush analog polysynth with drift, drive and stereo chorus.
- "Analog: Juno Pad" - wide vintage stereo chorus pad.
- "Analog: Brass Swell" - warm expressive analog brass chords.
- "Bass: Analog Punch" - fat driven mono bass with sub weight.
- "Bass: Fat" / "Bass: Acid" / "Bass: Reese" / "Bass: 808 Glide" - classic synth basses.
- "Lead: Silk Mono" / "Lead: Saw Stack" - gliding and stacked leads.
- "Keys: Dream Pluck" / "Synth: Pluck" - wide stereo and snappy plucks.
- "Pad: Warm" / "Pad: Dark Motion" - soft and LFO-swept pads.

**Level:** `Level` (linear, default 0.083, about -22 dB). Programs set 0.30-0.55, 11-16 dB hotter; basses loudest, pads quietest. A program change resets `Level`, so choose the program, check with analyze_mix, then trim `Level` (half = -6 dB).

**Watch out for:** Any `Glide` above 0 slides every note from the last note played, even after gaps and inside chords; keep glide programs on single-note lines.

### Dish Soap WaveTable

**Type:** Instrument for the instrument slot of a MIDI track; polyphonic (8 voices, no mono mode). Stereo.

**Sound:** A modern digital synth: each voice scans a wavetable whose `Position` morphs the tone, stacks up to 7 detuned unison copies across the stereo field, then a multimode filter with its own envelope. Programs take their character from the `Table`: Basic (sine to triangle to saw to square), Harmonics (organ-like, brighter as Position rises), Vocal (vowel formants, talking), Digital (harsh, gritty) and Bell (sparse, metallic, glassy). Wider and more animated than SubSynth; best for supersaw and vocal leads, plucks and arps, glassy or evolving pads, wobble and reese basses, and digital bells. Velocity sets loudness directly.

**Good for:** trance and EDM, synth-pop, ambient, dubstep, drum and bass, arpeggios.

**Playing it:** Leads and plucks MIDI 55-84, pad chords 48-72, basses 28-52. All programs are polyphonic (even "Lead: Modern Mono"): write one note at a time for mono lines; `Glide` is only predictable on single-note lines. Sustain pedal works; pitch bend ±2 semitones; mod wheel, pressure and CC74 act only through Mod slots.

**Key parameters:**
- `Table` (Basic, Harmonics, Vocal, Digital, Bell) - tone family.
- `Position` (0-1) - morph; on Basic 0 = sine, 0.67 = saw, 1 = square.
- `Unison` (1-7) / `Detune` (0-100 cents) / `Width` (0-1) - 7 / 22 / 1.0 for supersaw; 1-2 voices for bass.
- `Filter` (Lowpass, Highpass, Bandpass) / `Cutoff` (20-18000 Hz) - 500-1000 Hz lowpass for bass.
- `Filter Envelope Amount` (0-1) - 0.7 with `Filter Sustain` 0 for plucks.
- `Attack` / `Release` (0-4 s) - about 1 / 2 for pads.
- `Sub Oscillator` (0-1) - clean octave-down sub weight for thick basses and leads.
- `Drive` (0-1) - pre-filter ADAA harmonic warmth/saturation.
- `Stereo Chorus` (0-1) - lush stereo dimension chorus for wide pads, keys and supersaws.
- `LFO Depth` / `LFO Target` / `LFO Rate` (0.02-20 Hz) - talking or wobble motion; not tempo-synced (120 BPM eighths = 4 Hz).

**Programs to start from:** (27 programs)
- "Modern: Wide Supersaw" - massive 7-voice supersaw with sub, drive and chorus.
- "Modern: Lush Shimmer Pad" - rich stereo evolving pad with chorus.
- "Modern: Deep Sub Bass" - weighty driven bass with sub oscillator.
- "Modern: Velvet Keys" / "Modern: Cyber Pluck" - expressive warm keys and bright modern pluck.
- "Super Lead" / "Lead: Modern Mono" / "Vocal Lead" - big stereo, gliding and vowel-shifting leads.
- "Digital Pluck" / "Glass Pad" / "Evolving Pad" / "Wobble" / "Bass: Talking Reese" / "Bell Keys".

**Level:** `Level` (linear, default 0.122, about -18 dB). Programs set 0.26-0.45, 7-11 dB hotter. A program change resets `Level`, so choose the program, check with analyze_mix, then trim `Level`.

**Watch out for:** `Use User Table` needs a file loaded in the plug-in's editor; agents cannot load one, so the factory `Table` plays.

### Dish Soap Circuit

**Type:** Instrument for the instrument slot of a MIDI track; polyphonic (12 voices). Stereo.

**Sound:** A two-oscillator subtractive synth (Saw, Square, Triangle, Sine; resonant lowpass; one envelope for amp and filter) with six built-in faults: `Voltage Sag` (dark, weak, drooping), `Clock Jitter` (rough pitch), `Data Rot` (bit crushing), `Loose Contact` (sputtering dropouts), `Feedback` (grit) and `Wave Fold` (metallic overtones). Lo-fi, unstable and glitchy on purpose, like broken toys and failing electronics. Best at odd leads, toy-like melodies, gritty basses, wavering pads and sound effects; not for clean parts. Prefixes give the role: "Toy:" small crushed bleeps, "Bass:" dark sagging or folded basses, "Lead:" resonant bent leads, "Pad:" slow (0.45-1.5 s attack) wavering pads, "Motion:" tones moved by LFO or random voltage, "FX:" breakage and noise. Velocity sets loudness directly.

**Good for:** chiptune, glitch, hyperpop, lo-fi, industrial, horror and sci-fi.

**Playing it:** Leads MIDI 55-84, basses 28-52. Sustain pedal works; pitch bend ±2 semitones. Mod wheel, pressure and CC74 act only through Route slots. `Short Circuit` On forces all six faults high: an instant breakdown, good automated briefly.

**Key parameters:**
- `Cutoff` (20-18000 Hz) / `Resonance` (0-1) - tone; 500-900 Hz for bass.
- `Voltage Sag` (0-1) - darker and weaker. Raising it under a held note droops the pitch, which recovers over about half a second; a steady setting stays in tune.
- `Data Rot` (0-1) - bit crushing; 0.2-0.4 for lo-fi grit.
- `Wave Fold` (0-1) - buzzy, metallic overtones; 0.2-0.5.
- `Mystery 1` ... `Mystery 8` (0-1) - macros, by default routed (`Route 1 Destination` ... `Route 8 Destination`) to Sag, Jitter, Data Rot, Contact, Feedback, Fold, Pitch and Cutoff.

**Programs to start from:** (32 programs)
- "Toy: Pocket Arcade" - crushed square bleeps.
- "Bass: Folded Reese" - wide, gritty, detuned reese.
- "Lead: Wet Robot" - resonant, jittery robot lead.
- "Lead: Dial-Up Scream" - resonant, crushed scream.
- "Keys: Wobbly EP" - soft, slightly rough EP; harder notes brighter.
- "Pad: CRT Aurora" - slow shifting pad.
- "FX: Emergency Broadcast" - crushed, sputtering, randomly pitched.

**Level:** `Output Level` (linear 0-0.7, default 0.088, about -21 dB). Programs stay within about 2.5 dB of it; 0.7 is 18 dB louder. A program change resets it, so trim afterwards and check with analyze_mix.

**Watch out for:** Raising `Mystery 7` bends pitch up to about 17 semitones. Programs with `Clock Jitter` or random pitch routes wander around the note on purpose.

### Operator Arcade

**Type:** Instrument for the instrument slot of a MIDI track; polyphonic (16 voices). Stereo.

**Sound:** A six-operator FM synth: six enveloped sine operators that sound or modulate each other, then filter, drive, chorus, a fixed-time stereo echo and a short room. FM gives glassy, bell-like, metallic and electric-piano tones whose bright attack mellows as it decays; harder notes are brighter. Best at bells, mallets, FM pianos, plucks and glassy keys, then slow digital pads and harsh effects; it can do FM bass, but no program is a dry bass. Programs get heavier down the list: "Init Arcade" to "Coin Op Pluck" are quick and dry; "Blue Algorithm" to "Chrome Choir" brighter and longer; "Orbit Stack" to "Night Algorithm" slow-attack pads; "Boss Level Bass" onward driven, reverberant and harsh.

**Good for:** bells, 80s FM keys, mallets, plucks, arps, ambient pads, game sounds.

**Playing it:** Keys and mallets MIDI 48-84, bells up to 96. Every program sounds at the written note. Notes pan by pitch (low left, high right) within `Width`. `Pitch Bend Range` grows down the list, from 2 to 48 semitones.

**Key parameters:**
- `FM Brightness` (0-1) - scales all modulation; lower is mellower.
- `Operator 2 Modulation` (0-12, one per operator) - how hard it modulates its target.
- `Filter Cutoff` (120-20000 Hz) / `Drive` (0-1) - darkness and grit.
- `Delay` / `Reverb` (0-1) - built-in effects; 0 for bass or when using sends.
- `Mutation Amount` (0-1) / `Mutation Seed` / `Mutate Trigger` - turning `Mutate Trigger` from Off to On mutates the unlocked operators once, like the editor's Mutate button, by `Mutation Amount`; set it Off before the next press. Operators routed to the output land on musical ratios, never between them.

**Programs to start from:** (32 programs)
- "Init Arcade" - one clean FM pair; simplest base for FM bass.
- "Soft EP Stack" - mellow FM piano.
- "Neon Marimba" - metallic mallet tone.
- "Blue Algorithm" - bright tine EP/bell.
- "Orbit Stack" - slow FM pad with echo.
- "Boss Level Bass" - driven tine bass, long decay; lower `Reverb`, `Delay` and `Width` to tighten.

**Level:** `Output` (-30 to +6 dB, default -10.7). Programs set calibrated values (-15.9 to -5.6 dB) for matched loudness. A program change resets `Output`; trim afterwards and check with analyze_mix.

**Watch out for:** A mutation runs just after `Mutate Trigger` turns On and changes many parameters at once; read them back with get_plugin_info. Undo only turns the trigger Off again, not the mutation: to get back, load the program again with `set_plugin_program`. A mutated output operator can land on a ratio other than 1 (0.75 sounds a fourth down, 1.5 a fifth up); any output operator's Ratio other than 1 moves the pitch the patch plays at, so set it back to 1.000 to play the written note.

### Soap Bubbles

**Type:** Instrument for the instrument slot of a MIDI track; polyphonic (12 voices). Stereo.

**Sound:** A soft, lush pad synth. Each note stacks four slowly drifting layers (Pearl, Rose, Sky, Gold), each a sine-to-pulse morphing oscillator at its own octave and detune, through a lowpass that opens as the note swells, then a diffuse built-in reverb. Slow, wide, gently moving, never percussive. It is for pads, beds and slow chords only, not bass, leads, plucks or rhythm. Programs get slower and wetter down the list: the first four fade in over 0.1-0.4 s and out over 1.5-2.2 s; the last four take 2.5-2.8 s in, about 10 s out, with much more reverb. In each group of four the first is darkest and narrowest, the fourth brightest, most resonant and widest. Velocity changes loudness (about 11 dB from softest to hardest), not brightness.

**Good for:** ambient, cinematic, lo-fi and dream-pop pads, chord beds, intros and outros.

**Playing it:** Sustained 3-4 note chords in MIDI 48-72, held a bar or more; most programs add an octave below through the Gold layer. Long releases overlap the next chord. Sustain pedal works; mod wheel, pressure and CC74 brighten the filter.

**Key parameters:**
- `Attack` (0.002-8 s) / `Release` (0.03-16 s) - Release 1-2 s for quicker chord changes.
- `Filter` (90-19000 Hz) - brightness; 2000-3000 dark, 6000-9000 bright.
- `Shimmer` (0-1) - octave-up sparkle; 0.5 for glassy.
- `Reverb Mix` (0-1) / `Reverb Decay` (0-0.96) - reverb amount / length; lower both when using a reverb send.
- `Motion Sync` (Free, 2 Bars, 1 Bar, 1/2, 1/4) - locks the movement to the tempo.

**Programs to start from:** (32 programs)
- "Init - Gentle Orbit" - dark, quick, fairly dry.
- "Blue Hour" - bright, resonant and wide, still quick.
- "Pastel Choir" - bright, airy, 0.7 s fade-in.
- "Bubble Arcade" - dark with strong shimmer.
- "Daydream Engine" - bright and resonant; 2 s in, 8 s out.
- "Deep Bath" - dark, shimmering, very wet.
- "Frozen Chapel" - dark, very slow, huge reverb.
- "Eventide Bubbles" - brightest of the slowest programs.

**Level:** `Output` (-30 to +6 dB, default 0.2). Programs set calibrated values from -1.5 to +2.9 dB for similar loudness. A program change resets `Output`; trim afterwards and check with analyze_mix.

**Watch out for:** Names do not describe roles: "Opal Keys" is a slow pad (1.8 s attack). Its reported 14 s tail lengthens exports.

### Dish Soap Bass

**Type:** Instrument for the instrument slot of a MIDI track; monophonic, with a mono low end.

**Sound:** A dedicated bass synth: two detuned oscillators of one wave (Sine, Triangle, Saw, Pulse) plus a sine sub, a pick click (`Pluck`), a thump at each attack (`Low Punch`), a driven, resonant enveloped lowpass and focused distortion (`Growl`). It is for bass only, from pure sub to aggressive growl. Sine programs ("Deep Sine", "808 Clean", "Sub Drop") are pure low end; triangle ones round and soft; picked ones ("Picked DI", "Hard Pick", "Muted Pick") click and decay like a played bass; saw and pulse ones ("Classic Saw", "Acid Pressure", "Rubber Pulse") are bright and analog; growl ones ("Modern Growl", "Reese Anchor", "Dark Neuro") harsh and wide; "Cinematic Floor" and "Bass Choir" are soft, long, pad-like. Harder notes are louder and click more.

**Good for:** pop, funk, disco, house, techno, trap 808s, drum and bass, dubstep, dub, synthwave.

**Playing it:** Single-note lines around MIDI 28-52; keep programs whose `Sub Register` is "One Octave Down" above about MIDI 36. With `Legato` On (most programs), touching or overlapping notes slide without re-attacking: overlap for 808 slides. Picked and funk programs have `Legato` Off and re-attack every note.

**Key parameters:**
- `Filter Cutoff` (40-8000 Hz) / `Filter Resonance` (0-0.92) - brightness and peak; resonance 0.7-0.8 for acid.
- `Growl` (0-1) - grit; 0.5-1 for growl basses.
- `Pluck` (0-1) - pick click; 0.5-0.9 for picked bass.
- `Legato` (Off, On) / `Glide` (0-800 ms) - slides; Off for detached lines.

**Programs to start from:** (32 programs)
- "Deep Sine" - pure sine with an octave-down sub.
- "Picked DI" - bright picked electric bass.
- "Classic Saw" - all-purpose analog saw.
- "Acid Pressure" - squelchy resonant acid line.
- "808 Knock" - 808 sub with a hard thump.
- "Reese Anchor" - wide, detuned reese.
- "Funk Snap" - short, snappy pulse.

**Level:** `Output` (-24 to +6 dB, default -9). Programs set -16.1 dB ("Reggae Round") to -8.3 dB ("Classic Saw"). In a song test "Rubber Pulse" (through Duck) was the quietest instrument (-24.2 LUFS soloed); check with analyze_mix and raise `Output`. A program change resets `Output`.

**Watch out for:** With `Legato` On, only touching or overlapping notes slide; a note after any gap, however short, plays a fresh attack. Overlap notes for 808 slides.

### Dish Soap Organ

**Type:** Instrument for the instrument slot of a MIDI track; polyphonic (16 voices). Stereo through its rotary speaker.

**Sound:** A tonewheel organ: nine sine drawbars, key click, percussion, wheel leakage, scanner vibrato/chorus, preamp drive and a rotary speaker that ramps between speeds over a second or two. Notes start and stop almost instantly and hold steady while keys are down; only the percussion decays. Best for keys and comping (jazz, gospel, rock, soul), also church organ, flute and reed stops, accordion, organ bass and sustained organ pads or leads. Programs differ in registration and motion: "Jazz 888" is mellow and round; "Gospel Shout" and "Rock Full" are full and bright with fast rotary; "Overdriven 888" and "Hot Tubes" growl; "Chapel Stop" and "Cathedral Principal" are still and churchy, with no rotary and little click; "Flute 008" is a pure soft sine; "Bass Pedals" is dark and low. Velocity changes level (unlike a real organ), so keep velocities even.

**Good for:** jazz and gospel comping, rock and blues organ, soul and funk, church music, ballad pads.

**Playing it:** Chords and comping around MIDI 48-79; "Bass Pedals" and "Walking Left Hand" for lines around MIDI 28-48. Percussion fires only on a note played with no other key held, so it sounds on detached chords but not through legato playing. Automate `Rotary Motor` between "Chorale" and "Tremolo" for speed-ups. CC11 is expression.

**Key parameters:**
- `16'` ... `1'` (0-1 each) - drawbar registration; "Jazz 888" uses just `16'` and `8'` at 1.
- `Percussion` (0-1) / `Percussion Harmonic` (Second, Third) - decaying attack ping.
- `Scanner` (Off, C1-C3, V1-V3) - chorus (C) or vibrato (V).
- `Rotary Motor` (Stop, Chorale, Tremolo) / `Rotary Mix` (0-1) - speaker speed and amount.
- `Preamp Drive` (0-1) - clean to growling; 0.6+ for rock.

**Programs to start from:** (32 programs)
- "Jazz 888" - mellow jazz drawbars, slow rotary.
- "Percussive Trio" - crisp percussion for comping.
- "Gospel Shout" - full, bright, fast rotary.
- "Overdriven 888" - driven rock organ.
- "Ballad Swell" - soft, dark pad organ.
- "Chapel Stop" - still church organ.
- "Bass Pedals" - dark organ bass.

**Level:** `Output` (-24 to +6 dB, default -9.8). Programs set calibrated values from -15.8 dB ("Bass Pedals", "Vibrato V3") to -9.8 dB ("Init", "Ballad Swell") so they play at similar loudness. A program change resets `Output`; trim afterwards and check with analyze_mix.

### Dish Soap Drone Machine

**Type:** Instrument for the instrument slot of a MIDI track; one monophonic drone voice, stereo.

**Sound:** One continuous drone: four engines (sine, triangle, saw, pulse, formant or dust noise) stacked around the played note, usually root, fifth and octaves, slowly wobbling and circling in stereo, with built-in reverb. It hums and rumbles, with no attack, rhythm or chords. It is for drones only (beds, tension, intros, breakdowns), not bass lines, leads or pads. It sounds only while a MIDI note (or the sustain pedal) is held, unless `Play` is "Always". Programs grow less stable down the list: the first eight glide to new notes in under 0.8 s, wobble little and are fairly dry; the last eight glide over 2.5-3.2 s, wobble up to 2 semitones and are very wet. Velocity is ignored.

**Good for:** ambient, cinematic, horror and dark electronic music.

**Playing it:** On "While notes are held" (the default) it is silent until a note starts, fades in over 0.15 s, holds while any note or the sustain pedal does, then fades out over about 3 s. Write one long note per section (MIDI 36-48) ending about 3 s early. Notes set the pitch, gliding over `Anchor Glide`; a chord gives one pitch. On "Always" it drones at `Base Note` with no notes, notes still move it, and it sounds even with the transport stopped: silence it with `Emergency Silence`, a mute or bypass.

**Key parameters:**
- `Play` (While notes are held, Always) - note-gated or free-running.
- `Base Note` (24-84, MIDI number) - pitch on "Always".
- `Anchor Glide` (0.002-8 s) - slide time; 0.1-0.3 for clean changes.
- `Motion Depth` (0-1) - pitch wobble; 0.1-0.2 for a steadier drone.

**Programs to start from:** (32 programs)
- "Init - Listening Post" - plain, steady, dry.
- "Black Glass" - gritty and wide.
- "Solar Seance" - dark, major-seventh colour.
- "Fault Line" - very dark, wobbling, very wet.
- "Last Signal" - most driven and unstable.

**Level:** `Output` (-30 to +6 dB, default -1.2). Programs set -3.7 to +1.0 dB. Trim `Output` after choosing a program; check with analyze_mix.

**Watch out for:** Choosing a program resets `Play` to "While notes are held", so set "Always" afterwards; projects saved before `Play` existed load as "Always". On "Always" it fills gaps and export tails (one stretched an export tail to 35 s).

### Dish Soap Keys

**Type:** Instrument for a MIDI track's instrument slot: 16 voices, with two engines chosen by `Engine`.

**Sound:** "FM" is an 80s-style six-operator FM synth: glassy tine electric pianos whose bell-like bark grows with velocity, short woody mallets, metallic bells and punchy FM basses. Notes are struck and decay; EPs settle to a quiet sustain while held. "Tonewheel" is a simple drawbar organ with key click, percussion, chorus-vibrato and a rotary speaker, and sustains evenly. Both feed a `Tone` low-pass and soft limiter; a very high `Output` saturates.

**Good for:** 80s and city-pop EP chords, ballad keys, mallet and bell melodies, FM bass, quick organ comping.

**Playing it:** Play chords and melodies anywhere. In "FM", velocity changes both level and brightness. In "Tonewheel", velocity changes level, unlike a real organ, so keep organ velocities even (90-110). FM notes are panned by pitch class (`Stereo Width`). The organ is centred, with stereo only from the rotary. Changing `Engine` cuts sounding notes. For a fuller organ, use Dish Soap Organ.

**Key parameters:**
- `Engine`: prefer loading a program of the wanted type.
- `Output` (0-1, linear): output level.
- `Tone` (800-20000 Hz): low-pass; 6000-9000 Hz darkens.
- `Operator 2 Index` (0-8): EP bite (1.45 in "EP: Soft Suitcase", 4.2 in "EP: Hard Dyno").
- `16 ft Drawbar` ... `1 ft Drawbar` (0-1): organ registration.
- `Percussion`, `Key Click`, `Chorus Vibrato`: organ attack and shimmer.
- `Rotary Speed` (Stop/Slow/Fast), `Rotary Mix`: rotary speed and amount. Automate `Rotary Speed` for speed-ups.

**Programs to start from:**
- "EP: Classic Tines": the standard bright FM EP.
- "EP: Soft Suitcase": a mellow ballad EP.
- "EP: Hard Dyno": hard, barking funk EP.
- "Mallet: Marimba" / "Mallet: Vibraphone": short / longer mallet.
- "Bell: Tubular": long metallic bell.
- "Bass: Solid FM" / "Bass: Rubber": firm / growly bass.
- "Organ: Jazz 808": light jazz drawbars with slow rotary.
- "Organ: Gospel Shout" / "Organ: Rock Full": full drawbars with fast rotary.
- "Organ: Chapel Stop": soft church organ with the rotary stopped.

**Level:** `Output` is linear (Init 0.206). Programs set 0.14-0.43, calibrated so every program plays at Init's level and changing program keeps the loudness; the bass programs read about 2.5 dB quieter in LUFS. Trim afterwards (half = -6 dB) and check with analyze_mix.

**Watch out for:** "EP: Glass Chorus" has no chorus, because `Chorus Vibrato` works only in "Tonewheel".

### Electric Garden

**Type:** Instrument for a MIDI track's instrument slot: 16 voices, oldest note stolen first.

**Sound:** A modelled electric-piano family. "Tine" is the round, bell-tinged classic tine piano. "Reed" is a nasal reed piano that gets gritty when pushed. "Clav" is a short, bright, percussive clav. Each note is a struck set of partials with hammer and release noise, and it decays naturally even while held (Clav fastest, Tine longest). Harder velocity is louder and drives the bark saturation, so loud notes growl and soft notes stay round. A built-in amp (Direct/Suitcase/Combo), tremolo, chorus and short room complete the stage sound.

**Good for:** neo-soul and R&B chords, ballads, 70s soul and jazz-funk, reed-piano pop and indie, funk clav riffs, lo-fi keys, dreamy ambient EP.

**Playing it:** Play it like a piano. Notes ring while held and die over `Release` after note-off. Use velocities around 60-90 for mellow comping and 100+ for bark. Low notes pan left and high notes right (set by `Width`). Clav suits short, rhythmic 16th-note parts.

**Key parameters:**
- `Mechanism` ("Tine"/"Reed"/"Clav"): instrument type.
- `Bark` (0-1): velocity-driven growl. 0.2 is clean; 0.7 and above barks.
- `Bell` (0-1): upper-partial shine.
- `Natural Decay` (0.25-14 s) / `Release` (0.02-4 s): ring while held / after release.
- `Tremolo Depth` / `Tremolo Rate` (Hz, free-running, not synced): every program has some tremolo; set the depth to 0 for a steady tone.
- `Amplifier` with `Amplifier Drive`: clean to overdriven.
- `Chorus`, `Room` (0-1): built-in width and space. Lower them when you add effects.
- `Tone` (700-20000 Hz): low-pass for darker keys.

**Programs to start from:**
- "Silver Suitcase": classic tine through the suitcase amp, with stereo tremolo.
- "Warm Seventy Three": darker, softer tine.
- "Barked Stage": growling tine through the combo.
- "Suitcase Tremolo": deep stereo tremolo.
- "Soft Felt Tines": very soft, dark and long.
- "Copper Reed" / "Dirty Parlour": clean / overdriven reed.
- "Clean Clav" / "Funk Wire": dry / bright, funky clav.
- "Celestial Garden": bell-like, long and spacious.

**Level:** `Output` (-24 to +6 dB, default -6). Programs' Output values (-10.7 to +6 dB) are calibrated to similar loudness; Clav mostly needs the highest. If you change `Mechanism` or `Amplifier` by hand, recheck with analyze_mix and trim `Output`.

**Watch out for:** Tremolo is on by default (`Tremolo Depth` 0.34). Sustain pedal and mod wheel respond, but agent clips send only notes.

### Dish Soap Guitar

**Type:** Instrument for a MIDI track's instrument slot. Six monophonic modelled strings: at most six notes at once.

**Sound:** A clean electric guitar straight from the jack (DI): a plucked-string model with pick click, pickup tone and light body resonance. It has no distortion, amp or cabinet, so alone it is dry and slightly thin; for crunch, rock or metal, put Dish Soap Amp after it. Velocity sets loudness and pick attack. Notes ring for `Decay` while held, then damp over `Release`. Palm Mute gives thumpy chugs, Dead Note a click, Harmonic a glassy tone an octave up.

**Good for:** clean funk, strummed or fingerpicked chords, arpeggios, harmonics, palm-muted metal rhythm (with Amp), simple leads.

**Playing it:** Range: lowest open string to 24 frets above the top string (Standard: MIDI 40-88); other notes are dropped silently. Chords get one note per string in pitch order, so write them like a guitarist: six notes at most, no close bass clusters. Notes 24-27 are keyswitches: 24 Sustain, 25 Palm Mute, 26 Dead Note, 27 Harmonic. Start keyswitches just before the notes they change. With `Legato` on "Auto" (the default), a note that overlaps one held note becomes a hammer-on or a slide. Leave gaps, or set "Off", to re-pick notes or let arpeggios ring.

**Key parameters:**
- `Performance`: "Strum" rolls chords over `Strum` ms (try 30-60). "Chug" forces palm mute (`Strum` 3-8).
- `Chord`: one note plays Power 5, Major, Minor and other shapes.
- `Low Tuning Override` (Drop C to Drop A) overrides `Tuning`. Both change range only.
- `Pickup Voice`: "Classic" brightest, "Humbucker" rounder, "Single Coil" glassy.
- `Pickup Position`: 0.03 (bridge, thin) to 0.48 (neck, round).
- `Double Track`: adds a delayed second take.

**Programs to start from:**
- "Clean: Fingerstyle" / "Clean: Open Strum": picking, strumming.
- "Single Coil: Dry Funk": short, lightly muted funk notes.
- "Humbucker: Neck Velvet": soft, warm neck clean.
- "Humbucker: Singing Lead": centred legato lead for Amp.
- "Chug: Metal Gallop", "Drop C: Precision Chugs": muted DI for Amp "Metal: Iron Rhythm".
- "Chord: One-Finger Power": muted power chords from single notes.

**Level:** `Level` (-24 to +6 dB, default -3). Programs use -3 to -10 dB. It sets how hard Amp is driven.

**Watch out for:** Programs restore their own tuning. "Chug" ignores keyswitches. Clips can't send bends or CCs.

### Cabinet of Things

**Type:** Instrument for a MIDI track's instrument slot. 16 voices (the oldest is stolen first), played chromatically.

**Sound:** Modelled struck and plucked objects. Each note is an eight-mode resonator hit by a mallet or a pluck. The `Object` choices are "Kalimba" (plinky metal tines), "Marimba" (short, woody bars), "Handpan" (warm, near-harmonic steel with a long ring), "Bell" (metallic, inharmonic, very long ring), "Harp" (harmonic plucked strings) and "Prepared" (buzzing, rattling junk percussion with drive). Notes decay on their own even while held. Velocity sets loudness and attack noise; `Mallet Hardness` sets brightness.

**Good for:** kalimba and music-box melodies, lo-fi hooks, marimba ostinatos, handpan, bell and chime accents, harp arpeggios, found-sound percussion.

**Playing it:** Note length matters: an object rings for its natural decay only while the key is held; note-off damps it over `Release Damping`. Bells and handpans need long notes to ring. Repeated notes layer instead of cutting each other off. Low notes pan left and high notes right.

**Key parameters:**
- `Object`: the material family.
- `Mallet Hardness` (0-1): dull and soft to bright and hard.
- `Natural Decay` (0.08-20 s) / `Release Damping` (0.015-8 s): ring while held / after note-off.
- `Object Size` (0-1): larger objects ring longer.
- `Damping` (0-1): makes the upper modes die faster.
- `Buzz and Rattle` (0-1): rattle and grit, strongest on "Prepared".
- `Room` (0-1), `Tone` (600-20000 Hz): built-in space and low-pass.

**Programs to start from:**
- "Teak Thumb" / "Tin Can Kalimba": medium / bright, buzzy kalimba.
- "Rosewood Marimba": soft, very short marimba.
- "Bright Mallets", "Glass Xylophone": hard, longer-ringing mallets.
- "Bronze Handpan" / "Deep Ding": handpan with 5 s / 8 s rings.
- "Clock Bell", "Temple Bronze": bells that ring 15-25 s if held.
- "Nylon Harp" / "Harmonic Rain": medium / bright, long harp.
- "Screws and Springs": buzzing, driven metal junk.
- "Haunted Cabinet": short, dull prepared knocks.

**Level:** `Output` (-30 to +6 dB, default -8.4). Programs' Output values (0 to -22 dB) are loudness-calibrated: bells and harps sit low, marimbas high. A low value, such as -21.6 dB on "Screws and Springs", does not mean the sound is quiet. Switching `Object` by hand jumps the level, so check with analyze_mix.

**Watch out for:** Program names come from generated variations and are loose. "Muted Pan" rings longer than "Bronze Handpan", and "Bass Marimba" is simply a short marimba, so play it low.

### Wire Choir

**Type:** Instrument for a MIDI track's instrument slot: 24-voice polyphonic, made for held chords.

**Sound:** A 1970s-style string machine, not a realistic orchestra. Each note stacks saw and pulse registers at 16' (octave down), two 8' layers and 4' (octave up). The registers run through a shared resonant low-pass and a three-line ensemble chorus that gives the swirling, shimmering string-pad sound. Optional extras are a brassy saturation, a phaser, analogue drive and a short room. Notes sustain evenly while held and swell in and out with `Attack` and `Release`. Velocity changes the level only slightly.

**Good for:** vintage string pads, synth-pop and disco chord beds, 80s soundtrack pads, phased electronic strings, dreamy indie and lo-fi backdrops, string-and-brass stabs.

**Playing it:** Hold chords and long notes. Open voicings in the middle register work best. Slow-attack programs need notes longer than their attack to bloom, so short notes suit only the fast programs. Release tails overlap the next chord.

**Key parameters:**
- `Bass 16 Foot`, `Cello 8 Foot`, `Viola 8 Foot`, `Violin 4 Foot` (0-1): register mix. More 16' gives weight; more 4' gives sheen.
- `Brass Register` (0-1): saturated, brassy edge; above 0.5 it sounds like string-and-brass.
- `Circuit` (Amber, Silver, Velvet): the voice of the whole ensemble, at matched loudness. Amber is warm (fuller lows, rounded highs, a valve-like drive); Silver is bright (lifted highs, lighter lows); Velvet is soft (highs rolled well off, gentler drive). `Circuit Drive` sets how hard the chosen circuit is driven.
- `Attack` (0.003-3 s) / `Release` (0.02-12 s): swell and tail. Try 0.2 / 1.5.
- `Brightness` (600-20000 Hz), `Resonance`: filter. About 6000 Hz is dark, 14000 Hz bright.
- `Ensemble Depth` / `Ensemble Rate`: swirl amount and speed.
- `Phaser` (0-1): slow sweeping phaser.
- `Room`, `Width` (0-1): space and stereo.

**Programs to start from:**
- "Init Wire Choir" / "Tape Stringer": dark, quick, nearly dry.
- "Silver Ensemble": bright, lush, wide.
- "Wide Dividers": brightest, deepest swirl, long release.
- "Brass Tabs": darker strings with brass and a light phaser.
- "String and Brass": full brass, heavy phaser, bright.
- "Dusty Hymn": 1-second swell, darker.
- "Frozen Choir" / "Night Orchestra": 2.3-second swells with long tails.

**Level:** `Output` (-30 to +6 dB, default -0.1). Each program's Output (-8.6 to +5.8 dB) is calibrated to similar loudness, and the brighter, brassier programs sit lowest. Chords are normalised, so adding notes adds little level. Check with analyze_mix.

**Watch out for:** The names are loose. "Frozen Choir" is strings, "Mono Chamber" is stereo, and "Fast Bow" has a 0.3 s attack.

### Breath Engine

**Type:** Instrument for a MIDI track's instrument slot. `Voice Mode` sets Poly (16 voices), Mono or Legato.

**Sound:** Physically modelled wind instruments: a breath-driven waveguide bore excited by a flute jet, a clarinet or sax reed, brass lips, or a blend of these ("Hybrid"). The result is organic, with air noise, key clicks and bore resonance. Flute is close to a pure tone with air around it, clarinet hollow and woody (odd harmonics), sax reedy with a full set of harmonics that brightens with breath, and brass bright when pushed. Notes swell in over `Breath Attack`, sustain while held and fade over `Breath Release`. Velocity sets breath pressure, so harder notes are louder and brighter.

**Good for:** expressive solo lines, sax and flute hooks, jazz and lounge melodies, film themes, soft brass swells, odd pipe and whistle textures.

**Playing it:** Write single-line melodies, using velocity as dynamics. In "Legato" a new note glides from the previous one (about 30 ms) without re-attacking. "Mono" releases the previous note and re-attacks. "Poly" allows chords. Long notes suit it best. Vibrato mostly comes from the mod wheel, which clips can't send, so `Vibrato Depth` alone gives only a subtle wobble (under ±0.1 semitone).

**Key parameters:**
- `Instrument Model` (Flute/Clarinet/Sax/Brass/Hybrid): the excitation source.
- `Breath Pressure` (0-1): intensity and brightness. Try 0.6-0.8.
- `Breath Attack` (0.003-2.5 s) / `Breath Release` (0.02-8 s): onset and fade.
- `Overblow` (0-1): upper-register edge.
- `Growl` (0-1): rough wobble in the breath.
- `Turbulence`, `Key Noise` (0-1): air hiss, key clicks. Air is strongest on the flute; "Air Column" is the breathiest flute.
- `Brightness` (500-18000 Hz): tone filter; on flute, clarinet and sax it darkens the air too.

**Programs to start from:**
- "Silver Flute" / "Bamboo Window": bright / softer flute.
- "Warm Clarinet": woody clarinet.
- "Velvet Alto" / "Subtone Sax": warmer / brighter, breathier sax.
- "Growling Lead": growling legato sax for solos.
- "Open Trumpet" / "French Bell": fuller / softer brass.
- "Lip Bend": slow-swelling mono brass.
- "Glass Ocarina": dark hybrid pipe.

**Level:** `Output` (-30 to +6 dB, default 5.1). Programs set calibrated values (-2.8 to +4.3 dB) so they play at matched loudness. Changing `Instrument Model` by hand keeps Flute, Clarinet and Sax within about 1 dB of each other. Brass and Hybrid are usually within a few dB of them, but can be up to 7 dB quieter or 3 dB louder depending on the other settings. Check with analyze_mix.

**Watch out for:** The names are loose. "Piccolo Lift" is a growling legato flute, and "Bass Flute Fog" is a dark mono flute; play it low.

### Ghost Choir

**Type:** Instrument for a MIDI track's instrument slot: 16 voices, polyphonic, made for held notes.

**Sound:** A synthetic formant choir rather than sampled singers: vocal, eerie and a little artificial. Each note is 1-8 detuned singers (`Section Size`) whose buzzy glottal tone passes through five vowel formant filters. The vowel sits between `Vowel Start` and `Vowel End` and drifts slowly, giving wordless aah-ooh pads. Breath noise, consonant onsets, octave shimmer and a dark crypt room add the haunted quality. Notes swell over `Attack` and fade over `Release`. Velocity changes level only mildly.

**Good for:** eerie and gothic choir pads, horror and fantasy underscore, ambient and darkwave beds, distant ahh backing chords, whisper textures.

**Playing it:** Hold chords or long notes in a singing range, longer than `Attack` so they can swell. "Choir" and "Hybrid" follow pitch. "Whisper" is filtered noise whose formants ignore the note, so every key gives the same breathy vowel (only `Shimmer` adds a faint pitch). Use it for texture, not harmony. Vibrato mostly needs the mod wheel, which clips can't send.

**Key parameters:**
- `Voice Source` (Choir/Whisper/Hybrid): sung, breathy or both.
- `Section Size` (Solo/Duo/Quartet/Octet): number of singers.
- `Vowel Start` / `Vowel End` (A E I O U), `Vowel Travel` (0-1): where the vowel sits between the two.
- `Vowel Motion Rate` / `Vowel Motion Depth`: slow vowel wandering.
- `Formant Shift` (-12 to +12 semitones): negative is bigger and darker, positive smaller and brighter.
- `Attack` (0.003-5 s) / `Release` (0.02-12 s): swell and tail.
- `Breath`, `Shimmer`, `Crypt Space` (0-1): air, octave sparkle, dark room.

**Programs to start from:**
- "Init Ghost Choir": dark, subdued quartet.
- "Cathedral Aah": balanced quartet with moderate space.
- "Glass Iih": bright octet with shimmer.
- "Vowel Wheel": slow swell, moving vowels.
- "Night Procession": bright hybrid ah with a big space.
- "Undercrypt": 2.6 s swell, 5.6 s tail.
- "Whisper A": dark whisper texture.

**Level:** `Output` (-30 to +6 dB, default -18.8). Program values (-20 to -7.1 dB) are calibrated to match: Choir programs sit around -13 to -20 dB and Whisper programs around -7 to -14 dB. Changing `Voice Source` by hand shifts the level, so check with analyze_mix.

**Watch out for:** The names are loose. "Low Monks" has `Formant Shift` +5.3 and high brightness, so it is not dark, and "Chamber Eeh" moves from O to U.

### Dish Soap Sampler

**Type:** Instrument for a MIDI track's instrument slot: 16 voices, playing audio the user loads. An agent cannot load files.

**Sound:** Plays whatever sample is loaded, repitched from `Root`: higher notes run faster and shorter, lower notes slower and darker. An ADSR, a resonant LP/HP/BP filter with its own envelope, LFOs, a 4-slot mod matrix and loop, ping-pong or reverse playback shape it. `Granular` mode instead sprays short grains for frozen pads and clouds. A fresh instance holds the Starter Glass Reed sample, a synthesized 2-second soft, reedy, organ-like middle-C tone rooted at MIDI 60. With no sample loaded (all zones removed, or an old project saved empty), every note is silent.

**Good for:** the user's own one-shots, vocal chops and loops played across the keyboard; lo-fi and reversed textures; granular pads.

**Playing it:** For real audio, ask the user to load it with the Sampler editor's buttons: Replace... for one sample, Add zones... to map several files by the note names in their filenames, or SFZ... / EXS... for multisample maps. Ask for the root note too, then set `Root`. request_import_audio puts audio on a track, not into the Sampler. Stay within about an octave of `Root`; with the starter, use MIDI 48-72. With `Loop` and `Granular` both "Off", a note ends with the sample (after 2 s for the starter).

**Key parameters:**
- `Root` (0-127): the note that plays the sample at its original pitch.
- `Attack`, `Decay`, `Sustain`, `Release`: amp envelope.
- `Filter` (Off/On), `Filter Type`, `Cutoff` (20-20000 Hz), `Resonance`.
- `Loop`, `Loop Crossfade` (0-0.5): sustain held notes and hide the loop seam.
- `Granular`, with `Grain Size` (5-400 ms), `Grain Density`, `Grain Position`, `Grain Spray`.

**Programs to start from:** (they keep the loaded sample)
- "Tight Hit" / "Drum Punch": short percussive hits.
- "Pluck": filtered pluck.
- "Sustain Loop" / "Soft Pad": looped sustain / slow filtered pad.
- "Vocal Chop": short, high-passed chops.
- "Cinematic Reverse": reversed swell.
- "Granular Freeze" / "Dust Cloud": frozen grain pad / scattered grains.
- "Grain Scanner": grains travel through the sample.

**Level:** `Gain` (-24 to +6 dB, default -7.9). Programs set -7.9 to -13.9 dB. Loudness depends on the sample, so check with analyze_mix, which also shows whether the Sampler is silent.

**Watch out for:** A program resets every parameter it doesn't list, including `Root` (to 60). "One Shot" still stops at note-off.

### Particle Sampler

**Type:** Instrument for a MIDI track's instrument slot: 16 voices, granular. It has an audio input, used only when the user records a source.

**Sound:** Each held note sprays overlapping grains from a short source sound, repitched by the note, through a resonant low-pass, with LFOs wandering the grain position and pan. Results range from shimmering clouds and slow swells to dusty crackle and pitch-scattered swarms. Notes sustain while held, fading over `Release`. It needs no user audio: a new instance and every factory program install a generated 1-second source (a bell-like sine tone, a bright harmonic tone, filtered-noise dust, a metallic FM tone, or a saturated low tone).

**Good for:** ambient and cinematic pads, evolving drones, sound design, lo-fi atmospheres, transitions.

**Playing it:** Hold notes or chords. The generated sources are tuned to `Root` (48; 36 on "Particle Bass"), so written notes sound at their own pitch, with grains scattered around it by `Pitch Jitter`; programs with wide jitter play as pitch clouds. For the user's own sound, ask them to use the editor's RECORD INPUT button (up to 20 s of audio routed to the instrument's input; press again to keep it) or REPLACE SAMPLE / ADD LAYERS for files.

**Key parameters:**
- `Grain Size` (5-400 ms): short is crackly, long is smooth.
- `Grain Density` (1-80 per second): sparse ticks to a dense cloud.
- `Grain Position` / `Freeze Position`: where in the source grains are read; "Off" scans through it.
- `Grain Spray` (0-1), `Pitch Jitter` (0-24 st): scatter in position and pitch.
- `Cutoff` (20-20000 Hz), `Resonance`: tone.
- `Attack` / `Release` (0-4 s): swell and tail.

**Programs to start from:**
- "Init Particle Field": soft, dark, drifting tone.
- "Glass Orchard": bright, harmonic frozen cloud.
- "Soft Meteor": slow, bright, noisy swell.
- "Violet Pollen": sparse, dark blips.
- "Slow Constellation": wide, bright, metallic cloud.
- "Tape Fireflies", "Velvet Debris": unpitched swarms (±14-18 st jitter).
- "Particle Bass": dark, rumbly noise texture rather than a clean bass.

**Level:** `Gain` (-24 to +6 dB). A new instance loads "Init Particle Field" at -16.7 dB; programs are calibrated between -4.2 and -20.7 dB. Check with analyze_mix.

**Watch out for:** Loading any program replaces the current source, including a user's recording, with a generated one. Undo restores it.

### Dish Soap DrumSynth

**Type:** Instrument (instrument slot of a MIDI track); needs MIDI, no samples. One voice per sound: a re-hit restarts it.

**Sound:** Analog-style 808/909 drums from oscillators and noise. The kick is a sine with a fast pitch drop and a click, from a short 909 knock to a long booming 808 sub. Snare: two tuned sines plus band-passed noise. Hats: six metallic square waves plus noise. Clap: three noise bursts and a tail. Toms: sines bending down. Rim: a short tick.

**Good for:** trap, hip-hop, house, techno, synthwave, electro, drum and bass, industrial, lo-fi, cinematic. Not rock: it has no acoustic kit.

**Playing it:** 35/36 kick; 37/33 rim; 38/40 snare; 39 clap; 42 closed hat; 44 pedal hat (same sound); 46 open hat; 41/43 low tom; 45/47 mid tom; 48/50 high tom; 49/51/55/57/59 cymbal (open hat at double decay; no real crash or ride). Other notes are silent; note length is ignored. Closed hats choke the open hat and cymbals. Velocity changes level only, the same for every sound, scaled by `Velocity Sensitivity` (0 = all equal): at 0.7, velocity 64 is about -4 dB, velocity 1 about -10 dB.

**Key parameters:**
- `Kick Tune` (30-100 Hz) / `Kick Decay` (0.05-1.5 s): 40-45 Hz and 0.7-0.9 for 808 boom; 52-60 Hz and 0.2-0.3 for tight.
- `Kick Punch` / `Kick Click` (0-1): sweep depth and click; raise to cut through.
- `Snare Snap` (0-1) / `Snare Tone` (500-8000 Hz): noise versus body; brightness.
- `Hat Metal` (0-1): 0 soft noise, 1 808 metal. `Closed Hat Decay` / `Open Hat Decay` set hat lengths.
- `Tom Tune` (60-250 Hz): mid tom; low/high are 0.7x/1.45x.
- `Drive` (0-1): master saturation; 0.3-0.8 for dirt.

**Programs to start from:**
- "Eight Boom" - long 808 boom; trap, hip-hop.
- "Trap Tight" - punchy kick, crisp snare, tiny high hats.
- "Nine Knock" - clicky 909; house, techno.
- "Lo-Fi Crunch" - saturated, dull; lo-fi.
- "Synthwave Chrome" - big bright snare and clap.
- "Industrial Drive" - heavily distorted; industrial, EBM.
- "Drum and Bass" - tight high kick, loud snare.
- "Cinematic Low" - 32 Hz kick, long deep toms.

**Level:** `Level` (dB, default -12.5). Programs set -11.5 to -15.5 dB, calibrated so every kit plays within about 5 dB of the others. Check with analyze_mix.

### Dish Soap DrumMachine

**Type:** Instrument (instrument slot of a MIDI track); needs MIDI. A 16-pad one-shot sample player (16 hits at once), with optional per-pad outputs.

**Sound:** Its character is whatever samples sit on the pads. Each pad ships a simple synthesized starter sound, so it plays without user samples: a sine kick, tone-plus-noise snare, metallic-noise hats and cymbals, sine toms, a burst clap. Clean, plain and electronic, more demo kit than recorded drummer. The editor gives each pad tune, decay (or Hold, which plays the whole sample at full level), pan, filter, drive, choke group and sends to a built-in reverb and delay.

**Good for:** the user's own sample kits (acoustic rock, vintage machines, breaks), sample-based pop and hip-hop, placeholder electronic beats.

**Playing it:** 36 Kick, 37 Rim, 38 Snare, 39 Clap, 42 ClosedHat, 44 PedalHat, 46 OpenHat, 45 LowTom, 47 MidTom, 48 HiTom, 50 HiTom2, 49 Crash, 51 Ride, 53 Bell, 54 Tamb, 55 Splash. Other notes are silent; pads are remappable in the editor. Note length is ignored; 42, 44 and 46 choke each other. Velocity sets every pad's level linearly (64 is about -6 dB); pads with several sample layers also choose a layer by velocity or round robin. Only the user can load samples (editor: Load or drag and drop, or Chop to samples in the app, one slice per pad); no agent tool does.

**Key parameters:**
- `Level` (-24 to +6 dB): output trim.
- `Reverb Decay` (0-1): shared reverb length.
- `Delay Time` (20-1000 ms, not tempo-synced): 1/8 note = 30000 / BPM, e.g. 250 at 120 BPM.
- `Delay Feedback` (0-0.9): 0.3 for a few repeats.

**Programs to start from:** (all 4; they reshape the pads and keep the loaded samples)
- "Init Kit" - neutral, no effects.
- "Tight & Punchy" - shorter decays, louder, slightly driven kick and snare, a touch of snare reverb; pop, hip-hop, rock.
- "Wide Electronic" - pads panned wide, high-passed hats, reverb on snare and clap, delay on hats; house, techno.
- "Sixteen Outputs" - each pad on its own output (Kick stays on the main one).

**Level:** `Level` (dB). Programs are level-matched (-4.4 to -6.4 dB). Check analyze_mix; trim `Level` before the fader.

**Watch out for:** Per-pad settings are editor-only, not parameters. The reverb and delay parameters are silent unless pads send to them (only "Tight & Punchy" and "Wide Electronic" do). "Sixteen Outputs" stays on the main output until the user adds mixer tracks (plug-in menu > Auxiliary outputs).

### Dish Soap Beats

**Type:** Instrument (instrument slot of a MIDI track). A 16-pad sample groovebox whose own step sequencer plays without a MIDI clip; MIDI notes also play the pads.

**Sound:** Every pad holds the same simple synthesized starter kit as DrumMachine (sine kick, tone-plus-noise snare, metallic-noise hats), so it plays without user samples; clean and plainly electronic. Groove programs write ready-made patterns with accents (velocity 120), normal hits (100) and ghost notes (55).

**Good for:** instant genre beats for sketches and demos, loop-based dance and hip-hop.

**Playing it:** A groove plays whenever the song plays, at the song tempo, lined up with the song start (16 steps at 1/16 = one 4/4 bar); `Play` only runs it while stopped. Or load "Init Pattern" (empty) and write MIDI: 36 Kick, 37 Rim, 38 Snare, 39 Clap, 42 ClosedHat, 44 PedalHat, 46 OpenHat, 45 LowTom, 47 MidTom, 48 HiTom, 50 HiTom2, 49 Crash, 51 Ride, 53 Bell, 54 Tamb, 55 Splash (others silent; note length ignored; 42/44/46 choke each other). Velocity sets level linearly (64 is about -6 dB).

**Key parameters:**
- `Swing` (0-0.75): delays every second step; 0.67 is a triplet shuffle.
- `Length` (1-64 steps) / `Resolution` (1/8, 1/16, 1/32): 12 steps at 1/16 for 3/4.
- `Record` (Off/On): writes incoming MIDI into the pattern; keep Off.
- `Song` (Off/On): plays an editor-built pattern chain.

**Programs to start from:**
- "Four on the Floor" / "Disco" - house, disco, dance-pop.
- "Techno" - four kicks, claps, offbeat hats.
- "Rock Beat" - rock, pop.
- "Half Time" - snare on beat 3; slow hip-hop, half-time rock.
- "Boom Bap" / "Funk Groove" - hip-hop; funk with ghost snares.
- "Garage Swing" - UK garage, swing 0.55.
- "Reggaeton" - dembow snare.
- "Trap Hats" - 1/32 hat rolls, snare on 2 and 4: half-time trap with the song near 70 BPM.
- "Drum and Bass" - 1/32 grid, two-step kick; DnB tempos.

**Level:** `Level` (dB); every program sets -4.4. Check with analyze_mix.

**Watch out for:** The groove runs through the whole song, so MIDI clips add to it; automate track mute to drop it for a section. A program replaces the current pattern and resets other parameters. `Reverb Decay`, `Delay Time` and `Delay Feedback` only affect pads given sends in the editor (no program does). The first sample the user loads onto a pad replaces its starter sound; further samples on that pad become layers.

## MIDI effects

MIDI effects go before the instrument on a MIDI track and change the notes it receives.

| Plug-in | What it is |
| --- | --- |
| Dish Soap Arp | MIDI arpeggiator: turns held notes into tempo-synced patterns with octaves, swing, euclid, ratchet, steps and hold. |
| Dish Soap Chord | MIDI effect that turns each note into a chord (major, minor, 7ths, power, sus) with inversion, spread and strum. |
| Dish Soap Note Filter | MIDI effect that filters notes by range, velocity and channel, transposes, and blocks or snaps notes outside a scale. |
| Dish Soap Humanize | MIDI effect that reshapes velocity with curves and adds random velocity and timing delay for a more human feel. |

### Dish Soap Arp

**Type:** MIDI effect in the MIDI-effects slot of a MIDI track, before the instrument (add_plugin puts it there). Silent alone; needs held notes.

**Sound:** Replaces held notes with a tempo-synced pattern, one note per step (up to 4 with `Chord Voices`). Held notes are sorted low to high (press order in As Played), repeated up `Octaves`, then walked by `Mode`. Each step's velocity is the held note's velocity times `Velocity`; its length is the step times `Gate`.

**Good for:** synth arpeggios, trance and synthwave pulses, harp-like runs, strummed chords, euclidean rhythms.

**Playing it:** Write sustained chords (3-4 notes, around MIDI 48-72) lasting as long as the arpeggio. While the song plays, steps sit on the bar's grid of the chosen rate; a chord that starts between grid lines plays its first step at once and the rest on the grid. Each new chord (after every key was released) starts the pattern from its first step; a note added to a held chord joins it in place.

**Key parameters:**
- `Rate` (1/4 to 1/32, dotted and triplet): step length.
- `Mode` (Up, Down, Up-Down, Down-Up, As Played, Random) and `Octaves` (1-4). Up-Down doesn't repeat end notes.
- `Gate` (0.05-1): 0.3-0.5 plucky, 0.9 smooth.
- `Swing` (0-0.75): alternates long and short steps; 0.33 is a triplet shuffle.
- `Euclid Steps` / `Euclid Pulses`: 8 and 3 give a tresillo (x..x..x.); rests still advance the pattern.
- `Ratchet` (1-4): fast repeats within each step.
- `Chord Voices` (1-4) / `Strum` (-80 to 80 ms): notes per step and their spread (positive = low first).
- `Step Edit` On, `Step Length` (1-16): a step lane; `Step 01 Pitch` to `Step 16 Pitch` (-12 to 12 semitones) with the matching On, Velocity and Gate parameters shape each step.

1/16 up-down arpeggio: load "Up 1/16", then set `Mode` to Up-Down, `Octaves` 2, `Gate` 0.5.

**Programs to start from:**
- "Up 1/16" - plain 16ths, one octave.
- "Swung 1/8" - heavily swung 8ths (0.55, beyond triplet).
- "Random 2oct" - random staccato 16ths over two octaves.
- "Strummed Triad" - three-note 8th strums, low to high.
- "Reverse Strum" - four-note strums, high to low.
- "Step Motion" - 8-step lane adding fifths and octaves above and below, with accents.

**Watch out for:** With `Hold` On, the pattern plays on after the clip's notes end until a new chord replaces it; keep it Off for clip-driven parts. A program resets every parameter; load it first. get_project_summary lists the Arp after the instrument, though it runs first.

### Dish Soap Chord

**Type:** MIDI effect in the MIDI-effects slot of a MIDI track, before the instrument. Silent alone; needs a polyphonic instrument (a mono synth such as Dish Soap Bass plays one note).

**Sound:** Turns every incoming note into a chord built on it, the same shape for every note. In semitones: Major 0-4-7, Minor 0-3-7, Power 0-7-12, Sus 2 0-2-7, Sus 4 0-5-7, Major 7 0-4-7-11, Minor 7 0-3-7-10, Dominant 7 0-4-7-10, Diminished 0-3-6-9, Octaves 0-12-24. Chord notes last as long as the input note; `Strum` staggers their starts and `Velocity Falloff` makes later notes softer. Other MIDI passes through.

**Good for:** one-note pad and keys chords, power-chord riffs, stabs, strummed parts, octave doubling.

**Playing it:** Write single root notes: around MIDI 48-60 for pads and keys, 40-52 for power chords (60 = C3). Chords in the input multiply. It ignores key: for diatonic chords, add Dish Soap Note Filter after it with the key's `Root` and `Scale` and `Outside Scale` Nearest; with `Chord` Major (or Major 7) each scale degree then becomes its diatonic triad (or seventh).

**Key parameters:**
- `Chord`: one of the shapes above.
- `Inversion` (0-3): raises the lowest N notes an octave (triads stop at 2).
- `Spread` (0-2): raises the second-lowest note an octave for an open voicing (2 on four-note chords also the third).
- `Transpose` (-24 to 24 semitones): shifts the whole chord.
- `Strum` (-60 to 60 ms per note): positive = lowest first, negative = highest first; 10-20 for a guitar feel.
- `Velocity Falloff` (0-0.6): each later note loses this fraction per position.

Power chords: `Chord` Power, `Spread` 0 gives root, fifth, octave (40: 40, 47, 52); the "Power Chord" program's `Spread` 1 gives root, octave, twelfth (40, 52, 59).

**Programs to start from:**
- "Init Major Triad" / "Minor Triad" - plain block triads.
- "Power Chord" - open power chord; a song test ran it into SubSynth and Distortion for heavy riffs.
- "Open Sus 2" / "Open Sus 4" - root, fifth, ninth or eleventh, strummed low-high or high-low.
- "Dream Major 7" - open maj7 with the third at the bottom, slow strum; lush pads.
- "Velvet Minor 7" - first-inversion min7, gently strummed; soul and lo-fi keys.
- "Funk Dominant" - second-inversion dominant 7 stabs.
- "Wide Octaves" - root plus two and three octaves up.

**Watch out for:** Overlapping chords that share a pitch re-strike it instead of doubling it.

### Dish Soap Note Filter

**Type:** MIDI effect in the MIDI-effects slot of a MIDI track, before the instrument (or after another MIDI effect such as Chord). Silent alone.

**Sound:** Decides which notes reach the instrument, and moves them. Each incoming note is tested on channel, pitch range and velocity; a failing note is removed along with its note-off. Passing notes are transposed, then checked against `Root` and `Scale`: an out-of-scale note is removed (Block) or moved to the nearest scale note (Nearest; ties go down), the next one down (Down) or the next one up (Up). Velocities are unchanged; other MIDI (controllers, pitch bend) passes through.

**Good for:** keyboard splits, dropping ghost notes or keeping only accents, keeping parts in key, making Dish Soap Chord diatonic, octave shifts.

**Playing it:** Works on any MIDI part. For a split, duplicate the clip onto a second track (duplicate_clip, linked) and give each copy its own range. Range and velocity tests use the incoming note, before `Transpose`.

**Key parameters:**
- `Lowest Note` / `Highest Note` (0-127, MIDI numbers; 60 = C3): pitch window.
- `Minimum Velocity` / `Maximum Velocity` (1-127): velocity window; a minimum of 46 drops ghost notes.
- `Channel` (Any, 1-16): notes on other channels are dropped; leave Any.
- `Transpose` (-24 to 24 semitones).
- `Root` (C to B) / `Scale` (Chromatic, Major, Minor, Major Pentatonic, Minor Pentatonic, Blues): Chromatic turns the scale check off.
- `Outside Scale` (Block, Nearest, Down, Up).

Diatonic chords: Dish Soap Chord (`Chord` Major or Major 7), then Note Filter with `Root` on the key, `Scale` Major or Minor, `Outside Scale` Nearest.

**Programs to start from:**
- "Bass Only" - passes notes 0-47 (below C2).
- "Lead Range" - passes 60-96.
- "Ghost Note Gate" - drops velocities below 46.
- "Hard Hits Only" - passes velocity 92 and up; an accent-only layer.
- "C Major Guard" - removes notes outside C major.
- "A Minor Nearest" - snaps wrong notes into A minor.
- "E Minor Pentatonic" - moves outside notes down into E minor pentatonic.
- "C Blues Up" - moves outside notes up into C blues.
- "Octave Up" - everything up 12 semitones.

**Watch out for:** Block removes notes silently, so a wrong `Root` or `Scale` can strip much of a part; check the result.

### Dish Soap Humanize

**Type:** MIDI effect in the MIDI-effects slot of a MIDI track, before the instrument. Silent alone; works with any instrument, drums included.

**Sound:** Makes programmed parts feel played. Each note's velocity is bent by `Velocity Curve` (blended in by `Curve Amount`), then moved randomly by up to +/- `Velocity Random`. Each note starts a random 0 to `Maximum Delay` ms late (never early); its note-off is delayed too, never before its note-on. Pitch and other MIDI are untouched. What you hear depends on the instrument's velocity response (DrumSynth's `Vel Sens`, for example).

**Good for:** hi-hats and percussion, programmed piano and keys, laid-back grooves, evening out or exaggerating dynamics, forcing one velocity.

**Playing it:** It changes every note on its track, so to humanise only the hi-hats, put them on their own track with a second drum instrument.

**Key parameters:**
- `Velocity Curve`: Natural (unchanged), Soft (lifts quiet notes), Hard (pushes quiet notes down so accents stand out), Fixed (towards `Fixed Velocity`), Compress (towards 64), Expand (away from 64).
- `Curve Amount` (0-1): how far the curve applies; no effect with Natural.
- `Fixed Velocity` (1-127): target for Fixed.
- `Velocity Random` (0-40): random range in velocity steps.
- `Maximum Delay` (0-50 ms): 3-8 tight, 15-25 laid back, 30+ lazy.
- `Random Seed` (1-9999): a new value gives a new random sequence.

Humanised hi-hats: `Velocity Curve` Natural, `Velocity Random` 10-12, `Maximum Delay` 4-6 ms (or "Drums Alive").

**Programs to start from:**
- "Init Subtle Humanize" - velocity +/-5, up to 8 ms late.
- "Natural Tight" - barely there: +/-2, up to 3 ms.
- "Drums Alive" - expanded dynamics, +/-11, up to 9 ms; drums and hats.
- "Pocket Loose" - +/-8, up to 22 ms; behind-the-beat keys or bass.
- "Late Night" - quiet notes lifted, up to 38 ms late; very lazy.
- "Hard Accents" - quiet notes pushed down.
- "Even Dynamics" - velocities squeezed toward the middle.
- "Machine 100" - every note velocity 100, no timing change.

**Watch out for:** Notes only ever move later, so the part lags by half of `Maximum Delay` on average. The random sequence restarts only when `Random Seed` changes or the engine re-prepares the plug-in, not at each playback, so two plays of a passage can differ.

## Audio effects

Audio effects process sound on a track, bus, return or the master, in chain order. In this section: dynamics and EQ, space and echo, modulation, character, then creative effects.

| Plug-in | What it is |
| --- | --- |
| Dish Soap Compressor | Compressor with threshold, ratio, knee, makeup, detector high-pass and lookahead; optional sidechain input for ducking. |
| Dish Soap Limiter | Lookahead true-peak limiter; Gain drives the signal into the Ceiling. Good for catching peaks and making a mix louder. |
| Dish Soap Gate | Noise gate / downward expander with hold, hysteresis, lookahead and detector high-pass; optional sidechain key input. |
| Dish Soap Transient | Transient shaper that boosts or softens attack and sustain separately; good for adding or removing drum punch. |
| Dish Soap De-esser | De-esser that ducks a tunable sibilance band (Split or Wide mode, Listen solos the band); good for harsh vocals. |
| Dish Soap Multiband | Three-band compressor with adjustable crossovers and per-band threshold, ratio, gain and solo; good for bus control. |
| Dish Soap Duck | Volume ducker: tempo-synced pumping (Auto, the default), a 16-step Pattern, or External mode keyed by a sidechain input. |
| Dish Soap EQ | Five-band parametric EQ with high/low-pass, mid/side and dynamic bands (optional sidechain); good for tone shaping. |
| Dish Soap Filter Lab | Morphing resonant filter with envelope follower (input or sidechain), LFO, 8-step sequencer and comb; for filter motion. |
| Dish Soap Imager | Three-band stereo width control with a mono fold and output gain; good for mono-ing bass and widening highs. |
| Dish Soap Spectrogram | Analyser only: draws a scrolling spectrogram and passes audio through unchanged; it has no parameters. |
| Dish Soap Reverb | Algorithmic reverb with pre-delay, size, decay, damping, low cut, modulation and freeze; good for rooms and halls. |
| Dish Soap Convolution | Convolution reverb; starts with a synthesized room response and can load impulse response files; good for real spaces. |
| Dish Soap Spring Tank | Spring reverb with tank models, drip, tension and a Kick Tank trigger that crashes the springs; good for surf and dub. |
| Dish Soap Delay | Simple stereo echo with feedback, tone, up to 4 taps and spread; good for basic echoes on any track. |
| Dish Soap Ping-Pong | Stereo ping-pong delay with tempo sync, feedback tone and low cut, width and ducking; good for bouncing echoes. |
| Dish Soap Tape Delay | Tape echo with wow, flutter, drive, hiss, tempo sync and up to 3 heads; good for warm dub and vintage echoes. |
| Dish Soap Chorus | Multi-voice analog-style chorus with Chorus, Flanger and Vibrato modes, width and tone; good for widening synths. |
| Dish Soap Flanger | Flanger with Vintage BBD, Tape, Jet and Through Zero models, feedback tone and stereo phase; good for jet sweeps. |
| Dish Soap Phaser | All-pass phaser with 2 to 12 stages, centre frequency, feedback and stereo spread; good for sweeping movement. |
| Dish Soap Tremolo | Tremolo or auto-pan with tempo sync, four LFO shapes and stereo phase offset; good for rhythmic volume or pan motion. |
| Dish Soap Rotary | Rotary speaker (horn and drum) with Brake, Chorale and Tremolo speeds, mic placement and drive; good for organs and keys. |
| Dish Soap Distortion | Oversampled distortion with Soft, Hard, Fold and Sine shapers, bias, tone and mix; good for warmth, crunch or fuzz. |
| Dish Soap Amp | Guitar rig: pedals, four-channel preamp, tone stack, power amp, cabinet, mic and room; good for guitar tones. |
| Dish Soap BitCrush | Lo-fi bit-depth and sample-rate crusher with resonant lowpass and noise; good for retro or gritty digital textures. |
| Dish Soap Tape Machine | Tape machine emulation: saturation, head bump, compression, wow, flutter, hiss and dropouts; good for analog warmth. |
| Dish Soap Radio | Radio and comms emulator (AM, FM, CB, walkie-talkie, shortwave, intercom) with noise, static and squelch; for lo-fi voices. |
| Dish Soap Ring Mod | Ring modulator and up/down frequency shifter with a carrier LFO; good for metallic, clangorous or robotic tones. |
| Dish Soap Glitch | Tempo-synced glitch: a step grid with a lane per effect (stutter, reverse, scatter, tape stop, gate, repitch, crush, filter sweep, freeze, shuffle, chaos); effects stack on a step and each has its own controls; good for edits and fills. |
| Dish Soap Granulator | Real-time granular effect that sprays grains from a memory of recent input, with freeze, pitch and reverse; for textures. |
| Dish Soap Resonator | Tuned modal resonator (string, tube, plate, bell) excited by the input; rings at Root Note and Idle Harmony, or MIDI notes. |
| Dish Soap Spectral Melt | FFT spectral effect: blur, freeze, bin shift, formant shift and cross synthesis with a sidechain; good for ambient smears. |
| Dish Soap Vocoder | Vocoder; input is the modulator. Carrier is an internal synth played by MIDI (drones at Drone Note if none held) or sidechain. |
| Dish Soap Harmonizer | Pitch-shifting harmonizer adding up to 4 voices at semitone intervals with level, pan, formant and delay; for vocal harmony. |
| Dish Soap Looper | Tempo-synced 1 to 8 bar audio looper with overdub, undo, reverse and half speed, driven by its Record/Play trigger params. |

### Dish Soap Compressor

**Type:** Audio effect for a track, bus, return or the master. Stereo-linked, 5 ms lookahead (latency compensated). Its sidechain input must be routed by the user in the app; agents cannot set sidechains. The same processor is the master strip's `master:compressor`.

**Sound:** A versatile studio compressor with four selectable topologies (`Clean VCA`, `Opto`, `FET`, `Bus Glue`), Peak or RMS detection, program-dependent `Auto Release`, and built-in phase-locked parallel `Mix`. Slow attack (25-30 ms) lets each hit through before clamping, so drums gain punch and a bus feels glued; fast attack (1-3 ms) at a high ratio flattens transients into a dense, squashed sound. `Opto`, `FET` and `Bus Glue` add smooth ADAA harmonic colour.

**Good for:** drum bus glue, vocal levelling, mix-bus glue, bass control, snare snap, phase-locked parallel crush.

**Playing it:** add_plugin appends, so add it after EQ. Lower `Mix` (e.g. 0.35-0.55) for instant phase-locked parallel compression right on the track or drum bus. `master:compressor` runs between `master:eq` and `master:limiter`; it is off by default (-18 dB, 2:1, 20/150 ms) - switch it on with set_plugin_enabled.

**Key parameters:**
- `Threshold` (-60 to 0 dB) - lower = more compression.
- `Ratio` (1-20) - 1.5-2 glue, 3-4 vocals and drums, 8+ squash.
- `Attack` (0.1-100 ms) - 25-30 keeps punch, 1-3 tames peaks.
- `Release` (10-1000 ms) - 80-150 drums and vocals, 250 mix bus.
- `Knee` (0-24 dB) - 8-10 on buses.
- `Makeup` (0-24 dB) - fixed gain after compression.
- `Ignore below` (20-2000 Hz, 20 = off) - high-passes only the detector; 80-120 Hz stops kick and bass pumping a bus.
- `Mix` (0-1) - dry/wet parallel blend (phase-locked to the 5 ms lookahead).
- `Detector` (Peak / RMS) - Peak for transients, RMS for smooth vocal/bus levelling.
- `Auto Release` (Off / On) - program-dependent dual-stage release to reduce pumping.
- `Mode` (Clean VCA / Opto / FET / Bus Glue) - topology and analog saturation character.

**Programs to start from:**
- "Drum Punch" - 4:1, 30 ms attack: drum bus glue that keeps the hits.
- "Parallel Drums" - heavy FET compression blended at 45% mix for instant punch.
- "Opto Vocal" - smooth RMS optical vocal levelling.
- "FET Snare Smash" - aggressive fast FET snare/room character.
- "SSL Bus Glue" - classic Bus Glue mode with Auto Release and sidechain HPF.
- "Gentle Glue" / "Mix Bus Glue" / "Drum Smash" / "Vocal".

**Level:** `Makeup` sets output (0 to +24 dB; cannot cut). Programs add fixed makeup, 0 to +8 dB, so on a quiet track that barely reaches the threshold a program mostly adds gain. Compare analyze_mix with it on and off (set_plugin_enabled) and match with `Makeup`.

**Watch out for:** `Threshold` is absolute: a program compresses a quiet track far less than a hot one. To duck a bass under a kick without a sidechain, use Dish Soap Duck.

### Dish Soap Limiter

**Type:** Audio effect, normally last on the master or a bus. Stereo-linked, true-peak detection, 5 ms lookahead (latency compensated). The same processor is the master strip's `master:limiter`, which runs after `master:eq` and `master:compressor` but before master inserts and the master fader.

**Sound:** A clean brick-wall limiter with no colour: `Gain` pushes the signal into a fixed `Ceiling`, and the lookahead ramps the gain down smoothly before each peak, so no sample or inter-sample peak passes the ceiling. A few dB of gain mostly shaves peaks and adds loudness; 6-12 dB flattens drums and dynamics.

**Good for:** master loudness and peak safety, streaming delivery at -1 dBTP, taming drum bus peaks.

**Playing it:** On the master use `master:limiter`: off by default (Gain 0, Ceiling -1.0, Release 150 ms); switch it on with set_plugin_enabled, then set parameters or load a program. Loudness workflow: `Ceiling` -1.0 dB, raise `Gain` about 1 dB at a time, run analyze_mix over the whole song, stop at the target (both song tests reached -14 LUFS).

**Key parameters:**
- `Gain` (0-24 dB) - drive; more is louder and more squashed.
- `Ceiling` (-24 to 0 dB) - maximum true peak; -1.0 for streaming, -0.3 general.
- `Release` (1-500 ms) - 100-200 ms smooth on a mix, 30-60 ms denser but can pump.
- `Soft Clip` (0-1) - pre-limiter ADAA soft clipper that shaves sharp micro-transients before brickwall limiting for louder, punchier masters.
- `Auto Release` (Off / On) - program-dependent dual-stage release (fast on transients, smooth on sustained limiting).
- `True Peak` (On / Off) - 4x inter-sample peak limiting (keep On for streaming/mastering).

**Programs to start from:**
- "Mastering Auto" - +4 dB, -1.0 dB ceiling, subtle soft clip and Auto Release.
- "Loud Clip + Limit" - +8 dB with pre-clipper and Auto Release for modern loud masters.
- "Transparent" / "Safety Catch" / "Streaming -1dB" / "Loud Master" / "Drum Bus Tame" / "Brick Wall".

**Level:** The output parameter is `Ceiling`: peaks never exceed it. Loudness comes from `Gain`, which programs set from 0 to +12 dB. In song test 1, +0.6 dB gain into a -1.3 dB ceiling measured -14.0 LUFS and -1.27 dBTP with no overshoot.

**Watch out for:**
- The master fader and master inserts come after `master:limiter`, so a fader above 0 dB or a boosting insert can push peaks past the ceiling.
- `Gain` cannot go below 0 dB; if the input is too hot, lower track faders.
- Automating `Gain` works for section lifts (song test 2: +1.5 dB in the final chorus).

### Dish Soap Gate

**Type:** Audio effect on a track or after a reverb. Stereo-linked; constant 5 ms latency (compensated). A sidechain key must be routed by the user in the app (agents cannot set sidechains); otherwise it hears its own input.

**Sound:** A colourless noise gate and downward expander: below `Threshold` the signal is turned down - to silence with a deep `Range`, a few dB with a shallow one - so notes sound shorter, drier and tighter, with silence instead of hum, hiss, bleed or room tail. `Lookahead` opens it before a transient so the first hit stays sharp; `Hold` and `Release` decide whether tails are chopped (the abrupt 80s gated sound) or fade naturally.

**Good for:** tightening drums, guitar hum and hiss, vocal bleed, gated-reverb snare, chopped hats.

**Playing it:** Add it first in the track's chain (add_plugin appends). For gated reverb, insert it after a reverb. Set `Threshold` above the noise and below the quietest note to keep.

**Key parameters:**
- `Threshold` (-80 to 0 dB) - opening level.
- `Range` (-80 to 0 dB) - how far it closes; -80 silent, -12 to -25 gentle.
- `Ratio` (1-20) - slope below threshold; 20 hard gate, 2-3 soft expander.
- `Attack` (0.05-50 ms) - opening speed; 0.1-0.5 on drums.
- `Hold` / `Release` (ms) - open time and closing fade; release 40-120 tight, 250-500 natural.
- `Hysteresis` (0-24 dB) - stops chatter near the threshold; 3-6.
- `Key high-pass` (20-2000 Hz) - high-pass on the detector so lows can't open it; 150-200 for snare, 800 for hats.
- `Lookahead` (0-5 ms) - 1-2 ms on drums.

**Programs to start from:**
- "Drum Tighten" - 40 dB range, 1.5 ms lookahead: tighter drums.
- "Kick Isolate" / "Snare Gate" / "Tom Tame" - per-drum gates.
- "Hat Chop" - 8 ms hold, 40 ms release: choppy hats.
- "Gated Room" - 120 ms hold, 20 ms release: gated-reverb cut.
- "Hard Gate" - 20:1 to silence.
- "Guitar Hum" / "Amp Noise" - low threshold, 20-25 dB range, slow release.
- "Dialogue Duck" - a soft speech expander, not a ducker.

**Level:** No output parameter; open, it passes at unity, so only the gaps get quieter.

**Watch out for:** `Threshold` is absolute and bundled instruments output very different levels (song test 1 measured -10 to -27 LUFS soloed), so a preset can close on a quiet part. If analyze_mix shows the track losing loudness, lower `Threshold` or set `Range` nearer 0.

### Dish Soap Transient

**Type:** Audio effect on a drum track, drum bus or any percussive part. Zero latency, stereo-linked, no sidechain.

**Sound:** Reshapes each hit without a threshold: a fast and a slow level follower are compared, and separate gains go to the attack (the start of a sound) and the sustain (its body and tail). Boosting `Attack` makes drums snap, click and cut through; cutting it softens and pushes them back. Boosting `Sustain` brings up ring, room and body for bigger drums; cutting it dries and tightens the kit. Because it compares the two followers rather than an absolute level, it treats quiet and loud input the same. It adds no tonal colour.

**Good for:** kick click, snare snap, tighter or roomier drum kits, guitar pick attack, bass definition, softening spiky percussion, piano sustain.

**Playing it:** Insert it on the drum track or bus; add_plugin appends, so add it where you want it in the chain. Use `Mix` below 1 for parallel shaping on the insert.

**Key parameters:**
- `Attack` (-18 to +18 dB) - transient gain; +6 to +10 for punch, about -8 to soften.
- `Sustain` (-18 to +18 dB) - body and tail gain; -4 to -9 tightens, +5 to +8 adds room.
- `Sensitivity` (0-1) - how sharply attack and sustain are separated; 0.3-0.5.
- `Mix` (0-1) - dry/processed blend; 0.6 for parallel punch.
- `Output` (-12 to +12 dB) - trim.

**Programs to start from:**
- "Punch Up" - +8 dB attack: more punch on anything.
- "Tight Drum" - +6 attack, -7 sustain: tight, punchy kit.
- "Parallel Pop" - +12 attack at 0.6 mix: punch that keeps the body.
- "Kick Click" - +9 / -4: beater click.
- "Snare Snap" - +10 attack: crack.
- "Room Bloom" - +8 sustain: big, roomy drums.
- "Dry Up Kit" - -9 sustain: dead, dry kit.
- "Soften" / "Tame Spikes" - -8 / -10 attack: smoother percussion.
- "Guitar Pick", "Bass Define", "Piano Sustain" - for melodic parts.

**Level:** `Output` (-12 to +12 dB). Programs trim from -2 dB ("Room Bloom") to +1 dB ("Dry Up Kit", "Tame Spikes"). Attack boosts raise peaks more than loudness, so after boosting check true peak with analyze_mix and trim `Output` or the fader.

**Watch out for:** Large attack boosts (up to +18 dB on each transient) can push a hot track or bus into clipping further down the chain.

### Dish Soap De-esser

**Type:** Audio effect, an insert on a vocal or other bright source. Zero latency, stereo-linked, no sidechain.

**Sound:** Turns down sibilance - harsh s, sh and t sounds - only while it happens. A band-pass detector centred on `Frequency` listens to the top end; when that band passes `Threshold` it is reduced, by at most `Range` dB. In Split mode only that band is pulled down, so the rest of the voice is untouched and it is very transparent; in Wide mode the whole signal dips on each s, a more classic and more audible effect. Too much reduction sounds like a lisp; the right amount smooths a bright vocal without dulling it.

**Good for:** harsh vocals, spoken word, bright doubles, close-miked edge, cymbal hiss.

**Playing it:** Insert on the vocal track, usually late in its chain (add_plugin appends). Agents cannot hear it or see its meter: run analyze_mix on the track with it enabled and disabled (set_plugin_enabled) and compare the high octave bands.

**Key parameters:**
- `Frequency` (2000-14000 Hz) - detected band; 6-7 kHz for most voices, 4-5 kHz lower voices, 9-10 kHz airy ones.
- `Focus` (0.3-8) - the band's Q: higher is narrower; 1.5-2.5 typical, 5 surgical.
- `Threshold` (-60 to 0 dB) - lower means more de-essing.
- `Ratio` (1-20) - 3-6 typical.
- `Range` (0-24 dB) - maximum reduction; 4-8 natural, 12-16 strong.
- `Attack` / `Release` (ms) - about 0.5 and 70-130.
- `Mode` (Split / Wide) - band only, or the whole signal.
- `Listen` (Off / On) - outputs only the detected band, for tuning by ear; leave Off.

**Programs to start from:**
- "Vocal Gentle" - 6.8 kHz, up to 8 dB: everyday vocal.
- "Vocal Strong" - 6 kHz, 10:1, up to 16 dB: very sibilant takes.
- "Surgical S" - narrow band at 7.2 kHz.
- "Low Sibilance" / "High Sibilance" - 4.2 kHz / 9.2 kHz voices.
- "Spoken Word" - gentle, 5.6 kHz: speech.
- "Bright Mix" - Wide mode at 8.5 kHz: bright bus or mix.
- "Cymbal Silk" - 10.5 kHz, 4 dB: cymbal hiss.
- "Bright Double Control" - Wide mode for doubled vocals.

**Level:** No output parameter. It only removes level during sibilance, so loudness barely changes.

**Watch out for:** `Listen` On leaves only a thin band audible - set it Off. `Focus` is a Q, so raising it narrows the band. `Threshold` is absolute, so on a quiet vocal the programs may not trigger at all; lower `Threshold`.

### Dish Soap Multiband

**Type:** Audio effect for buses, the master, or full-range tracks such as bass, vocal or pads. Zero latency, no sidechain.

**Sound:** Splits the signal into low, mid and high bands with flat-summing Linkwitz-Riley crossovers and compresses each band on its own (peak detection, fixed 6 dB soft knee, stereo-linked per band). A booming bass note can be held down without the vocal or cymbals ducking with it, harsh upper mids are tamed only when they flare, and a mix can be glued band by band. Gentle settings are transparent; heavy ones with band makeup ("Broadcast") sound dense, forward and radio-like.

**Good for:** mix-bus and master control, boomy lows, de-harshing, speech and broadcast levelling, steady bass, drum low end, overheads.

**Playing it:** Insert on a bus, the master or a track. On the master, inserts run after the master strip, including `master:limiter`, so peaks leaving the Multiband are no longer held to the ceiling: switch `master:limiter` off and add Dish Soap Limiter after the Multiband.

**Key parameters:**
- `Low/Mid` (40 Hz-1 kHz) and `Mid/High` (800 Hz-12 kHz) - crossovers; about 150-200 Hz and 3-5 kHz.
- `Low Threshold` / `Mid Threshold` / `High Threshold` (-60 to 0 dB).
- `Low Ratio` / `Mid Ratio` / `High Ratio` (1-20) - 1.5-2 glue, 3-4 control.
- `Low Attack`, `Low Release` and Mid/High equivalents (ms).
- `Low Gain` / `Mid Gain` / `High Gain` (-24 to +24 dB) - per-band makeup and tonal balance.
- `Low Solo` / `Mid Solo` / `High Solo` - hear one band; leave Off.

**Programs to start from:**
- "Master Glue" - about 2:1, slow: mix-bus glue.
- "Tame the Low" - 4:1 below 140 Hz only.
- "De-Harsh" - 4:1, fast, above 4.5 kHz.
- "Bus Punch" - slow attacks, +0.5 to +1.5 dB makeup: punchy drum or mix bus.
- "Broadcast" - 5-6:1 with +1.5 to +2 dB makeup: dense and loud.
- "Vocal Balance" / "Speech Leveler" - voice.
- "Bass Foundation" - steady bass.
- "Drum Low Control" / "Overhead Smooth" - drums.
- "Pad Breathing Room" - slow, gentle control for pads.

**Level:** No output parameter: `Low Gain`, `Mid Gain` and `High Gain` are the makeup. "Init" (and a fresh instance) already compresses every band at -18 dB, 3:1. Compare analyze_mix with it enabled and disabled (set_plugin_enabled) and move the three band gains together to match.

**Watch out for:** Any band Solo On mutes the other bands. Thresholds are absolute: a quiet source may not be compressed.

### Dish Soap Duck

**Type:** Audio effect on the track to turn down, after its instrument. Zero latency. Auto and Pattern need no sidechain and follow the playing transport; External mode needs a key the user routes in the app (SC button on the Devices row); agents cannot set sidechains.

**Sound:** Pure volume ducking, no tone change: smooth dips that swell back. Auto dips once per interval on the song's beat grid - at 1/4, the classic four-on-the-floor sidechain pump. Pattern dips only on enabled steps, each at its own depth, for gated or syncopated pumping.

**Good for:** bass under kick, pumping pads and synths (house, EDM, synthwave), rhythmic gating, voice-over (with a key).

**Playing it:** Sidechain-free ducking (e.g. bass under kick):
- Kick on every beat: `Mode` Auto, `Duck interval / step grid` 1/4, `Maximum duck` 8-12 dB, `Attack` 1-5 ms, `Release` 120-180 ms.
- Any kick pattern in 4/4: `Mode` Pattern, grid 1/16, `Pattern length` 16, step amounts (`Step 1 amount` ...) 100 where the kick hits, 0 elsewhere; a kick b quarter notes into the bar is step 1 + 4b. The cycle is anchored to beat 0.
- Self-keyed: `Mode` External with `Detector input` Main input ducks the track by its own level, like a compressor.

**Key parameters:**
- `Mode` (External / Auto / Pattern).
- `Duck interval / step grid` (1/1 to 1/32T) - dip spacing or step size.
- `Maximum duck` (0-60 dB) - 4-6 subtle, 10-18 obvious.
- `Attack` / `Hold` / `Release` (ms) - dip shape.
- `Step 1 amount` ... `Step 16 amount` (0-100 %) - Pattern depth per step.
- `Threshold`, `Ratio`, `Knee`, `Key high-pass` - External mode only.

**Programs to start from:**
- "Init - Quarter Duck" - Auto 1/4, 12 dB: the standard pump.
- "Eighth Pulse" / "Triplet Pump" - 1/8 or 1/8T pulses.
- "Slow Swell" - half notes, 24 dB, 800 ms release: breathing pads.
- "Four On The Floor" - Pattern, 1/16 steps 1, 5, 9, 13: short dip on each beat.
- "Offbeat Pattern" - dips on beats 2 and 4.
- "Kick Sidechain", "Voice Over Music" - External, need a key.

**Level:** `Output` (-24 to +12 dB); keep 0 dB. Ducking only lowers level.

**Watch out for:** External presets with no key do nothing (no fallback to the main input). Auto and Pattern stop when the transport stops. A dip longer than one step is squeezed to fit (at 1/16 it lasts a sixteenth). Two parameters share the name `Bypass`; use set_plugin_enabled.

### Dish Soap EQ

**Type:** Audio effect for any track, bus, return or the master. Zero latency. The same processor is the master strip's `master:eq`, which runs before `master:compressor` and `master:limiter` and is off and flat by default (switch it on with set_plugin_enabled). Dynamic bands follow the track itself unless the user routes a sidechain key in the app; agents cannot.

**Sound:** A clean, transparent parametric EQ: five bands (shelves at the ends, bells between), each switchable to shelf, bell or notch, plus 12 or 24 dB/oct high- and low-pass filters. Cutting 250-420 Hz removes mud and boxiness, 3-5 kHz adds presence, a high shelf adds air, a low shelf weight. Any band can work on Mid or Side only, or turn dynamic - cutting or boosting only when its range gets loud.

**Good for:** tone shaping, rumble cleanup, vocal presence, drum shaping, telephone and lo-fi tones, hum notches, dynamic resonance control.

**Playing it:** Add it early for cleanup or anywhere for tone. Song-test `master:eq`: 30-32 Hz high-pass, a small low-end cut, +1.5 dB high shelf.

**Key parameters:**
- `Low Frequency` ... `High Frequency` (20 Hz-20 kHz), `Low Gain` ... `High Gain` (-18 to +18 dB), `Low Q` ... `High Q` (0.1-10) for bands Low, Low Mid, Mid, High Mid, High.
- `Low Type` ... (Low Shelf / Bell / Notch / High Shelf); `Low Channel` ... (Stereo / Mid / Side).
- `High-Pass Frequency` (20-1000 Hz, 20 = off) with `High-Pass Slope` - 80-100 Hz on vocals and guitars.
- `Low-Pass Frequency` (1-20 kHz, 20 kHz = off) with `Low-Pass Slope`.
- `Mid Dynamic Range` etc. (-18 to +18 dB) - gain added as the band passes `Mid Threshold`; negative = dynamic cut, 0 = static.
- `Output Trim` (-18 to +6 dB).

**Programs to start from:**
- "Mud Cut" - -4 dB at 300 Hz.
- "Vocal Lift" - 300 Hz cut, presence and air.
- "Vocal HP 90" - 24 dB/oct high-pass.
- "Kick Punch" / "Snare Crack" / "Bass Tight" - drum and bass shapes.
- "Warm" / "Smile Curve" - broad tone.
- "Telephone" / "Lo-Fi Radio" - band-limited effect tones.
- "Sibilance Tamer" / "Resonance Tamer" - dynamic cuts.

**Level:** `Output Trim` (-18 to +6 dB). Programs set it to offset their own level change ("Telephone" +3.2 dB, "Smile Curve" -1.0 dB); after boosts, re-measure with analyze_mix.

**Watch out for:** `Low Q` and `High Q` do nothing while those bands are shelves. "Sidechain Low Duck" without a routed key reacts to the track's own lows, not the kick.

### Dish Soap Filter Lab

**Type:** Audio effect for any track, bus or return. Zero latency. With `Envelope Source` Sidechain its envelope follows a key the user must route in the app (agents cannot set sidechains); with no key it follows its own input.

**Sound:** A resonant 2-pole state-variable filter that morphs from low-pass through band-pass to high-pass, with warm saturating drive before it. Four sources move the cutoff: an envelope follower (auto-wah quack, or closing on loud notes), a free-running LFO (slow sweeps, wobble, chop, random bubbles), an 8-step tempo-synced sequencer (stepped acid lines, optional glide) and a comb resonator tuned from the cutoff (pitched, metallic, string-like ringing). `Stereo Motion` offsets the two channels' cutoffs for a moving, wide image. Low resonance is smooth; high resonance with comb gets vocal and wild.

**Good for:** pad sweeps and builds, auto-wah on bass, guitar or keys, acid lines, rhythmic chop, lo-fi band-pass, metallic sound design.

**Playing it:** Insert after the instrument (add_plugin appends). For a build, automate `Cutoff` with set_automation, as both song tests did on the pad.

**Key parameters:**
- `Cutoff` (30-20000 Hz) - 300-800 dark, 2-3 kHz silky.
- `Resonance` (0-0.97) - 0.2 smooth, 0.6-0.8 vocal or acid.
- `Filter Morph` (0-1) - 0 low-pass, 0.5 band-pass, 1 high-pass.
- `Filter Drive` (0-1) - 0.1-0.4 warmth.
- `Envelope Octaves` (-6 to +6) - +3 to +5 auto-wah, negative closes on loud notes.
- `LFO Rate` (0.02-20 Hz, not synced), `LFO Octaves` (0-6), `LFO Shape`.
- `Step Rate` (1/4-1/32), `Step Octaves` (0-6), `Step Glide`, `Step 1` ... `Step 8` (-1 to +1).
- `Comb Blend`, `Comb Tune` (semitones), `Mix` (0-1).

**Programs to start from:**
- "Silk Lowpass" - static smooth low-pass.
- "Vowel Band" - band-pass vowel tone.
- "Rubber Envelope" - deep auto-wah.
- "Inverse Pluck" - closes as notes hit.
- "Slow Liquid" / "Triangle Sweep" - slow LFO sweeps.
- "Square Chopper" - fast square-wave chop.
- "Eight Step Acid" / "Glide Sequence" - resonant stepped lines.
- "Comb Strings" / "Hollow Fifths" - pitched comb ringing.

**Level:** `Output` (-18 to +6 dB, default -1.0). Program trims range from -12.2 dB ("Feedback Aquarium") to +6 dB ("Vowel Band", "Air Highpass"); check the result with analyze_mix. Output is soft-clipped just below full scale.

**Watch out for:** "Sidechain Mouth" without a routed key follows its own input. While the song plays, the step sequencer follows the song position, so step 1 lands on the downbeat (with 8 steps at 1/8, on every bar); stopped, it runs on freely. The LFO is never synced.

### Dish Soap Imager

**Type:** Audio effect for stereo tracks, buses, returns and the master. Zero latency, no sidechain. On a one-channel (mono) signal only `Gain` does anything.

**Sound:** Splits the signal into low, mid and high bands (Linkwitz-Riley crossovers that sum flat) and scales the side part (the left-right difference) of each band: width 0 makes that band mono, 1 leaves it unchanged, 2 doubles the side for a wider image. Narrowing the lows centres bass and kick and keeps them mono-safe; widening mids and highs makes pads, overheads and a mix feel bigger and airier. It cannot create width from a centred source - it only scales stereo difference that already exists (from chorus, reverb, stereo synth patches or panning).

**Good for:** mono bass and sub, wider pads and overheads, subtle master width, lead focus, mono checks, vinyl-safe low end.

**Playing it:** Insert late in the chain, after whatever creates the stereo image (Chorus, Reverb, a stereo synth); add_plugin appends. On a bus or the master, use it to mono the low end below 100-150 Hz.

**Key parameters:**
- `Low Width` (0-2) - 0 makes everything below `Low/Mid Split` mono.
- `Mid Width` (0-2) - 0.7 focuses, 1.2-1.5 spreads.
- `High Width` (0-2) - 1.2-1.6 for air.
- `Low/Mid Split` (60-1000 Hz) - 100-150 Hz for mono bass.
- `Mid/High Split` (1000-12000 Hz) - upper crossover.
- `Gain` (-24 to +24 dB) - output.
- `Mono` (Stereo / Mono) - folds the whole output to mono.
- `Balance` (-1 to +1) - stereo output L/R balance.
- `Invert L` / `Invert R` (Off / On) - 180-degree polarity inversion per channel (applied before width/M-S; `Invert L` also works on mono tracks).
- `Swap L/R` (Off / On) - swaps left and right channels.

**Programs to start from:**
- "Bass Mono" - mono below 150 Hz, highs 1.3.
- "Sub Tight" - mono below 100 Hz.
- "Master Glue" - lows 0.8, highs 1.25: subtle master width.
- "Wide Highs" - mids 1.2, highs 1.7.
- "Big Wide" - mids 1.4, highs 1.8, -1 dB.
- "Pad Spread" - 1.5-1.6 above 300 Hz.
- "Drum Overheads" - lows 0.5, highs 1.5.
- "Lead Focus" - mids narrowed to 0.7.
- "Vinyl Safe" - mono below 300 Hz.
- "Mono Check" - full mono fold.

**Level:** `Gain` (-24 to +24 dB). Widening adds side energy and narrowing removes it, so a wide source gets quieter when narrowed or folded to mono; "Big Wide" trims -1 dB. Re-check with analyze_mix.

**Watch out for:** `Mono` On (or "Mono Check") leaves the whole output mono - set it back to Stereo. To check mono compatibility, run analyze_mix with `Mono` On and Off: a large drop means much of the sound sits in the side signal and vanishes in mono.

### Dish Soap Spectrogram

**Type:** Audio effect slot, but an analyser only. It can go on any track, bus, return or the master. Zero latency, no sidechain, no MIDI, no factory programs.

**Sound:** None - it passes audio through completely unchanged. Its window draws a scrolling picture of frequency over time (20 Hz at the bottom to 20 kHz at the top, on a log scale, louder energy in brighter colour), so a person can see where the energy of a part sits: sub rumble, low-mid mud, harsh upper mids, sibilance, or two parts masking each other in the same range. The picture only builds while audio is playing; before that the window says playback will build the history.

**Good for:** showing the user a frequency view, spotting rumble, mud or harsh resonances by eye, comparing sections or tracks visually, teaching what an EQ move changed.

**Playing it:** add_plugin appends to the end of the chain, so add it after the effects whose result you want to see, or on the master to watch the whole mix, then ask the user to open its window during playback. It is of no direct use to an agent, because agents cannot see plug-in windows. To measure the spectrum yourself use analyze_mix, which reports a coarse octave-band spectrum (per track when you list tracks) along with loudness and peaks; compare runs before and after an EQ change.

**Key parameters:**
- None to set. Its only parameter is `Bypass`, which changes nothing audible either way.

**Level:** No level parameter; unity gain. Adding or removing it never changes analyze_mix results, loudness or peaks.

**Watch out for:** It does not fix, filter or change anything, so never add it expecting a sonic effect or count it as an EQ in a chain. Remove it once the user has finished looking, to keep the chain tidy.

### Dish Soap Reverb

**Type:** Audio effect (stereo); usually on a return track at `Mix` 1.0, also usable as an insert.

**Sound:** A smooth, dense algorithmic reverb with early reflections that sounds like a room or hall, not metallic echoes. `Size` sets how big the space feels, independently of `Decay`, which sets the tail length: about 0.5 s at 0.22, 1.3 s at 0.45, 2.3 s at 0.6, 3.8 s at 0.72, 8 s at 0.9, 12 s at 1.0. `Damping` darkens the tail (0 bright, 1 dark), `Low Cut` thins only the reverb, `Modulation` adds slow drift (no pitch-shifted shimmer), and `Freeze` holds the tail indefinitely.

**Good for:** shared room, plate and hall returns, vocals, drum rooms, ambient pads, cinematic washes.

**Playing it:** Prefer one return at `Mix` 1.0 fed by set_send from each track: one coherent space, dry signals untouched. Programs set `Mix` 0.16-0.5, so reset it to 1.0 after loading one on a return. As an insert use `Mix` 0.15-0.3 (a crossfade that also lowers the dry).

**Key parameters:**
- `Size` (0-1) - 0.2 small, 0.5 plate or studio, 0.8-1.0 hall.
- `Decay` (0-1) - tail length; 0.45 room, 0.6 plate, 0.72 hall.
- `Pre-delay` (0-200 ms) - gap before the reverb; 10-30 ms keeps vocals clear.
- `Damping` (0-1) - 0.1-0.25 bright, 0.45-0.55 warm.
- `Low Cut` (20-1000 Hz, 20 = off) - 150-250 Hz keeps the low end clear.
- `Width` (0-1) - stereo width of the tail.
- `Freeze` (Off/On) - holds the tail; no new input enters.
- `Mix` (0-1) - dry/wet crossfade.

**Programs to start from:** 12 programs, no Init.
- "Tight Ambience" - 0.5 s: air without obvious reverb.
- "Drum Room" - 0.8 s room for drums.
- "Room" - 1.3 s general room.
- "Vocal Plate" - 1.9 s bright, 220 Hz low cut.
- "Plate" - 2.3 s bright and dense.
- "Hall" - 3.8 s, 24 ms pre-delay.
- "Cathedral" - 8 s (the second song test's return).
- "Infinite Wash" - 10.6 s ambient wash.

**Level:** No output parameter: send levels, the return fader or `Mix`. A return analysed alone with analyze_mix is silent; compare the full mix with the return muted and unmuted.

**Watch out for:** With `Freeze` On no input enters, so "Freeze Pad" (Freeze already On) adds almost nothing until `Freeze` is automated Off while a chord plays, then On. A frozen tail never ends (export tails hit their cap) and is not saved with the project.

### Dish Soap Convolution

**Type:** Audio effect (stereo); on a return track at `Mix` 1.0 or as an insert.

**Sound:** Plays the signal through an impulse response (IR), the fingerprint of one space, so the room itself is fixed: you change it by changing the IR, then shape it with pre-delay and wet filters. Agents cannot load IR files (that needs the plug-in window). A fresh instance already holds a synthesized small-room IR, and four programs swap in other synthesized spaces: "Generated Small Room" (0.7 s), "Generated Bright Chamber" (1.4 s), "Generated Soft Hall" (2.4 s), "Generated Long Space" (4 s). These are rendered with the same network as Dish Soap Reverb, not recorded rooms, so without a user IR it offers nothing Reverb cannot, with fewer controls. A user-loaded IR is the sound.

**Good for:** real rooms and halls from a user-loaded IR, special-effect IRs, quick fixed ambience.

**Playing it:** On a return set `Mix` 1.0 and feed it with set_send; as a final insert use `Mix` 0.2-0.4.

**Key parameters:**
- `Mix` (0-1) - dry/wet crossfade; 1.0 on a return.
- `Pre-delay` (0-200 ms) - delays the response; 10-35 ms separates a vocal from its room.
- `Wet Low Cut` (20 Hz-1 kHz, 20 Hz = off) - removes reverb lows; 100-250 Hz typical.
- `Wet High Cut` (1-20 kHz, 20 kHz = off) - darkens the reverb; 6-9 kHz warm.
- `Level` (-24 to +12 dB) - wet level only.

**Programs to start from:** 9 programs. Only the four Generated programs change the space; the other five set mix, pre-delay and tone on whatever IR is loaded.
- "Generated Small Room" - tight room ambience.
- "Generated Bright Chamber" - 1.4 s chamber, 14 kHz top.
- "Generated Soft Hall" - 2.4 s, darker.
- "Generated Long Space" - 4 s, dark, 35 ms pre-delay.
- "Vocal Plate" - 20 ms pre-delay, 200 Hz-8 kHz wet band (not a plate).
- "Dark Hall" - 50 ms pre-delay, 4.5 kHz top.

**Level:** `Level` (dB) trims the wet only; programs set 0 to -3 dB. Judge it with analyze_mix on the full mix.

**Watch out for:** The IR follows the last Generated program loaded: "Big Room" after "Generated Long Space" keeps the 4 s space. With no IR (cleared by the user, or an old project's IR file missing) it passes the dry signal unchanged; load a Generated program to restore a space.

### Dish Soap Spring Tank

**Type:** Audio effect (stereo); an insert on a guitar, drum or vocal track, or a return track at `Mix` 1.0.

**Sound:** A modelled spring reverb: four springs per side with chirpy dispersion give the twangy, boingy, slightly metallic splash of a guitar-amp or studio spring tank, nothing like a smooth room. Sharp attacks make the springs drip (a short pitched splash), and `Input Drive` overdrives them into a gritty crash. Models: "Compact" short and tight, "Studio" the default, "Long" bigger, "Broken" loose wobbling springs. `Kick Tank` mimics kicking the amp: each change from Off to On fires a crashing burst into the springs.

**Good for:** surf guitar, dub snare and vocal splashes, reggae and rockabilly, garage and lo-fi vocals, vintage keys, crash effects.

**Playing it:** Amp-style: insert with `Mix` 0.3-0.5 after the amp or distortion. Dub: a return at `Mix` 1.0 fed by snare and vocal sends, with the send automated up for throws. For crashes automate `Kick Tank` with set_automation (Off just before the beat, On at it, Off again before the next hit).

**Key parameters:**
- `Tank Model` (Compact/Studio/Long/Broken) - size and character.
- `Decay` (0.2-8 s) - tail length; 1-2.5 guitar, 4-6 dub.
- `Tension` (0-1) - spring tuning: shifts the twang's pitch.
- `Dispersion` (0-1) - the chirpy boing.
- `Transient Drip` (0-1) - splash on attacks; 0.7-0.9 surf.
- `Output Tone` (800-14000 Hz) - brightness; 3000-4500 dub, 8000+ bright.
- `Mix` (0-1) - equal-power dry/wet blend.
- `Output` (-18 to +6 dB) - overall output.

**Programs to start from:** 24 programs.
- "Classic Splash" - Studio tank, heavy drip.
- "Surf Combo" - Compact, drippy.
- "Short Guitar" - 0.7 s guitar ambience.
- "Vocal Spring" - 1.8 s, 18 ms pre-delay.
- "Snare Drip" - maximum drip.
- "Dub Tank" - Long tank, 4.8 s, dark.
- "Long Chrome" - Long tank, 6.4 s, bright.
- "Telephone Spring" - narrow, driven, dark.
- "Kick The Tank" - Broken tank, 5.2 s, for `Kick Tank` crashes.

**Level:** `Output` (dB) sets dry and wet together. Programs set it from -6.4 dB ("Short Guitar") to +2.9 dB ("Percussion Wire"); check with analyze_mix after switching.

**Watch out for:** Even the dry signal passes a soft clipper near full scale and a gentle high-pass around 35-40 Hz, so lower `Output` on hot tracks and avoid it as a sub-bass insert.

### Dish Soap Delay

**Type:** Audio effect (stereo) for a track insert or a return track. No tempo sync: `Time` is in milliseconds.

**Sound:** A clean digital echo with no wobble or saturation. The first repeat is a full-bandwidth copy; each later repeat passes again through a lowpass (`Tone`), so trails darken as they fade. Left and right echo separately and stay where the source sits - nothing bounces. Raising `Taps` adds quieter echoes at even fractions of `Time` (2 taps: halfway; 4: every quarter), leaning alternately left and right by `Spread`, so one echo becomes a rhythmic cluster. Pick Tape Delay for warm, wobbly repeats and Ping-Pong for echoes that cross the stereo field.

**Good for:** slapback on vocals and rockabilly guitar, doubling, dotted-eighth lead echoes, dub throws, multitap rhythms.

**Playing it:** As an insert keep `Mix` at 0.15-0.35 (`Mix` is a crossfade: above 0.5 the dry is quieter than the echo). On a return set `Mix` 1.0 and set each track's amount with set_send. Add it after EQ, compression and distortion, before reverb. To fit the tempo set `Time` = 60000 / BPM x beats: at 120 BPM an eighth is 250, a dotted eighth 375, a quarter 500; at 100 BPM 300, 450 and 600.

**Key parameters:**
- `Time` (1-2000 ms) - echo spacing; under 60 thickens, 80-150 is slapback.
- `Feedback` (0-0.95) - repeats; 0.2-0.4 usual, 0.6-0.8 dub trails.
- `Tone` (500-18000 Hz) - lowpass on each repeat; 2000-3000 dark, 6000-9000 natural.
- `Mix` (0-1) - dry/echo crossfade; 1.0 on a return.
- `Taps` (1-4) - echoes within each `Time`; only the last feeds back.
- `Tap Mix` (0-1) - level of the extra taps.
- `Spread` (0-1) - how far extra taps lean left and right.

**Programs to start from:** 14 programs with fixed times (rhythmic ones fit 120 BPM).
- "Slapback" - 110 ms slap.
- "Doubler" - 45 ms thickener.
- "Dotted Eighth" - 375 ms lead echo.
- "Dub Echo" - 420 ms, `Feedback` 0.78, dark repeats.
- "Ambient" - 700 ms bright wash.
- "Vocal Throw" - 480 ms, few repeats.
- "Triplet Taps" - three taps across 600 ms (eighth triplets at 100 BPM).
- "Ping Cascade" - four wide taps over 500 ms.

**Level:** No output parameter: `Mix` on an insert, or send levels and the return fader. High `Feedback` stacks repeats; check with analyze_mix.

**Watch out for:** Programs set a fixed `Time`; reset it for your tempo after loading one.

### Dish Soap Ping-Pong

**Type:** Audio effect (stereo) for a return track or an insert. Tempo-syncs with `Sync` On and `Division`.

**Sound:** Echoes that swap sides on every repeat, each pass filtered by a lowpass (`Tone`) and highpass (`Low Cut`), so trails grow darker and thinner as they fade: an analog/dub feel rather than pristine copies. `Width` narrows or exaggerates the echo image (0 mono, 2 extra wide). `Duck` pulls the echoes down while the input plays and lets them bloom in the gaps, keeping a busy vocal clear. The bounce needs a difference between left and right: a centred mono source gives centred echoes.

**Good for:** bouncing vocal and lead echoes, dotted-eighth synth delays in pop and EDM, dub throws, wide ambient trails.

**Playing it:** Best on a return at `Mix` 1.0 shared by several tracks (the second song test used a "1/8." return); as an insert use `Mix` 0.25-0.4. For a real bounce, pan the send (set_send pan around -0.5) or feed a panned or stereo source. Tempo sync: `Sync` On, `Division` as exact text - "1/8." (dotted eighth, the classic), "1/8", "1/4", "1/4T", "1/16". Time caps at 1500 ms, so "1/1" needs over 160 BPM and "1/2" over 80.

**Key parameters:**
- `Sync` (Off/On) - On uses `Division`, Off uses `Time`.
- `Division` (1/1 to 1/16T) - note value; "." dotted, "T" triplet.
- `Time` (20-1500 ms) - free time when `Sync` is Off.
- `Feedback` (0-0.95) - repeats; 0.35-0.5 usual, 0.7 dub.
- `Tone` (500-18000 Hz) - darkening per repeat; 3000 dub, 8000 clear.
- `Low Cut` (20-2000 Hz) - thins repeats; 150-300 keeps lows clean.
- `Duck` (0-1) - echo dip under the input; 0.5-0.7 on vocals.
- `Mix` (0-1) - dry/echo crossfade.

**Programs to start from:** 13 programs.
- "Eighths" - synced 1/8.
- "Dotted Wide" - synced 1/8., wide.
- "Wide 1/4" - synced 1/4, wide.
- "Sixteenths" - synced 1/16, subtle.
- "Ducked Vox" - synced 1/8, strong ducking.
- "Dub Tape" - free 420 ms, long dark repeats.
- "Airy Trails" - free 620 ms, bright and wide.
- "Duck Wash" - free 700 ms, long trails rising in the gaps.

**Level:** No output parameter: `Mix`, or send levels and the return fader.

**Watch out for:** A new instance starts on "Eighths" (synced 1/8), not on the free 350 ms `Time` default.

### Dish Soap Tape Delay

**Type:** Audio effect (stereo) for an insert or a return track. Tempo-syncs with `Sync` On and `Division`.

**Sound:** A vintage tape echo. Repeats darken through a lowpass (`Tone`) and saturate on the way onto the tape (`Drive`), while slow wow (about 0.6 Hz) and fast flutter (about 7 Hz) bend their pitch, so trails sound warm, smeared and slightly seasick. `Hiss` adds dark hiss that rides on the signal and fades with the echoes. `Heads` "2" or "3" adds playback heads at fractions of the time for Space-Echo-style patterns. It is the least clean of the three delays; with `Wow`, `Flutter` and `Hiss` at 0 it is a warm, steady echo.

**Good for:** dub and reggae echoes, warm vocal delays, lo-fi guitar, synthwave arps, characterful slapback, wobbly ambient trails.

**Playing it:** Insert with `Mix` 0.25-0.4, or a return at `Mix` 1.0 fed by set_send. Synced: `Sync` On with `Division` "1/8" or "1/8." for leads and arps, "1/4" for dub; `Heads` "3" with "1/4" lands on eighth-note triplets, `Heads` "2" with "1/8" on sixteenths. Time caps at 1500 ms, so "1/2" needs 80 BPM or more. Put it before reverb.

**Key parameters:**
- `Sync`, `Division` (1/1 to 1/16T), `Time` (20-1500 ms) - note value when synced, milliseconds when not.
- `Feedback` (0-0.95) - repeats; 0.4-0.5 usual, 0.75-0.8 dub.
- `Tone` (1000-16000 Hz) - darkening; 2500 dub, 7000 fresh.
- `Wow` (0-1) - slow pitch drift; 0.1 subtle, 0.8 warped.
- `Flutter` (0-1) - fast pitch shimmer.
- `Drive` (0-1) - tape saturation.
- `Hiss` (0-1) - hiss; 0 removes it.
- `Heads` ("1"/"2"/"3") - echo taps per `Time`.

**Programs to start from:** 13 programs.
- "Fresh Tape" - synced 1/8, clean, no hiss.
- "Vocal Tape" - synced 1/8, few repeats.
- "Two Head" - synced 1/8, two heads.
- "Space Echo" - synced 1/4, three heads.
- "Slap" - 90 ms slapback.
- "Dub" - 500 ms, `Feedback` 0.8, dark and driven.
- "Warped Reel" - heavy wow and flutter, hiss.
- "Dying Tape" - 1.8 kHz, extreme wobble and hiss.

**Level:** No output parameter: `Mix`, or send and return levels. Heads are averaged, so each echo gets quieter as `Heads` rises.

**Watch out for:** A new instance starts on "Vintage". Hiss follows the signal, so hiss over silence suggests an older copy of the plug-in is loaded.

### Dish Soap Chorus

**Type:** Audio effect (stereo), mainly an insert. No tempo sync: `Rate` is in Hz.

**Sound:** An analog-style ensemble chorus: up to four slowly drifting delayed copies (`Voices`) blended with the dry signal and warmed by a lowpass (`Tone`), giving the shimmering, slightly detuned width of a classic synth-ensemble chorus. `Width` offsets the left and right modulation for stereo spread. `Mode` "Flanger" uses much shorter delays for a jet-like comb sweep (strong with `Feedback`); "Vibrato" outputs only the delayed signal, a pure pitch wobble, and ignores `Mix`. It is smoother and more detuned than Phaser, and simpler than Flanger or Rotary.

**Good for:** widening synth pads and chords, 80s clean guitar, electric piano, thickening leads, subtle vocal width, vibrato and seasick lo-fi wobble.

**Playing it:** Insert after the instrument (and after any amp or distortion), before delay and reverb, with `Mix` 0.3-0.5 in Chorus mode. Because `Mix` is a crossfade it replaces part of the dry; on a return at `Mix` 1.0 it adds the chorused copy beside the untouched dry track instead.

**Key parameters:**
- `Mode` (Chorus/Flanger/Vibrato) - type of motion.
- `Rate` (0.05-8 Hz) - speed; 0.3-1 chorus, 4-6 vibrato.
- `Depth` (0-1) - pitch swing; 0.15-0.3 subtle, 0.5+ obvious.
- `Voices` (1-4) - copies; 3-4 lush.
- `Width` (0-1) - stereo spread; 0.6-0.9 wide.
- `Tone` (800-18000 Hz) - brightness of the copies.
- `Feedback` (-0.95 to 0.95) - resonance; 0-0.15 for chorus, 0.7-0.9 for flanging.
- `Mix` (0-1) - dry/chorus crossfade.

**Programs to start from:** 14 programs.
- "Subtle Widen" - gentle, two voices.
- "Lush Ensemble" - four voices, wide.
- "80s Clean" - classic clean guitar or keys chorus.
- "Synth Thicken" - deep, four voices, full width.
- "Warm Doubler" - slow, dark doubling.
- "Wide Vox" - vocal widening.
- "Jet Flanger" - Flanger mode, strong feedback.
- "Subtle Vib" - light vibrato.
- "Seasick" - deep, slow wobble.

**Level:** No output parameter, and chorus lowers level: in the first song test "Lush Ensemble" at `Mix` 0.4 took the chords from -20.5 to -24.4 LUFS. Re-measure with analyze_mix and make up with the track fader.

**Watch out for:** The level drop above; and in Vibrato mode the dry signal is gone entirely.

### Dish Soap Flanger

**Type:** Audio effect (stereo) for an insert. No tempo sync: `Rate` is in Hz. Reports 4.5 ms latency, which the app compensates.

**Sound:** A very short sweeping delay mixed with the dry signal carves moving comb-filter notches - the jet-plane whoosh - and `Feedback` turns them into a metallic, ringing resonance. Four models: "Vintage BBD" (warm, slightly grainy bucket-brigade), "Tape" (reel flanging with irregular drift), "Jet" (very short delays, bright and intense) and "Through Zero" (the delayed copy passes the dry, giving the deep cancelling swoosh of tape-reel flanging). `Polarity` "Negative" sounds hollower and thinner. It has more models and range than Chorus's Flanger mode.

**Good for:** jet sweeps on drums and drum buses, psychedelic and shoegaze guitar, synth pads, risers and transitions, metallic sound design.

**Playing it:** Insert after distortion and before delay and reverb. `Mix` near 0.5 gives the deepest notches; the sweep depends on mixing with the dry, so it is not a 100%-wet return effect.

**Key parameters:**
- `Model` (Vintage BBD/Tape/Jet/Through Zero) - flanger type.
- `Rate` (0.01-12 Hz) - sweep speed; 0.1-0.3 slow jet, 1-2 fast warble.
- `Depth` (0-1) - sweep range.
- `Manual` (0-1) - centre delay; with `Depth` 0 a fixed comb tone.
- `Feedback` (-0.94 to 0.94) - resonance; 0.3-0.5 musical, 0.8+ screaming; negative is hollow. It rings on after the source stops, then dies away.
- `Path Drive` (0-1) - grit in the delayed path. With high `Feedback` it also holds the resonance just short of self-oscillation.
- `Sweep Shape` (Sine/Triangle/Parabolic) - how the sweep moves.
- `Stereo Phase` (0-1) - offset between left and right sweeps; 1 widest.
- `Output` (-18 to +6 dB) - output level.

**Programs to start from:** 24 programs.
- "BBD Velvet" - slow, soft, warm.
- "Tape Feather" - gentle tape flange.
- "Reel Sweep" - deeper tape sweep.
- "Jet Stream" - classic jet whoosh.
- "Silver Jet" - brighter, more intense jet.
- "Zero Crossing" - through-zero swoosh.
- "Stereo Flyby" - jet with fully opposed stereo sweeps.
- "Static Comb" - no sweep, a fixed metallic comb.
- "Runaway Aircraft" - fast, maximum feedback and drive.

**Level:** `Output` (dB). Programs set it from -3.6 dB ("Abyss Flange") to +6 dB ("Clockwork"), calibrated to play at matched loudness. Raising `Feedback` makes it louder; lower `Output` and check with analyze_mix.

**Watch out for:** The output passes a soft clipper near full scale, so high `Feedback` with a positive `Output` can distort.

### Dish Soap Phaser

**Type:** Audio effect (stereo) for an insert. No tempo sync: `Rate` is in Hz.

**Sound:** A classic all-pass phaser: a chain of phase-shift stages mixed with the dry signal carves notches that sweep up and down the spectrum, a smooth, swirling, underwater whoosh that is softer and less metallic than a flanger. More `Stages` means more notches and a deeper sweep ("2" or "4" subtle and vintage, "12" deep and jet-like). `Feedback` sharpens the notches into a resonant, whistling tone. `Center` sets where the sweep sits (low for bass, around 1 kHz for guitar and keys, higher for vocal shimmer), and `Spread` offsets left and right for a stereo swirl.

**Good for:** funk and rock rhythm guitar, electric piano and organ, slowly evolving pads, synth stabs, bass movement, 70s and psychedelic textures.

**Playing it:** Insert after the instrument and any drive, before delay and reverb. The notches come from mixing the shifted signal with the dry, so keep `Mix` near 0.5 (deepest); at 1.0 only faint movement remains (more with `Feedback`), so it does not suit a 100%-wet return.

**Key parameters:**
- `Rate` (0.05-8 Hz) - sweep speed; 0.1-0.5 slow swirl, 1-3 fast.
- `Depth` (0-1) - sweep range, up to about two octaves either side of `Center`.
- `Stages` ("2", "4", "6", "8", "12") - number and depth of notches.
- `Center` (100-4000 Hz) - middle of the sweep; 300 bass, 600-1000 guitar and keys, 1400 vocals.
- `Feedback` (0-0.95) - resonance; 0.2-0.4 classic, 0.7-0.85 jet.
- `Spread` (0-1) - stereo offset; 0 mono, 0.5-1 wide.
- `Mix` (0-1) - dry/phased blend; 0.5 deepest.

**Programs to start from:** 13 programs.
- "Classic" - 6 stages, slow, centred at 600 Hz.
- "Gentle Swirl" - 4 stages, subtle.
- "Funk Guitar" - 1.2 Hz at 1 kHz, resonant.
- "Keys Motion" - electric piano movement with some stereo.
- "Pad Drift" - very slow (0.08 Hz), wide, 8 stages.
- "Bass Phase" - 4 stages at 300 Hz, mono.
- "Vocal Shimmer" - 1.4 kHz, wide, light.
- "Jet" - 12 stages, `Feedback` 0.85, slow.
- "Fast Whoosh" - 3 Hz sweep.

**Level:** No output parameter. The notches remove some energy (a few dB at `Mix` 0.5), so re-measure with analyze_mix and adjust the track fader.

### Dish Soap Tremolo

**Type:** Audio effect (stereo) for an insert. Tempo-syncs with `Sync` On and `Division`.

**Sound:** Rhythmic volume or pan motion with no pitch change. "Tremolo" mode pulses the volume between full and (1 - `Depth`): a sine at 4-6 Hz gives the warm throb of a vintage amp, "Square" chops the sound into gated stutters. "Auto-pan" mode sweeps the sound between left and right instead. `Shape` sets the pulse feel (Sine smooth, Triangle even, Saw ramps, Square choppy), `Smooth` rounds hard edges to avoid clicks, and in Tremolo mode `Phase` 0.5 makes the pulse alternate between speakers.

**Good for:** surf and vintage amp guitar, electric piano, trance-gated pads and chords, helicopter effects, auto-panned hats and percussion, ambient movement.

**Playing it:** Insert after the instrument or amp and before delay and reverb, so echoes and tails are not chopped. Synced: `Sync` On with `Division` "1/8" for eighth pulses, "1/16" for stutter, "1/4" for a slow pulse or pan, "1/8T" for a triplet shuffle; one cycle lasts one division.

**Key parameters:**
- `Mode` (Tremolo/Auto-pan) - volume or pan motion.
- `Sync` (Off/On) - On uses `Division` instead of `Rate`.
- `Division` (1/1 to 1/16T) - cycle length; "." dotted, "T" triplet.
- `Rate` (0.1-20 Hz) - free speed; 4-7 amp tremolo, 0.3-1 slow pan.
- `Depth` (0-1) - 0.3-0.5 gentle, 1.0 full chop or hard pan.
- `Shape` (Sine/Triangle/Saw/Square) - pulse shape.
- `Smooth` (0-1) - edge rounding up to 30 ms; 0.05-0.15 with Square.
- `Phase` (0-0.5) - right-channel offset (Tremolo mode only).

**Programs to start from:** 14 programs.
- "Vintage Amp" - 5.5 Hz gentle throb.
- "Surf" - 6.5 Hz deeper throb.
- "Stereo Trem" - left and right alternate.
- "Choppy 1/8" - synced 1/8 square gate.
- "Sixteenth Stutter" - synced 1/16 gate.
- "Pad Pulse" - slow 1 Hz swell.
- "Sawtooth Fade" - synced 1/8 saw pulses.
- "Quarter Pan" - synced 1/4 auto-pan.
- "Helicopter" - synced 1/16 square pan.

**Level:** No output parameter. Tremolo only lowers level (a sine averages 1 - `Depth`/2, about -6 dB at `Depth` 1) and Auto-pan is about 3 dB down at centre; make up with the track fader.

**Watch out for:** With `Sync` On and the song playing, the pulses follow the song position, so they fall in the same place in every bar wherever playback starts or loops; with `Sync` Off (or stopped) the LFO runs freely.

### Dish Soap Rotary

**Type:** Audio effect for an insert. Stereo out, but the input is summed to mono first, like a real speaker cabinet. Reports 3 ms latency, which the app compensates.

**Sound:** A modelled rotating-speaker cabinet: the input is split at `Crossover` into a spinning treble horn and a spinning bass drum, each adding pitch wobble (`Doppler`) and volume swirl, picked up by two virtual mics, with optional cabinet overdrive and room. "Chorale" spins slowly (horn about 0.7 turns per second) for a gentle swirl; "Tremolo" spins fast (horn about 6.3) for the urgent warble of gospel and rock organ; "Brake" coasts the rotors to a stop for a static cabinet tone. Changing mode ramps the speed over a second or two (`Rotor Inertia`): the classic organ speed-up and slow-down.

**Good for:** tonewheel organ in jazz, gospel, rock and blues, electric piano, clean or psychedelic guitar, 60s-style vocals.

**Playing it:** Insert right after an organ or keys instrument, before reverb. `Mix` defaults to 1.0 (fully through the speaker); it is not a return effect. Dish Soap Organ has its own rotary speaker, so use one or the other. For speed changes automate `Rotor Mode` between "Chorale" and "Tremolo" with set_automation; the inertia supplies the ramp.

**Key parameters:**
- `Rotor Mode` (Brake/Chorale/Tremolo) - rotor speed.
- `Speed Trim` (0.5-1.5) - scales both speeds.
- `Rotor Inertia` (0.1-1) - 0.3 snappy, 0.9 slow ramp.
- `Doppler` (0-1) - pitch wobble; 0.5-0.8 typical.
- `Mic Distance` (0.15-3) - close is intense, far is gentler.
- `Cabinet Drive` (0-1) - growl; 0.5-0.7 for rock.
- `Stereo Width` (0-1) - 0 mono, 1 wide.
- `Output` (-18 to +6 dB) - output level.

**Programs to start from:** 24 programs.
- "Warm Chorale" - slow and warm.
- "Wide Chorale" - slow and wide.
- "Classic Tremolo" - standard fast.
- "Fast Gospel" - faster, louder horn.
- "Rock Cabinet" - fast, overdriven.
- "Brake Slowdown" - rotors slow to a stop.
- "Distant Chapel" - slow, far mics, roomy.
- "Mono Leslie" - fast, mono.

**Level:** `Output` (dB). Programs range from +1.6 dB ("Chorale Shimmer") to -14.6 dB ("Rotor Storm"); driven ones sit around -8 to -11 dB. Check with analyze_mix after switching.

**Watch out for:** The rotors start from standstill whenever the plug-in is prepared (a new instance, and each render, which resets effects), so the first second or two spins up; "Brake" programs only slow rotors that were already turning.

### Dish Soap Distortion

**Type:** Audio effect. Stereo insert on a track, bus or return. No MIDI or sidechain.

**Sound:** A waveshaping distortion run at 4x oversampling, so even heavy settings stay fairly free of aliasing fizz. `Type` sets the character: Soft is smooth, tube-like saturation (warmth up to overdrive); Hard is a brittle digital clip that becomes buzzy fuzz at high Drive; Fold is a wavefolder with metallic, octave-like overtones; Sine is a smooth shaper that also folds when pushed. Louder input distorts more, so on Soft at moderate Drive the playing dynamics come through. `Bias` makes the curve lopsided (even harmonics, a warmer or rougher edge) and `Tone` tilts the result darker or brighter.

**Good for:** warming synths and vocals, drum and bus crunch, distorted bass, fuzz and metal leads, industrial textures.

**Playing it:** Insert it early in the source's chain, before EQ, delay, reverb and any compressor. On bass and drums, blend it in parallel with `Mix` 0.4-0.7 to keep the low end and punch.

**Key parameters:**
- `Drive` (0-36 dB) - 4-8 subtle colour, 12-22 crunch, 28+ fuzz.
- `Type` (Soft, Hard, Fold, Sine) - the curve.
- `Bias` (-1 to 1) - 0.1-0.3 adds warmth; higher is rougher.
- `Tone` (0-1) - tilt of up to ±9 dB around 700 Hz-2 kHz; 0.5 is flat.
- `Mix` (0-1) - parallel blend.
- `Level` (-24 to +6 dB) - output trim.

**Programs to start from:**
- "Tape Saturate" - barely-there warmth.
- "Warm Drive" - gentle saturation for synths and vocals.
- "Console Push" - subtle colour for buses.
- "Crunch" / "Overdrive" - guitar-style grit.
- "Bass Growl" - darker drive at 70% mix that keeps the low end.
- "Drum Crunch" - Sine shaper at 60% mix.
- "Parallel Grit" - hard clip blended at 45%.
- "Fuzz Wall" / "Metal Gain" - hard clip, close to a square wave.
- "Octave Fold" / "Ring Fold" - metallic wavefolding.

**Level:** `Level` (dB). The shaper's output is capped near full scale, so more Drive means a denser, louder sound. Programs offset this, from 0 dB ("Init", "Tape Saturate") down to -8 dB ("Metal Gain") and -9 dB ("Velcro Fuzz"). A song test measured a saw synth through "Metal Gain" at -7.2 LUFS alone. Check with analyze_mix and lower `Level` before the fader.

**Watch out for:** `Tone` also shapes the dry part of the blend, so `Mix` 0 is only clean at Tone 0.5. Oversampling adds a small, compensated latency.

### Dish Soap Amp

**Type:** Audio effect (mono or stereo). Insert after Dish Soap Guitar or on a guitar or bass track. No MIDI or sidechain.

**Sound:** A full guitar rig: pedals, oversampled preamp, tone stack, sagging power amp, modelled cabinet and mic, room and reverb. `Channel`: Clean (least gain, brightest), Vintage (warm, lopsided breakup), Modern (more gain, tight lows, focused mids), Fuzz (most gain, darkest). `Cabinet`: 1x12 American-style combo, 2x12 British combo, 4x12 British stack (darkest, most mid-scooped); Off is a raw, fizzy direct sound. `Mic`: Close brightest, Edge softer, Room darker and fuller. Low-gain settings follow picking dynamics.

**Good for:** clean funk and jazz, blues and rock crunch, metal, doom, driven bass.

**Playing it:** Put it before EQ and reverb. Four pedal slots (`Pedal 1 Type` to `Pedal 4 Type`) run in front of the amp or in its FX loop. For tight metal, raise `Low Tightness` before adding `Drive`.

**Key parameters:**
- `Drive` (0-40 dB) - 5-8 clean, 16-23 crunch, 27-36 high gain.
- `Bass`, `Mid`, `Treble` (±12 dB), `Presence` (-6 to +10 dB).
- `Low Tightness` (0-1) - trims lows before distortion for tight palm mutes.
- `Gate` (-80 = off), `Gate Mode` Tight Metal for abrupt stops.
- `Cabinet High Cut` (2500-20000 Hz) - removes fizz.

**Programs to start from:**
- "Clean Combo" / "Jazz Clean" - clean 1x12.
- "Blues Breakup" - touch-sensitive breakup.
- "Classic Crunch" - 4x12 rock crunch.
- "Lead: Singing Vintage" - sustaining lead.
- "Metal: Iron Rhythm" / "Metal: Dry Djent" - balanced or abrupt metal rhythm.
- "Doom Fuzz" - heavy fuzz.
- "Bass Amp" / "Bass: Modern Grind" - clean or driven bass.

**Level:** `Level` (-24 to +6 dB) plus `Cabinet Level` (±12 dB). Program Levels (+6 dB on cleans to -21.3 dB on "Rig: Doom Floor") offset their drive: with the bundled Guitar as input, the project's audition tool measured all 48 programs within 3.1 dB RMS of each other and of the dry guitar, including "Direct (no cab)" (Level -8 dB, flagged in a song test). Cleans follow input level and high-gain programs barely do, so other sources shift the balance. Check with analyze_mix; give cleans more with `Cabinet Level`.

**Watch out for:** A newly added Amp lists "Clean Combo" but plays its defaults (Vintage, Drive 16, 4x12, Level -6), a crunch; call set_plugin_program. `Cabinet Source` User IR needs a file the user loads in the plug-in window.

### Dish Soap BitCrush

**Type:** Audio effect. Stereo insert on a track, bus or return. No MIDI or sidechain.

**Sound:** Digital degradation. `Bits` rounds the waveform to fewer amplitude steps: grainy at 10-12 bits, a harsh, buzzy, square-ish tone at 2-6. `Rate` resamples at a lower rate with no anti-alias filter, adding metallic, inharmonic aliasing and a stepped, old-sampler or video-game sound. A resonant low-pass after the crusher (`Filter`, `Resonance`) tames the fizz or adds a whistling peak, and `Noise` adds hiss. It ranges from subtle 12-bit grit to completely destroyed. Quiet material degrades most: at low Bits, soft tails and reverb decays round down to silence.

**Good for:** lo-fi hip-hop drums, chiptune and 8-bit leads, retro sampler textures, aggressive electronic percussion, parallel grit on drum buses.

**Playing it:** Insert it on the source or a drum bus; with `Mix` 0.3-0.5 it is parallel dirt. Put it before reverb and delay to keep their tails clean, or after them for a fully lo-fi wash.

**Key parameters:**
- `Bits` (1-16) - 12-14 subtle grit, 8 classic 8-bit, 4 or less harsh buzz.
- `Rate` (250-48000 Hz) - 22-26 kHz vintage-sampler dulling, 8-12 kHz strong aliasing, below 6 kHz heavy steps.
- `Filter` (200-20000 Hz) - low-pass after the crusher; 8-12 kHz softens aliasing.
- `Resonance` (0.40-8.00) - resonance; above about 2 it whistles.
- `Noise` (0-1) - hiss; 0.03 is faint, 0.25 and up obvious.
- `Mix` (0-1) and `Level` (-24 to +6 dB).

**Programs to start from:**
- "12-Bit Sampler" - classic vintage-sampler grit.
- "Console Grit" - mild 14-bit colour.
- "8-Bit" - plain 8-bit at full bandwidth.
- "Chiptune" - 4-bit at 16 kHz, game-console buzz.
- "Vinyl Lo-Fi" - dull, with heavy hiss.
- "Telephone" / "AM Radio" - narrow, aliased and hissy.
- "Underwater" - very dark, resonant 1.8 kHz low-pass.
- "Destroyed" - 2-bit, close to noise.
- "Parallel Dirt" - 5-bit crush blended at 35%.

**Level:** `Level` (dB). Programs sit at 0 dB except "Destroyed" (-3), "Chiptune" (-2) and "Tape Hiss" (-1). Low `Filter` settings lose noticeable level; check with analyze_mix and trim with `Level`.

**Watch out for:** `Noise` rides on the input and dies away within half a second after it stops, so gaps stay silent. "Telephone" and "AM Radio" keep the bass, so add an EQ high-pass for a real phone sound.

### Dish Soap Tape Machine

**Type:** Audio effect. Stereo insert on a track, bus or the master. No MIDI or sidechain.

**Sound:** An analog tape recorder: magnetic saturation, soft tape compression, a low-frequency head bump, high-frequency loss, wow and flutter, hiss, and optional damage (dropouts, splice thumps). Gentle settings give glue, rounder transients and a warmer low end; heavy settings give warbly, dull, worn-out cassette and archive-film sounds. `Tape Formulation`: Studio clean and quiet, Ferric harder and darker, Chrome cleanest and brightest, Cassette hardest, dullest and hissiest. `Tape Speed` 30 ips is airy with a tight 52 Hz bump; 7.5 ips is dark with a fat bump near 108 Hz. Louder input saturates more.

**Good for:** mix-bus and master glue, drum-bus saturation, warming bass and vocals, lo-fi and vaporwave, nostalgic cassette or documentary textures.

**Playing it:** On a bus or the master for glue (before the limiter), on single tracks for colour, or as a creative insert with the damage programs.

**Key parameters:**
- `Input` (-18 to +12 dB) - level into the tape; more saturates more.
- `Record Drive` (0-1) - 0.2-0.4 glue, 0.5+ obvious saturation.
- `Head Bump` (0-1) - low-end bump at the speed's frequency.
- `Tape Wear` (0-1) - dulls highs and deepens wobble; above 0.5 sounds worn.
- `Wow` / `Flutter` (0-1) - slow pitch drift / fast wobble; under 0.1 is subtle.
- `Hiss`, `Dropouts`, `Splice Damage` (0-1) - noise and damage.
- `Mix` (0-1), `Output` (-18 to +6 dB).

**Programs to start from:**
- "Studio Master" - nearly transparent 30 ips, no hiss.
- "Two Inch Glue" - classic bus glue.
- "Drum Bus Iron" - driven ferric drums.
- "Vocal Polish" - chrome sheen at 82% mix.
- "Hot Print" - heavily saturated.
- "Mix Cassette" - cassette colour, light wobble.
- "Seasick Reel" - strong wow.
- "Old Documentary" / "Dusty Archive" - worn, hissy, damaged.
- "Broken Walkman" - extreme lo-fi.

**Level:** `Output` (dB). Programs set it from -5.5 dB ("Hot Print") to +2.7 dB ("Ghost Transfer") to offset their drive; output is soft-limited just below 0 dBFS. Compare with analyze_mix and adjust `Input` and `Output` together.

**Watch out for:** `Hiss` and splice thumps ride on the input and die away within half a second after it stops, so silent passages stay silent; under the music, the worn programs are clearly hissy. For clean material use "Studio Master" or "Thirty IPS Air" (no hiss) or set `Hiss` to 0. It adds 6 ms latency (compensated).

### Dish Soap Radio

**Type:** Audio effect. Stereo insert; every `Model` except FM and Custom sums to mono. No MIDI or sidechain.

**Sound:** Puts audio through a simulated radio or comms device: a band-pass, drive, heavy compression and receiver artifacts (hiss, static crackle, mains hum, fading, an off-station whistle, a squelch gate). `Model` sets the built-in character: FM is cleanest; AM adds mild drive and fading; CB and Walkie-Talkie are heavily saturated and squashed; Shortwave fades and whistles most; Intercom is driven and compressed; Custom adds nothing beyond the knobs. Noise follows the input: it plays only while signal is present (above about -80 dBFS, quiet tails included) and fades out within about half a second after it stops. At `Noise` and `Static` 0 it adds no hiss or static; the model's own floor comes in over the first 5% of each knob.

**Good for:** telephone and radio vocals, on-the-radio intros, walkie-talkie effects, film dialogue.

**Playing it:** Insert on a vocal, lead or submix. Automate `Mix` or bypass for a radio intro before the full band enters.

**Key parameters:**
- `Model` (AM, FM, CB, Walkie-Talkie, Shortwave, Intercom, Custom).
- `Low Cut` (20-2200 Hz), `High Cut` (1000-20000 Hz) - about 300-400 Hz and 3-3.5 kHz for a phone or walkie sound.
- `Drive`, `Compression` (0-1) - on top of the model's built-in amount.
- `Noise`, `Static` (0-1) - hiss and crackle; 0.05 gives the model's own level.
- `Hum`, `Flutter`, `Distance` (0-1) - hum, wobble, weak-signal fading.
- `Squelch` (0-1) - gate that cuts the output when the signal falls quiet.
- `Tuning` (-1 to 1) - off-station whistle; 0 for none.

**Programs to start from:**
- "Clean FM" - light broadcast colour, stereo.
- "Vintage Broadcast" - warm old-time AM.
- "Walkie Talkie" / "CB Cab" - squashed, crunchy comms with squelch.
- "Police Scanner" - tight squelch.
- "Shortwave Fade" / "Distant Signal" - fading, whistling, noisy.
- "Parallel Radio" - walkie colour at 38% mix.

**Level:** `Output` (-24 to +12 dB). Programs sit at 0 dB except "CB Cab" and "Broken Tuner" (-3) and "Walkie Talkie" (-2). Narrow bands sound thinner and quieter; check with analyze_mix and adjust `Output`.

**Watch out for:** Choosing a `Model` does not change `Low Cut`/`High Cut` (80 Hz and 15 kHz by default); set the band or start from a program. `Squelch` cuts phrase ends and quiet words. Hiss after the input stops suggests an older plug-in build is loaded.

### Dish Soap Ring Mod

**Type:** Audio effect. Stereo insert. No MIDI or sidechain; its carrier is internal and does not follow the notes.

**Sound:** In Ring mode the input is multiplied by an internal carrier wave, so each note is replaced by sum and difference frequencies. Around 100-300 Hz this gives hollow robot voices, around 500-1500 Hz clangorous bells, at 30-60 Hz a growly sub buzz, and below about 20 Hz plain tremolo. Square and saw carriers are harsher and buzzier than sine. Shift Up and Shift Down are a frequency shifter: every partial moves by the same number of Hz, which makes pitched material inharmonic and metallic, while a shift of a few Hz gives slow phasing and beating. Because the carrier stays at one frequency, each note comes out detuned differently; tuning `Frequency` to the song's root note keeps more of the result harmonic.

**Good for:** robot voices, metallic percussion, bell tones from synths, sci-fi effects, experimental guitar, sound design.

**Playing it:** Insert it on the source. `Mix` 0.2-0.5 adds shimmer while the original pitch stays audible; at full wet the original is replaced. Put reverb after it.

**Key parameters:**
- `Mode` (Ring, Shift Up, Shift Down).
- `Frequency` (1-4000 Hz) - carrier frequency, or the shift amount.
- `Shape` (Sine, Triangle, Saw, Square) - carrier wave in Ring mode; Sine is the smoothest.
- `LFO Rate` (0-20 Hz) and `LFO Depth` (0-1) - sweep the carrier by up to plus or minus its own frequency for wobbles and alien sweeps.
- `Spread` (0-1) - offsets the right channel's carrier for stereo movement.
- `Tone` (500-18000 Hz) - low-pass on the effect to soften harsh sidebands.
- `Mix` (0-1) - dry/wet blend.

**Programs to start from:**
- "Robot" - 250 Hz sine at full wet, the classic robot voice.
- "Bell" - 800 Hz at 60% mix.
- "Shimmer" - subtle 1.2 kHz at 25% mix.
- "Sub Growl" - 40 Hz, thick growl.
- "Tremolo-ish" - 8 Hz amplitude wobble.
- "Saw Metal" / "Square Buzz" - aggressive and harsh.
- "Alien Sweep" - LFO-swept triangle carrier.
- "Clang Down" - downward shift, clangorous.
- "Slight Detune" - 8 Hz upward shift at 50% mix, slow beating.

**Level:** It has no output-level parameter. Turn it down with `Mix`, the track fader or a following plug-in. At full wet, a sine carrier roughly halves the signal's power (about -3 dB), while a square carrier keeps it. Check with analyze_mix.

### Dish Soap Glitch

**Type:** Audio effect. Stereo insert. No MIDI or sidechain; it follows the song tempo and position.

**Sound:** Keeps the last few seconds of input and, on the steps of a pattern, replaces or colours the signal. Between events the input passes through unchanged, so it sounds like edits, not a constant effect. Eleven effects, each a lane of the pattern: `Stutter` (repeats the start of the step), `Reverse` (plays what came just before, backwards), `Scatter` (jumps to slices from earlier), `Tape Stop` (slows to a halt), `Gate` (chops into bursts), `Chaos` (switches on one to three other effects for you), `Repitch` (replays higher or lower), `Crush` (bit depth and sample rate), `Filter Sweep` (a low-pass that closes or opens), `Freeze` (holds a tiny grain as a buzzing tone) and `Shuffle` (plays the step before in another order). Effects on the same step stack: Stutter with Crush gives crushed repeats. Of Stutter, Scatter, Shuffle and Freeze only one plays at a time (Freeze wins, then Stutter, Shuffle, Scatter); Reverse, Repitch and Tape Stop change how that one is read; Gate, Crush and Filter Sweep colour whatever plays.

**Good for:** EDM and IDM edits, drum fills, vocal chops, transitions, broken-signal sound design.

**Playing it:** Insert on drums, a vocal or a bus. The pattern is locked to the song position: `Step` (1/4, 1/8, 1/16, 1/32, 1/8T, 1/16T) is the length of one step and `Length` (1-16) is how many steps before it loops. Each lane has a `... Steps` parameter: set it with `text`, sixteen characters, first step on the left, `x` on and `-` off (`"------xx--------"` is steps 7 and 8). Steps side by side in one lane are one longer event, not separate ones: four Tape Stop steps are one stop over a quarter note, and a Stutter run keeps repeating the slice it started with. Each lane's `... Chance` (0-100%) is how often its events play. With `Play` set to Random the steps are ignored and a pattern is rolled instead: `Random Amount` sets how busy it is and each lane's Chance how often that effect is picked (0% keeps it out). Every random choice is decided by the song position, so the same place in the song always gets the same edits and an export matches playback.

**Key parameters:**
- `Play` (Pattern, Random), `Step`, `Length`, `Random Amount`.
- Per lane: `Stutter Steps`, `Reverse Steps`, `Scatter Steps`, `Tape Stop Steps`, `Gate Steps`, `Chaos Steps`, `Repitch Steps`, `Crush Steps`, `Filter Sweep Steps`, `Freeze Steps`, `Shuffle Steps`, and the same names ending in `Chance`.
- `Stutter Repeats` (2-16 per step), `Stutter Pitch Slide` (up to an octave either way by the last repeat), `Stutter Fade`.
- `Reverse Length` (1/4 step to 4 steps per reversed chunk), `Reverse Swell`.
- `Scatter Reach` (how far back), `Scatter Slices` (per step), `Scatter Backwards` (chance a slice is reversed).
- `Tape Stop Time` (share of the event spent stopping), `Tape Stop Spin Back`.
- `Gate Chops` (per step), `Gate Width`, `Gate Softness`.
- `Chaos Wildness` (how many effects a chaos step picks).
- `Repitch Semitones` (-24 to +24), `Repitch Glide`.
- `Crush Bits` (2-16), `Crush Rate Cut`.
- `Filter Direction` (Close 100% to Open 100%), `Filter Resonance`.
- `Freeze Grain` (5-100 ms), `Freeze Pitch Drift`.
- `Shuffle Slices` (per step), `Shuffle Order` (1-8).
- `Mix`, `Output`.

**Programs to start from:**
- "Starter" - what a new Glitch loads: a stutter, one reverse and a gate in a 16-step bar.
- "Empty" - the blank grid.
- "Beat Repeat" / "Drum Fill" - stutters at the end of the half bar and the bar.
- "Reverse Cuts" - reversed eighths.
- "Vinyl Stop" - a tape stop over the last beat.
- "Scatter Shots" / "Vocal Fracture" - scattered and repitched chops.
- "Circuit" / "Minimal" / "Data Mosh" - mixed patterns from sparse to dense.
- "Bit Rot" / "Filter Dive" / "Freeze Frame" / "Shuffle Deck" / "Pitch Ladder" - one each for the colour and pitch effects.
- "Subtle Edits" / "Destroyed Buffer" - Random, light and extreme.

**Level:** `Output` (-24 to +12 dB). Most programs are at 0 dB; "Destroyed Buffer" (-4) and "Data Mosh" (-2) are turned down. Level only changes during events; measure a whole section with analyze_mix. A resonant Filter Sweep can peak above its input.

**Watch out for:** The editor's "Hold to glitch" pad is not a parameter and cannot be automated; place steps instead. A session saved with the first version of Glitch (one shared set of dials) is translated to the nearest pattern when it loads and may not sound identical. With the transport stopped the pattern keeps its own time.

### Dish Soap Granulator

**Type:** Audio effect. Stereo insert or return. No MIDI or sidechain.

**Sound:** Records the last 8 seconds of input and plays it back as many short, overlapping grains, each from a slightly random place and stereo position, optionally pitched or reversed. Small grains (10-60 ms) at high density give glittery, buzzy or crystalline textures; large grains (200-450 ms) give soft, smeared clouds and pad-like washes. Grains read material from up to several seconds back, so the cloud lags behind the source and blurs its rhythm. Pitch +12 or +7 gives octave or fifth shimmer; negative pitch gives dark, submerged beds.

**Good for:** ambient pads from any source, vocal and guitar shimmer, cinematic textures, transitions.

**Playing it:** Insert with `Mix` 0.5-0.8, or put it on a return at Mix 1 to add a cloud behind a dry part. Automate `Freeze` On to hold a moment as a drone.

**Key parameters:**
- `Grain Size` (8-500 ms).
- `Density` (1-80 grains per second).
- `Memory Position` (0-1) - how far back grains read: 0 is about 25 ms (nearly live), 1 about 7.6 s.
- `Position Spray` (0-1) - random spread of the read point (up to about ±1.8 s).
- `Pitch` (±24 semitones), `Pitch Drift` (0-1, random up to ±12).
- `Reverse Chance` (0-1).
- `Feedback` (0-0.92) - feeds the cloud back into memory so it builds.
- `Texture Smooth` (0-1) - low-pass from 18 kHz down to about 1 kHz; `Grain Window` Hann, Tukey (punchier) or Gaussian (softest).

**Programs to start from:**
- "Soft Focus" - gentle blur.
- "Velvet Cloud" - dark, large-grain cloud.
- "Octave Mist" / "Fifth Dimension" - octave or fifth shimmer.
- "Glass Rain" - small, high, sparkly grains.
- "Breathing Pad" - long grains with heavy feedback.
- "Percussion Dust" - tiny grains for drums.
- "Low Orbit" / "Submerged Reverse" - octave-down beds.
- "Disintegrate" - extreme, broken.

**Level:** `Output` (-24 to +6 dB, default -1.5). Programs range from -6.0 dB ("Tape Confetti") to +2.6 dB ("Submerged Reverse"); output is soft-limited just below 0 dBFS. High `Feedback` builds level; check with analyze_mix.

**Watch out for:** It keeps sounding after the input stops, for roughly the `Memory Position` delay (up to about 8 s, longer with Feedback), and indefinitely with Freeze. No program turns Freeze on, "Frozen Choir" included. The frozen buffer is not saved with the project, so trigger Freeze by automation or bounce the result.

### Dish Soap Resonator

**Type:** Audio effect with MIDI input. On a MIDI track it also follows that track's notes. No sidechain.

**Sound:** A bank of tuned resonators that the input sets ringing, like a piano with the pedal down, a pipe, a metal plate or a bell. `Material`: String (full harmonic series, warm), Tube (odd harmonics, hollow, woody), Plate (inharmonic, metallic), Bell (bell partials, longest ring). Drums become pitched, ringing tones; sustained sources gain a singing, chordal halo. Without MIDI it rings `Root Note` plus `Idle Harmony` (up to three notes). MIDI notes retune it (up to 8 at once) and pluck it, so it sounds even with silent input; velocity sets each note's level.

**Good for:** tuning drums to the key, bell and metal textures, drones, string-like halos, cinematic hits.

**Playing it:** Insert it with `Mix` 0.3-0.7. Set `Root Note` and `Idle Harmony` to the song's key, or on a MIDI track write held notes to play chords through it; released notes fade in about 1.5 s unless the sustain pedal is down.

**Key parameters:**
- `Material` (String, Tube, Plate, Bell).
- `Root Note` (24-84), `Idle Harmony` (Unison, Fifth, Major, Minor, Suspended, Octaves, Cluster).
- `Decay` (0.1-20 s) - 2-5 s musical, 10+ s drones.
- `Inharmonicity` (0-1) - stretches the partials; strongest on Plate and Bell.
- `Transient Exciter` (0-1) - near 1 rings only on attacks (drums); near 0 the whole sound drives it.
- `Body Size` (0-1) - tone, not pitch: higher is fuller and darker, lower thinner.

**Programs to start from:**
- "Silk Strings" - soft string halo in octaves.
- "Cello Body" - dark, low string major chord.
- "Drum Harmonizer" - tunes drum hits to a major chord.
- "Steel Halo" / "Kitchen Lid" - metallic plate.
- "Temple Bell" / "Glass Chimes" - bells.
- "Vocal Cathedral" - long minor tube wash.
- "Frozen Monument" - 20 s plate drone.

**Level:** `Output` (-18 to +6 dB). The ringing is soft-saturated, so it cannot get very loud; programs compensate from -9.5 dB ("Dark Plate") up to the +6 dB maximum on low-mix programs such as "Glass Chimes". Check with analyze_mix.

**Watch out for:** A new instance starts on "Init" (Output -9 dB). It rings at `Root Note` and `Idle Harmony` whether or not they suit the song, so set them to its key.

### Dish Soap Spectral Melt

**Type:** Audio effect. Stereo insert or return, with an optional sidechain input used only by `Cross Synthesis`. No MIDI.

**Sound:** Splits the sound into its frequency spectrum and reshapes it. `Spectral Blur` smears each frequency over time, so notes melt into a sustained, reverb-like wash; `Freeze` holds the current spectrum as an endless drone; `Bin Shift` moves every frequency by the same number of Hz (inharmonic, metallic); `Harmonic Stretch` scales them (0.5 is about an octave down, 2.0 an octave up, with a ghostly smear); a vowel-like filter moves with `Formant Shift` and sways with `Formant Motion` for talking, wah-like sweeps; `Phase Smear` makes it diffuse and noisy; `Spectral Feedback` sustains and blooms. Results range from soft blur to fully dissolved.

**Good for:** ambient and drone textures, pad smears, frozen vocal beds, cinematic transitions, alien voices.

**Playing it:** Insert with `Mix` 0.5-0.9, or on a return. Automate `Freeze` On over a held note to build a drone. `Cross Synthesis` imposes a sidechain track's spectrum on the input; the user must pick that track with the SC button in Dish Soap's Devices panel (no agent tool sets it), and without one Cross Synthesis does nothing.

**Key parameters:**
- `Spectral Blur` (0-1) - 0.2 slight, 0.6 and up a long wash.
- `Freeze` (Off, On).
- `Bin Shift` (±48 bins, about ±1 kHz) - inharmonic shift.
- `Harmonic Stretch` (0.5-2.0).
- `Formant Shift` (±24 semitones), `Formant Motion` (0-1) at `Motion Rate` (0.02-4 Hz).
- `Spectral Feedback` (0-0.94) - sustain and bloom.
- `Stereo Melt` (0-1) - offsets left and right for width.

**Programs to start from:**
- "Warm Blur" - soft smear, darker vowel.
- "Slow Aurora" - long, slowly moving wash.
- "Phase Fog" - diffuse and cloudy.
- "Harmonic Taffy" - stretched upward.
- "Formant River" / "Talking Glass" - vowel motion.
- "Infinite Tint" / "Frozen Vowels" - frozen drones.
- "Submerged Bins" / "Downpour" - shifted down, dark.
- "Total Dissolution" - extreme.

**Level:** `Output` (-18 to +6 dB). The effect matches its energy to the input, so programs stay fairly close; Output runs from -5 dB ("Bin Elevator") to +6 dB ("Warm Blur", "Formant River"). Check with analyze_mix.

**Watch out for:** 2048 samples of latency (about 46 ms at 44.1 kHz), compensated by Dish Soap. Freeze has an endless tail, and its captured sound is not saved with the project. "Sidechain Skin", "Cross Choir", "Cross Percussion" and "Liquid Transmitter" rely on a sidechain.

### Dish Soap Vocoder

**Type:** Audio effect with MIDI input and an optional sidechain. Its audio input is the modulator (the voice).

**Sound:** A classic channel vocoder (8-24 bands): it measures the input's changing spectrum and imposes it on a carrier, so speech or singing plays a synth: robot voices, talkbox-like leads, whispers, choirs. With `Carrier` Internal, the carrier is a saw/pulse synth played polyphonically (up to 8 notes) by MIDI notes; with none held it drones on `Drone Note`. With `Carrier` Sidechain, another track is the carrier. `Consonants` mixes in the input's highs so S and T sounds stay intelligible.

**Good for:** robot vocals, talkbox-style leads, choir pads, vocoded drums.

**Playing it:** Feed it a vocal, speech or drums. MIDI reaches it only from notes on its own MIDI track (after the track's MIDI effects), and there the modulator is that track's instrument. On an audio track, such as an imported vocal, the internal carrier just drones: automate `Drone Note` (24-72) for a one-note-at-a-time melody. For chords under a vocal, use `Carrier` Sidechain and ask the user to pick the carrier track with the SC button in Dish Soap's Devices panel (no agent tool sets it).

**Key parameters:**
- `Carrier` (Internal, Sidechain).
- `Bands` (8, 12, 16, 24) - 16-24 for intelligible speech.
- `Attack` (0.5-100 ms), `Release` (10-600 ms) - short for crisp talking, long for choirs.
- `Formant` (±12) - shifts the carrier bands; negative sounds bigger and darker.
- `Consonants` (0-1) - 0.2-0.4 for clarity.
- `Sensitivity` (-18 to +18 dB) - analysis input gain.
- `Carrier Wave` (Saw, Pulse, Blend), `Carrier Noise` (0-0.5) for whisper.

**Programs to start from:**
- "Classic Robot" - 16 bands, A2 drone.
- "Wide Choir" - smooth and wide, 24 bands.
- "Deep Machine" - dark, low saw drone.
- "Bright Talkbox" - fast and bright.
- "Whisper Synth" - noisy pulse carrier, breathy.
- "Parallel Voice" - 55% mix, keeps the real voice.
- "External Chords" / "External Air" - need a sidechain carrier.

**Level:** `Output` (-24 to +12 dB). Output follows input level times carrier level, so a quiet input or a quiet sidechain track gives a quiet result; raise `Sensitivity` first, then `Output`. Programs sit at 0 dB except "Deep Machine" (+2). Check with analyze_mix.

**Watch out for:** With `Carrier` Sidechain and no sidechain routed (both External programs included) there is no carrier, and little more than the `Consonants` hiss comes through.

### Dish Soap Harmonizer

**Type:** Audio effect. Stereo insert. No MIDI, no sidechain and no key or scale setting.

**Sound:** Adds up to four pitch-shifted copies of the input over the dry signal, each at a fixed semitone interval with its own level, pan, formant and small delay. A high-quality phase-vocoder shifter (Signalsmith Stretch) keeps the original vowel character at formant 0, so octave doubles and close harmonies sound natural; formant offsets make voices chipmunk-small or giant. `Humanize` detunes each voice by a few cents and staggers it by a few milliseconds for a choir-like spread.

**Good for:** vocal doubles and harmonies, octave-thickened leads, power fifths, choir pads, creature voices.

**Playing it:** Insert on a dry, monophonic vocal or lead; it shifts everything it hears, reverb included. It does not detect pitch or follow a key: every note gets the same interval. Octaves (±12) always fit; a fifth (+7, -5) fits most scale notes; a third clashes on some (in C major, +4 above D gives F#). Pick intervals that suit the phrase, or automate `Voice 1 Interval` etc. per section.

**Key parameters:**
- `Voice 1 Interval` (-24 to +24 semitones), switched by `Voice 1 On`; the same for voices 2-4.
- `Voice 1 Level` (-60 to 0 dB), `Voice 1 Pan` (-1 to 1).
- `Voice 1 Delay` (0-60 ms) - 10-20 ms for a looser double.
- `Voice 1 Formant` (±12) - 0 keeps the natural voice.
- `Dry Level` (-60 to 0 dB) - -60 for harmonies only.
- `Humanize` (0-25) - up to ±25 cents and 9 ms of spread.
- `Width` (0-2), `Low Cut`, `High Cut` - harmony voices only.

**Programs to start from:**
- "Pop Thirds" - major third and fifth above, light.
- "Minor Stack" / "Major Stack" - triad plus seventh or octave.
- "Octave Doubler" - octave below and above.
- "Wide Fifths" - fifth below and above, wide.
- "Vocal Trio" - third and fifth with formant offsets and delays.
- "Air Choir" - fifth, octave and twelfth, bright.
- "Four Voice Wall" - big four-voice stack.
- "Parallel Subtle" - quiet minor thirds above and below.

**Level:** `Output` (-24 to +12 dB). Programs lower the dry and voice levels as they add voices, so the total stays close to the input level. Check with analyze_mix and trim `Output`.

**Watch out for:** About 32 ms of latency from the pitch shifter, reported so Dish Soap compensates.

### Dish Soap Looper

**Type:** Audio effect (stereo) for an insert, recording the audio passing through. Controlled by trigger parameters, not MIDI.

**Sound:** A live looper: it captures 1, 2, 4 or 8 bars of whatever reaches it and repeats it, optionally reversed, at half speed (an octave down), fading each pass (`Loop Decay`) or warped like worn tape (`Mutation`, `Tape Wow`, `Loop Tone`, `Tape Drive`). It makes no sound of its own; overdubs layer new input on top.

**Good for:** live-style build-ups, decaying layered loops, reversed or half-speed phrase echoes, ambient beds.

**Playing it:** A trigger fires when it changes from Off to On and must return to Off before firing again. `Record Trigger` (with `Quantized Start` On) starts on the next beat, stops by itself after `Loop Bars` (4 beats per bar), then plays the loop. `Play Trigger` and `Overdub Trigger` toggle; `Clear Trigger` erases. Agents can drive it reliably only with set_automation steps on the triggers (Off just before the beat, On at it, Off a beat later) during playback; set_plugin_parameter fires at an unpredictable moment, and no tool shows whether a loop is held. For plain repetition use duplicate_clip; use Looper for degrading, reversed or half-speed textures.

**Key parameters:**
- `Loop Bars` ("1", "2", "4", "8") - loop length.
- `Follow Host Tempo` (Off/On) - varispeeds the loop (pitch too) with tempo changes.
- `Reverse` / `Half Speed` (Off/On) - backwards / half speed.
- `Loop Level` (0-1) - how loud the loop plays. The input always passes through at its own level.
- `Loop Decay` (0.5-1) - 1 holds, 0.8-0.9 fades out.
- `Mutation` (0-1) - pitch and time warping.

**Programs to start from:** 24 programs; they set tone and behaviour, never audio.
- "Clean One Bar" - uncoloured.
- "Warm Tape Loop" - darker, saturated.
- "Half Time Bloom" - half speed.
- "Reverse Memory" - reversed.
- "Fripper Loop" - decaying, driven layers.
- "Mutation Heavy" - strong warping.

**Level:** `Output` (dB) scales everything, even the input when no loop plays; programs set -9.4 to +2 dB. `Record Input` trims what is recorded.

**Watch out for:** The loop is not tied to song position and keeps playing after the transport stops or its source is muted, with an endless tail (exports hit their cap); stop it with `Play Trigger` or erase it with `Clear Trigger`. Loading a program resets `Loop Bars` to "1". The loop is saved in the project.
