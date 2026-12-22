# Changelog

This file records notable user-facing changes to Dish Soap DAW. It is a curated
release history, not a transcript of every development commit.

Every release has its own section here, with its version and date. Work that
will be in the next release is added as it is finished: to the section marked
**forthcoming** while there is one, otherwise under **Unreleased**. The first
release has not been published yet.

## Unreleased

Nothing yet. Everything so far is part of 0.1.1.

## 0.1.1 alpha — forthcoming

Cross-platform alpha update with major instrument/amp revamps, mastering export,
hardware inserts, expanded MCP analysis, DSP/stability fixes, and Linux/PipeWire
startup audio recovery.

### Added

- **Mastering export, hardware inserts, edit groups, and DAWproject I/O:**
  true-peak limiting, LUFS metering/targeting, and TPDF dither in mix export;
  hardware I/O inserts; track edit groups; and `.dawproject` import/export.
- **MCP mix analysis stereo & phase checks:** `analyze_mix` now reports stereo
  correlation, stereo width, L/R balance, low-end phase check, and crest factor.
- **Inline MCP/agent bundled plugin guide:** `list_plugins` and
  `get_plugin_info` now expose descriptions, sound/usage tips, preset
  inventories, and drum note maps directly inline.
- **New boutique presets:** added 8 boutique rigs for Dish Soap Amp (presets
  `48–55`), 6 Studio/Metal/Acoustic presets for Dish Soap Guitar (`38–43`), and
  new presets across SubSynth, WaveTable, Keys, and Circuit.

### Changed

- **Dish Soap Circuit:** revamped into a circuit-bent toy keyboard playground
  with 7 toy voices, hardware circuit-bend parameters (clock starve, pitch sag,
  bit/bus corruption, filter chaos), and an interactive Body Contact pad.
- **Dish Soap Amp:** upgraded multi-topology 12AX7 preamp (asymmetric triode
  shaping, bounded dynamic grid shift, bright cap, inter-stage HPFs, 4th tight
  metal stage), 512-tap midband-normalized cabinet/mic IRs, FDN reverb with
  clean dry isolation, and level-matched rigs.
- **Dish Soap Guitar:** added linear RLC resonant pickup voicings (Humbucker /
  Single Coil), pluck bloom, fret/slide noise, shimmer, per-sample
  callback-invariant vibrato with CC1 mod-wheel support, and expanded Advanced
  drawer controls.
- **SubSynth, WaveTable, Keys & StarterContent:** added analog drive,
  oscillator drift, sub-oscillator, and stereo chorus to SubSynth and WaveTable;
  added Keys finishing FX and upgraded StarterContent drum kits.
- **Effects upgrades:** added TapeMachine ADAA antialiasing, plus Compressor,
  Limiter, and Imager utility/metering upgrades.

### Fixed

- **Linux/PipeWire startup audio device recovery:** added progressive fallback
  `(2, 16) -> (2, 2) -> (0, 2)` when ALSA capture fails (`-2 ENOENT`), automatic
  recovery from persisted empty `DEVICESETUP` XML without poisoning future
  launches, and a deferred single startup alert that never blocks the splash
  screen.
- **Audio engine, model, export, and UI reliability:** fixed overlapping MIDI
  notes canceling each other out, export fidelity issues, and shell/editor UI
  bugs.
- **CLAP hosting, sandbox, and agent validation:** fixed CLAP hosting edge
  cases, isolated plugin sandbox transport/worker reliability, and agent input
  validation.
- **Bundled plugin DSP and safety:** fixed parameter smoothers, MIDI FX, DSP
  edge cases, and audio-thread safety issues across the bundled plugin suite.

## 0.1.0 alpha — 2026-12-03

The first public release: an early alpha for Linux, macOS and Windows.

- **The DAW:** record, arrange, edit and mix audio and MIDI, with a timeline,
  a mixer, piano roll, drum grid and score, audio and vocal pitch editors, and
  the Dumpster for reusable clips.
- **59 bundled plug-ins:** 20 instruments, 35 effects and 4 MIDI effects, and
  support for your own VST3 and CLAP plug-ins (and Audio Units on macOS).
- **Dish Soap Audio:** a separate editor for single audio files.
- **What to expect:** Dish Soap has been used on Linux and macOS. The Windows
  version has not been used yet, and neither real MIDI hardware nor audio input
  devices have been tested on any system. Please report what you find.

### Added

These entries cover all the work up to this release. Some compare it with
earlier test builds, which were never published.

- Downloads for macOS (one for both Apple silicon and Intel Macs) and 64-bit
  Windows, beside the Linux AppImage and archive. They are not signed, so both
  systems warn about them; the release notes say how to open them.
- Audio performance tooltip with the active backend, device, sample rate,
  buffer size, device xruns, graph rendering mode, and plugin isolation
  preference. The CPU readout includes the full device callback load.
- Linux graph rendering falls back to the device thread when realtime worker
  scheduling is unavailable, and small dependency levels wake fewer workers.
- Cross-platform Dish Soap DAW for multitrack audio and MIDI recording,
  arranging, editing, routing, mixing, automation, and export.
- Separate Dish Soap Audio application for detailed audio-file editing and
  restoration workflows.
- VST3 and CLAP hosting, Audio Unit hosting on macOS, plug-in delay
  compensation, scanning helpers, optional isolation, and reusable device
  chains.
- A bundled suite of instruments, MIDI processors, and effects supplied as VST3
  plug-ins, including Guitar, Amp, Circuit, EQ, Compressor, creative processors,
  and mastering tools.
- Duck effect with external-sidechain compression, tempo-synchronized automatic
  ducking, and a programmable 1–16-step pattern.
- Piano-roll and drum-grid MIDI editing, independent and linked clip copies, and
  the Dumpster for reusable project clips.
- Project autosave and recovery, missing-media handling, offline mix and stem
  export, and undo/redo across project edits.
- MusicXML interchange, accessibility test coverage, packaged-startup checks,
  visual regression checks, and release-package verification.
- Agent access (off by default): with Settings > General > Agent
  access turned on, an MCP client on the same computer can read the project,
  measure the mix or single tracks, and make edits you can undo one call at a
  time: tracks of every kind, clips and notes, the mix and master fader,
  routing (outputs into buses and returns, sends), automation lanes, plug-ins
  and their programs, tempo, meter, key and markers. It can also move the
  playhead, set the loop and metronome, and start or stop playback. Saving,
  exporting and importing an audio file only happen when you confirm them in
  Dish Soap's own dialogs, and edits wait while a dialog or window such as
  Settings or Export is open. The `dishsoap-mcp` helper is installed beside
  the app. See docs/AGENT_ACCESS.md.
- Agent guide: a connected agent can read a built-in guide (`get_guide`) with
  step-by-step recipes for common requests (add reverb to a track, mix a song,
  make it louder, fix a muddy mix, start a song in a genre), advice for helping
  someone new to music production, and an entry for each of the 59 bundled
  plug-ins on what it sounds like, what it is good for, how to play it, its key
  parameters and programs; `get_plugin_info` includes the plug-in's entry. The
  guide is also in docs/AGENT_GUIDE.md.
- The AppImage starts the agent-access helper with `--dishsoap-mcp`, so MCP
  clients have a fixed command to run. docs/AGENT_ACCESS.md now explains what
  an agent can do and how to set up common MCP clients.
- Help > Report a bug opens the project's bug-report form on GitHub with the
  Dish Soap version, OS and audio settings already filled in; Help > Send
  feedback opens GitHub Discussions; Help > Copy system info copies the same
  details. Nothing is sent from the app, and no paths, user or device names
  are included.

- Chop to samples cuts an audio clip or file into slices. Open it from an
  audio clip's right-click menu or its editor's Slice menu, from a sample's
  right-click menu in the browser, or with File > Chop audio file into
  samples. It finds cuts at transients (with a sensitivity control), on a
  note grid, every few bars or in equal parts; cuts can be added, moved and
  removed by hand, and clicking a slice plays it. Ctrl+wheel, the + and -
  keys or the zoom buttons zoom in on the waveform for fine cuts. A clip is
  chopped as it sounds on the timeline, with its stretch and warp. Save
  slices writes them as numbered WAV files ("Loop 01.wav", "Loop 02.wav"...)
  to a folder you choose, by default Slices/<name> in the samples folder,
  and shows them in the browser. Send to DrumMachine puts the first 16
  slices on pads 1 to 16 of a new DrumMachine track, or of a DrumMachine
  already in the project, and can add a MIDI clip that plays them in their
  original timing. Filling an existing DrumMachine replaces only those pads'
  samples (their notes, choke groups, levels and effects stay); the other
  pads keep theirs unless "Empty the other pads" is ticked. One Undo puts
  the old kit back.
- DrumMachine pads have a Hold switch: the pad plays its whole sample at
  full level and ignores Decay, for loops and longer slices. Decay still
  shortens one-shots as before. Pads filled by Chop to samples start with
  Hold on.

### Changed

- The master's built-in EQ, Compressor and Limiter open in a plug-in window
  instead of the narrow Devices column, from the mixer's master strip and
  from the Devices panel. The window pops out like any plug-in's, shows the
  device's full editor, and has buttons along the top to move between the
  three.
- Note velocity in the piano roll is easier to see and set exactly. While you
  shift-drag notes or drag in the velocity lane, the value shows beside the
  pointer ("Velocity 87", and by how much every selected note moved). The
  note bar has a Velocity button with preset values and "Type a value...", so
  the selection can be set to an exact number from 1 to 127 even when the
  editor is too short to show the velocity lane; the right-click Set velocity
  menu offers the same typed value. Dragging a velocity all the way down now
  stops at 1 instead of 0, which played no note.
- Wire Choir's Circuit switch gives three distinct voices: Amber is warm
  (fuller lows, rounded highs and a valve-like drive), Silver is bright
  (lifted highs and a lighter low end) and Velvet is soft (highs rolled well
  off and a gentler drive). They used to differ only by a tiny offset in the
  drive and sounded almost the same. The three play at the same loudness, and
  the factory programs are re-levelled so they still sit within 0.2 dB of
  each other.
- Plug-in windows use plain names, caption every choice and sit tidily:
  - Labels are written in full: "Threshold", "Feedback", "Hysteresis",
    "Resonance", "Pre-delay", "Round-robin group", "Key high-pass" and so on,
    where they read "Thresh", "Feedbk", "Hyst", "Reso", "Pre-dly", "RR grp" or
    "SC Freq". Only abbreviations a musician reads without thinking remain
    (dB, Hz, ms, LFO, EQ, FM, MIDI, Q).
  - Section headings say what the section holds ("Filter and growl",
    "Velocity and timing", "Ringing modes") in place of themed names such as
    "Harmonic Reactor", "Feel Engine" or "Specimen Chamber".
  - Every drop-down has a visible caption (Mode, Shape, Step, Model, Carrier,
    Algorithm...). Amp's pedal knobs are named for the pedal in the slot, so a
    Delay pedal shows Time and Feedback and reads them in ms.
  - Parameter names as hosts and agents see them are written in full too, for
    example Gate's "Hysteresis", EQ's "Low Mid Frequency", Keys' "Operator 1
    Ratio" and the "Modulation 1 Source" of SubSynth, WaveTable and Sampler.
    Projects keep working: parameters are saved by id, which did not change.
    Tape Delay's "Age" is now "Hiss", Drone Machine's "Latch" is "On", and
    Soap Bubbles' "Space" and "Reverb" are "Reverb Mix" and "Reverb Decay".
  - Labels sit on their dials with values right under them, in about thirty
    editors where they drifted far apart. Meters drawn as a 4 px hairline are
    full bars, Rotary's status line no longer covers the cabinet, pad names in
    Beats and Drum Machine are written in full ("Closed Hat", "Low Tom"), Mute
    and Solo read in full, and Sampler's zone list has room for its text.
- Spectrogram and Dish Soap Audio's spectral view show their picture at full
  strength. It had been drawn at 2.5% opacity, so the spectrogram looked
  empty while sound was playing.
- Plug-in displays show what the plug-in is really doing. Across about
  forty-five editors, pictures that were decoration, were wrong, or looked
  busy with nothing playing are redrawn from the plug-in's own data, with a
  key for each trace and a scale where level, time or frequency is shown:
  - The same colours mean the same thing everywhere: grey for the sound going
    in, green for the sound coming out, red for what was taken off, amber for
    a threshold or other set point.
  - Gate and Limiter show level in, level out and reduction over the last few
    seconds, with their thresholds and ceiling as labelled lines, as the
    Compressor does. Multiband shows each band's level against its threshold.
  - EQ shows the spectrum before and after, labelled gain and level scales,
    and the selected band's frequency, gain and width.
  - Filter Lab draws its real filter response and what is moving the cutoff.
    Granulator draws the recorded memory and where each grain is reading it.
    Flanger draws each channel's real delay over time. Spectral Melt shows
    the spectrum before and after and says truthfully whether the sidechain
    is in use.
  - Bass's meters read output, growl and filter cutoff and are empty in
    silence (HARMONICS used to sit full). Organ's rotors turn at the speed
    shown. Guitar's stroke arrow comes from the instrument, not a guess.
    WaveTable shows the frame each note is really playing.
  - Keyboards that lit the wrong keys (Electric Garden, Wire Choir) are real
    keyboards showing the notes that sound. Operator Arcade's routing picture
    matches the sound. Ghost Choir shows where its formants sit.
  - Sampler and Drum Machine draw the envelope in the sample's own time, with
    a time ruler, so a long decay on a short sample no longer looks cut off.
  - Chord, Note Filter and Humanize show notes as played and as sent, and
    clear when the notes stop.
  - Displays stand still and read "silent", "no signal" or "at rest" when
    nothing is playing.
- Every plug-in's read-outs say what the number is, and controls that do
  nothing right now look like it:
  - Dials and sliders in all 59 editors carry their units: dB, ms, s, Hz and
    kHz, semitones, cents, percent, degrees, ratios, and note names where the
    value is a note ("A1" where it read "45"). Amounts that read "0.700" now
    read "70%". Ends that mean "off" say Off. Output levels that showed raw
    gain (WaveTable, Keys, Circuit) read in dB.
  - A control the current mode ignores is disabled and faded, with a tooltip
    saying when it applies: Rate while Sync is on and Division while it is
    off, a filter's dials with the filter switched off, an operator's FM index
    when it only feeds the output, a pedal's dials while the pedal is empty,
    and many more.
  - Tooltips now appear in plug-in windows at all. Each editor has its own
    tooltip window; before, none did, so a plug-in's tooltips never showed in
    any host.
- Compressor shows what it is doing. Its main display is now the last three
  seconds of level on a dB scale: grey is the sound going in, green the sound
  coming out, the dashed line is the threshold (with the knee shaded around
  it) and the red trace hanging from the top is how much was taken off. The
  old "before / after" strip was a 60 px sliver with no threshold. The dials
  read with their units, "SC Freq" is called "Ignore below", and each dial
  has a tooltip saying what it does.
- Glitch is rebuilt around its step grid, so it is clear what to do with it:
  - Each effect is a lane of the grid, and picking a lane shows that effect's
    own two or three controls with a picture of what they do to one step. The
    old shared dials, which each mode quietly overrode, are gone.
  - Effects stack: a Stutter and a Crush on the same step both apply. Steps
    side by side in a lane join into one longer event, so four Tape Stop
    steps are one stop over a quarter note.
  - Five new effects: Repitch, Crush, Filter Sweep, Freeze and Shuffle, next
    to Stutter, Reverse, Scatter, Tape Stop, Gate and Chaos.
  - "Hold to glitch" plays the selected effect for as long as you hold it.
  - Random now rolls a pattern on the beat, with a Chance control per effect,
    in place of the Density dial that fired at arbitrary moments. The same
    place in a song always gets the same edits, so an export matches playback.
  - A new Glitch starts with a small pattern and glitches straight away. The
    programs are redone (19, with an "Empty" grid to build on).
  - Changes from one sound to the next are short crossfades, not cuts.
  - A project saved with the old Glitch still loads: its step matrix or
    random settings are translated to the nearest pattern. It may not sound
    identical.
- New logo: Dish Soap DAW is now the flat purple dish soap bottle with a
  waveform on its label, in place of the water drop. It is on the app icon, the
  startup screen, About, Welcome and the Menu button, which uses a chunkier cut
  of the bottle made for small sizes.
- Cabinet of Things needs about half the processor time: sixteen notes used
  24% of a core and now use 13%. The sound is the same.
- SubSynth's top two octaves are cleaner. Notes above about 500 Hz use a
  finer band-limiting step in the shared oscillator, which puts aliasing 18
  dB lower at C7 and C8 (about -62 to -69 dB); lower notes are unchanged.
  Circuit, Bass and the Vocoder's carrier use the same oscillator.
- The controls plug-in editors draw themselves are full size, and the actions
  that needed a wheel, a right-click or a double-click have a visible route:
  - EQ has a Width (Q) dial for the selected band and HP / LP slope buttons;
    both could only be set with the mouse wheel. Its high-pass and low-pass
    handles have a 36 px grab zone (was 20 x 16).
  - Beats' step grid wraps onto more rows instead of narrowing its steps, so
    a 64-step pattern has 42 px steps (was 15), and a Turn on / Turn off
    button switches the selected step. A drag keeps the step it started on.
  - Arp's step on / off row and its columns are 36 px (were 22 and 32); the
    window is wider.
  - DrumSynth's audition strip at the head of each drum is 36 px (was 26).
  - Sampler, DrumMachine and the audio clip editor: the waveform's start and
    end handles, envelope points and warp markers have a 36 px grab zone
    (were 14 to 18), + and - buttons zoom the waveform around the place last
    pressed, and pressing a warp marker without moving it offers to remove
    it.
- Duck's sixteen step buttons, its drop-downs, the preset list and Bypass
  are 36 px tall. The step buttons were 22 px. The window keeps its size.
- Amp's drop-downs and pedal buttons are 36 px tall. Its thirteen drop-downs
  were 22 to 24 px and each pedal's move arrows 26 x 20 px; the arrows are
  36 px square now. The window opens 56 px taller and its smallest size is
  780 px high instead of 700.
- Circuit's bend board, waveform drop-downs and header buttons are 36 px
  tall. The board's sixteen drop-downs were 24 px and its eight amount
  sliders 22 px. The window is 20 px taller; the dials keep their size.
- Beats has full-size controls. Its dials had as little as 27 px of room and
  its buttons and drop-downs were 22 to 24 px; dials are now about 36 px and
  everything pressed is 36 px tall, the pattern buttons are 44 px wide, and
  the pads are a little larger. The pad's nine knobs sit in two rows instead
  of three. The window grows from 860 x 700 to 960 x 800 to hold it.
- DrumMachine's buttons and drop-downs are 36 px tall. Replace, M, S, Hold
  and Reverse were 16 px, the smallest buttons in any editor, and the layer
  row was 24 px. Its shaping and return dials are a little larger, and the
  window is 44 px taller.
- Sampler has full-size controls in both its compact and Advanced views:
  36 px buttons, drop-downs and modulation rows, - / + steppers of 40 x 38
  px (were about 36 x 19), and larger dials. Its window is taller, and the
  LFO heading in the Advanced view sits over its own knobs.
- SubSynth and WaveTable have full-size controls. Their shared modulation
  matrix has 36 px drop-downs and sliders, and each LFO's rate has a line of
  its own with a full-width track instead of a 20 px one. SubSynth's small
  dials and oscillator shape buttons are larger; WaveTable's filter dials,
  the smallest in any editor, have the room of the others, and its Import
  and Clear buttons are 36 px. Both windows are taller.
- Thirty more plug-in editors have full-size buttons and drop-downs: the
  larger effects (Convolution, EQ, Filter Lab, Flanger, Glitch, Granulator,
  Harmonizer, Looper, Resonator, Rotary, Spectral Melt, Spring Tank, Tape
  Machine), the MIDI effects (Arp, Chord, Humanize, Note Filter) and thirteen
  instruments (Bass, Breath Engine, Cabinet of Things, Drone Machine, Electric
  Garden, Ghost Choir, Guitar, Keys, Operator Arcade, Organ, Particle Sampler,
  Soap Bubbles, Wire Choir). Controls that were 21 to 34 px tall are 36 px.
  EQ's band tabs are 36 px tall as well, and Operator Arcade's Mutation dial
  is the size of a small dial elsewhere. Seven of these windows are a little
  taller to make the room; the rest keep their size.
- The everyday effects have full-size controls. BitCrush, Chorus, Compressor,
  De-esser, Limiter, Multiband, Phaser, Ping-Pong, Tape Delay and Transient
  drew dials as small as 20 px because each window was a fixed size shared out
  among its knobs; their windows are now sized from the knobs, so every dial
  is 36 px with room between the rows. The Sync, Listen, Mono, Freeze and Solo
  buttons and the drop-downs in those editors and in Distortion, Imager,
  Radio, Reverb, Ring Mod, Tremolo and Vocoder are 36 px tall as well, and
  Chorus's mode has a row of its own so its name is not cut short. Nothing
  about the sound or the saved settings changes.
- Drone Machine plays while MIDI notes (or the sustain pedal) are held and
  fades out after them, instead of sounding as soon as it is inserted. Its
  new Play setting restores the free-running drone, and projects saved
  before this change keep free-running.
- New projects start the master fader at 0 dB instead of -12 dB, and
  double-clicking the master fader returns it to 0 dB. Its value is shown
  under the fader and can be typed; a track's level can be typed by
  double-clicking the number under its fader. Faders have finer travel near
  the top of their range.
- Settings is in the Edit menu (Cmd/Ctrl+,), and the last menu is now Help.
- Song key: right-click the ruler and choose Set song key / Set key from this
  bar.
- A calmer, flatter interface in both applications: neutral Graphite (dark)
  and Paper (light) themes plus High contrast, Inter for interface text at a
  larger size, and hairline dividers instead of gradients, glows and textured
  panels. Selected views and tabs use a neutral raised chip; the accent colour
  is kept for things that are switched on. Settings that named one of the
  retired themes open in the nearest new one.
- Instrument insertion is limited to MIDI tracks. Audio tracks disable the
  instrument button and reject instrument drops while still accepting effects.
- Track EQ and compression are normal insertable plug-ins rather than fixed
  processors, allowing users to choose their order in each device chain.
- Bundled effects use the same track-chain routing and processing path as hosted
  third-party effects.
- Branding uses the updated Dish Soap wordmark and square application mark.
- The main window has a rail down its left edge in place of the row below the
  transport. It holds the main menu, Arrange / Mix / Edit, Sounds / Devices
  and Keys, each as an icon with a label. Pressing Sounds or Devices again
  closes the side panel.
- A bar above the timeline holds the edit tools (Select, Cut, Pen, Erase,
  Mute), snap, follow and zoom-out / zoom-in buttons, all at full press size.
  The tools are no longer in the transport bar, where they disappeared on a
  narrow window, and snap and follow have left the ruler's corner.
- The dock's bar has full-size tabs and buttons, and a new button that folds
  the dock down to its bar so the timeline can have the height. Choosing a
  tab opens it again. The dock's tab, Split and folded state are remembered
  between sessions, and the divider above it is easier to take hold of.
- Every control on a mixer strip is full size. A strip shows what fits its
  height: in a short dock that is the name, fader, meter, FX and mute / solo;
  as the dock or the Mix view gets taller it adds record arm and the
  automation mode (now written out: Read, Touch, Latch...), the level in dB,
  pan, sends, routing, and the input stage. The dock opens a little taller by
  default and cannot be dragged shorter than a strip needs.
- A chip at the head of each mixer strip shows the kind of track and opens
  its options: rename, listen and pan modes, resets, sends (including each
  send's pan and pre / post), strip presets and delete. Everything that used
  to need a right-click, Alt-click or double-click on a strip is in there;
  the right-click shortcuts still work.
- Each send is a full-height row showing where it goes and its level, and a
  "+ Send" button under the sends adds one.
- Three new buttons beside the strips: Meters (pre- or post-fader), and Sends
  and I/O, which hide or show those sections on every strip and are
  remembered between sessions.
- The master strip is wider, with its fader and meter on the left and its
  meters, monitor switches, pan law and devices in a column of full-size
  controls on the right. In a short dock it keeps the devices nearest the
  output.
- Sounds panel: every control is full size and rows are 44 px. Each file and
  preset row has a play button and an options button (tags, collections,
  chop into samples), so tagging no longer needs a right-click. A folder
  expands in place from its triangle or its icon; its name still opens it.
  Search sits under the Samples / Presets tabs, the folder's name heads the
  list beside the tag filter, and the preview volume, Sync and Auto sit under
  the list.
- Devices panel: volume, pan and delay rows, M / S / R, the add buttons and
  every button on a device card are full size. A device card puts the name
  on its own line above its status and buttons, and its reorder grip is
  easier to see. A device's parameter rows have a full-size Automate button
  and control.
- Plug-in browser: full-size category buttons, search, filters and Add
  button, 52 px rows and a larger favourite star. The way back to the device
  chain is an arrow in the destination card instead of a row of its own.
- MIDI editor toolbar: every control is full size, in 44 px rows. New
  Zoom - and Zoom + buttons zoom the piano roll, the drum grid or the score.
  The More menu is always there and holds the settings that used to need a
  right-click on a button: Quantize settings, Grid swing and Generator
  options.
- Piano roll: rows are taller (20 px) and the default zoom is wider, the
  ends of a note that resize it are wider, and a selected note shows a grip
  at each end. While notes are selected a bar offers Duplicate, Delete, More
  (the note menu) and a cross to deselect. With the Select tool a press on a
  note adds it to the selection, and a press on empty space clears it, so a
  selection can be built without a modifier key. The clip-length handle in
  the ruler is easier to take hold of.
- Score: the same bar appears for selected notes, with Duplicate and Delete.
- Drum grid: lanes are 44 px and steps are wider. Each pad has full-size M
  and S buttons and an options button for what was a right-click on its
  name: rename, MIDI note, choke group, order, fills. The pad's note number
  and choke group sit under its name.
- In a short dock the MIDI editor gives its height to the notes: the
  velocity and controller lanes and the on-screen keyboard return when the
  dock is taller. The dock cannot be dragged shorter than 240 px while it
  shows an editor.
- Audio clip editor, slice editor and vocal pitch editor: every button, menu
  and slider row is full size.
- First run: the starting points (Blank, Electronic beat, Band / recording,
  Podcast) appear as cards over the empty timeline instead of a dialog in
  front of it. Pressing one starts that project; the cross, or simply
  starting to work, keeps the empty one. File > New project still opens the
  chooser as a dialog.
- Dumpster: cells are 148 x 48, column headers (press to stop a track) and
  scene buttons are full size, and the toolbar has New clip, Edit and More
  for the selected cell, which do what a double-click and a right-click on a
  cell do.
- Plug-in windows: the preset bar is a row of full-size controls, and when a
  track has more than one device a row of chips under it names them all.
  Pressing a chip shows that device in the same place, so you can move
  along a chain without going back to the Devices panel.
- Floating windows (Settings, Plugin manager, Commands and the rest) have a
  taller title bar with a full-size close button.
- Settings: full-size rows, menus, switches and buttons on every page,
  including the audio device lists. An Interface scale that would not fit
  this display is greyed out.
- Command palette: 44 px rows and a taller search box.
- Plugin manager: full-size rows, check boxes and buttons.
- Automation: with the Pen tool, pressing an automation lane (or a clip's
  gain or pan envelope) adds a point and keeps hold of it; the Erase tool
  removes the point it is pressed on. Pressing a clip-envelope point without
  moving it opens its menu. A double-click still adds or removes a point with
  any tool.
- Prompts (rename, tempo, add chord and the like) have full-size text fields
  and menus.
- Plug-in preset list: 44 px rows, and your own presets have an options
  button for rename, tags and delete.
- A More button on the timeline toolbar holds what needed a modifier key or a
  right-click: whether dragging the ruler sets the loop, selects a time
  range or scrubs; whether dragging a clip moves, slips, rolls or stretches;
  the follow mode; the ruler's marker, tempo and time menu; and adding a
  chord. The button names any mode that is not the usual one.
- Pressing a selected chord opens its menu. Clip gain has 0.5 dB steps. An
  automation lane's menu can straighten every curve in the lane.
- Mixer: pressing a strip's level readout types a level, and a MIDI strip's
  options include its instrument (open, replace, bypass, remove).
- Devices panel: pressing a volume, pan or delay readout resets it.
- Piano roll: pressing a controller point without moving it opens its menu.
- Slice editor: an Edit cuts switch adds a cut where you press and removes a
  cut you press. Vocal pitch editor: a Select many switch.
- A popped-out plug-in window has a MIDI button beside its preset bar.
- Menu items are 36 px tall everywhere, in the app and in Dish Soap Audio, so
  each is a full-size press target. Long menus (File, for one) open in two
  columns in a small window.
- Dish Soap Audio follows the Interface scale chosen in the app's Settings,
  so the editor and the app are the same size on the same screen.
- Button labels stop at 13 px however tall the button is, so larger buttons
  match the controls beside them. This also makes a few toolbar labels in
  Dish Soap Audio very slightly smaller.
- Selecting a clip shows a bar over the timeline with Edit, Split, Duplicate,
  Mute, Delete and More (the clip's full menu), and a cross to deselect.
  These are the things a right-click on a clip offers, where they can be seen
  and pressed. Split is greyed until the playhead is inside the clip, and says
  so. A time range shows the same bar with its span and a Clear button.
- With a clip selected, the command palette lists that clip's commands too.
- Track headers are wider (304 px) and read left to right: a chip in the
  track's colour showing its kind, the name over its kind, then M, S, R and A
  as 36 px buttons. Pressing the chip opens the track's options (rename, reset
  height, freeze, folder, duplicate, delete, colour) without a right-click.
- A turns red while the track is in an automation mode that writes (Touch,
  Latch or Write), so that shows from the timeline with the lanes closed.
- An automation lane's header has two buttons: the parameter it shows (press
  for the lane's options) and the track's automation mode (press to choose it).
- "Add track" is a button in the corner above the track headers.
- The ruler is 40 px tall and the chords lane 36 px. Clip edges, fades, loop
  and time-range edges, automation points and the track-height edge take a
  press from further away, the selected clip shows grips on its two edges, and
  the loop region has a tab on each end.
- The shortest a track can be made is 44 px (was 36), and take lanes are
  36 px (were 28), so a full-size button always fits.
- The top bar shows the project's name and whether it is saved (press it for
  the File menu), then the transport, Loop and the metronome, then position,
  tempo and time signature as one group, then undo and redo. Every control is
  at least 36 px.
- Pressing the tempo or the time signature opens a panel with tempo steppers
  and a field to type in, tap tempo, the time signatures, switches for the
  metronome and count-in, and the click's sound, level and output. These used
  to need a double-click or a right-click.
- Panic is in the Edit menu, and count-in and tap tempo are in the tempo
  panel, instead of each having a button in the bar. Shift+T still taps.
- "Back to arrangement" appears in the bar only while a Dumpster clip is
  playing.
- The top bar no longer carries the logo or a Menu button; the menu opens from
  the rail. The colour theme is chosen in Settings > Appearance.
- The status bar is gone. Messages about what just happened appear briefly
  above the dock and never block a click; the audio device,
  sample rate and buffer are in the load readout's tooltip.
- The side panel opens 288 px wide. On a window narrower than 1180 px it
  slides over the timeline instead of squeezing it.
- The smallest window is 900 x 560 (was 820 x 520).
- While agent access is on, an Agent item appears on the rail; it lights up
  while an agent is connected.

### Fixed

- Breath Engine's flute, clarinet and sax play the note you write. All 18 of
  their programs were breath noise, a thump or the wrong harmonics, with almost
  nothing at the written pitch: a steady breath built up in the modelled bore
  until it could no longer ring, and the flute and sax damped the note instead
  of feeding it. Each now has its own character: the flute is close to a pure
  tone, the clarinet has odd harmonics, and the sax has all of them and gets
  brighter the harder it is blown. Their programs are matched in loudness
  again, Brightness now darkens their breath noise along with the tone, and
  Embouchure works on the clarinet and sax too. The Brass and Hybrid programs
  sound as they did. Projects that use the flute, clarinet or sax will sound
  different, and some will need their level set again. A new Breath Engine
  starts with Output at 5.1 dB (it was -5.5), which keeps its peak in line with
  the other instruments. Saved projects keep their own Output.
- The Vocoder and Resonator follow the notes on their MIDI track. A plug-in
  before them emptied the notes on their way through the chain, so after any
  VST3 instrument the Vocoder stayed on its Drone Note and the Resonator on its
  Idle Harmony. Projects with either one on a MIDI track can sound different.
- Guitar's "Chord: One-Finger Power" and "Chord: Clean Open Major" programs
  play chords from single notes. They loaded with Chord off.
- Stem export includes instruments that play without clips, such as a Beats
  track that uses only its own pattern, so the stems add up to the song. These
  stems come after the others, and one that turns out to be silent is left out.
  The export queue does the same, and the choice called "Tracks with clips" is
  now "Tracks".
- Dish Soap and Dish Soap Audio open on Linux when they are started at idle
  priority (the SCHED_IDLE policy). The system refused the threads they tried
  to create, so they froze while opening. Some desktops give that priority to
  build tools and whatever they start (Pop!_OS does). Threads now run at the
  priority the program was given, in the plug-in helpers and bundled plug-ins
  too. Requests for realtime audio threads work as before.
- Ten instruments (Bass, Organ, Soap Bubbles, Electric Garden, Operator
  Arcade, Cabinet of Things, Wire Choir, Breath Engine, Ghost Choir, Drone
  Machine) counted their display samples in a number that only grew. After
  many hours of continuous sound it would have gone negative and the plug-in
  would have written outside its display buffer. The count now stays inside
  the buffer.
- Plug-in fixes from a pass through all 59 for things that worked wrongly:
  - Ping-Pong now bounces a sound that sits in the middle. Each side used to
    feed its own delay, so a centred vocal or snare echoed in the centre and
    Width did nothing. The first echo is now on the left, the next on the
    right, wherever the sound sits.
  - Chorus Width no longer cancels itself. At 100% with 2 or 4 voices (and at
    50% or 67% with 4 or 3) the right channel's voices landed exactly on the
    left's, so a mono sound stayed mono. "Synth Thicken" was one such setting.
  - Reverb's decay read-out is the reverb's real decay time (it showed 3.1 s
    for a 2.3 s tail), on a time axis that no longer stretches with it.
  - Flanger applies a machine's tone ceiling as soon as the machine is chosen,
    not only once the tone dial is moved.
  - Radio's Drive and Comp dials do something over their whole travel. Each
    model has a least amount of both, and settings below it were ignored. The
    programs sound as before.
  - Multiband's Mid/High dial shows the crossover that is in use when the
    plug-in holds it above Low/Mid.
  - De-Esser's "Width" is renamed "Focus": turning it up always narrowed the
    band.
  - Drum Machine has a Kit Level dial. The parameter existed and was applied,
    with nothing in the window to set it. "Reverb" is labelled "Reverb decay".
  - Sampler's Root dial fades, with a tooltip saying where to set the root
    instead, when the selected zone has a root of its own and ignores it.
  - Particle Sampler: Tune and Fine Tune dials, so a sound of your own can be
    tuned to the keyboard; choosing a program no longer replaces a sound you
    loaded or recorded ("Built-in sound" goes back); the Loop switch, which
    grains ignored, is gone; Scan Rate fades when Freeze is off, since it only
    moves the frozen position.
  - Looper passes what you play at all times. "Loop Mix" was a blend whose
    default of 100% muted the input while a loop ran; it is now "Loop Level".
    The status line shows "Variation 37" or "Mutation off" in place of a raw
    number, and Undo, Clear and Roll Mutation have tooltips saying when they
    apply.
  - Tape Delay's hiss, BitCrush's noise and SubSynth's noise are the same on
    every render, so an export matches playback.
  - A new BitCrush starts plainly crushed (8 bit at 16 kHz), and an empty
    Beats pattern says on the grid how to add a hit.
  - A dial that does nothing in the current mode is drawn faded in every
    editor; it used to look live with only its number dimmed.
- Dish Soap Audio and isolated plug-ins get realtime audio threads on Linux
  too, the same way as the main app. With plug-in isolation on, the first
  eight isolated plug-ins get one; the desktop's service limits how many
  programs it serves, and the app keeps its own share first.
- Playback on Linux no longer cuts out when the computer is busy. On a stock
  desktop install the system refused Dish Soap's request for a realtime audio
  thread, so the audio ran at ordinary priority and on a single core. Dish
  Soap now asks the desktop's RealtimeKit service, as sound-server clients
  do: the audio thread and the engine's worker threads run realtime and a
  project's tracks are spread across cores. A 20-instrument session that used
  78% of one core now uses about 25%, and on a computer busy with other work
  it plays without gaps where it used to break up. Where a scheduler service
  resets the priority (Pop!_OS does, about once a minute), Dish Soap asks
  again. The load readout's details show the audio thread's priority.
- Harmonizer no longer does all four voices' heavy work in the same instant.
  Its slowest moment took 90% of the time available at 96 kHz with 64-sample
  buffers and is now about 24% (20% to 5% at 44.1 kHz), so it is far less
  likely to drop out at small buffer sizes. At 192 kHz with 64-sample
  buffers it is still at the limit.
- Keys, Circuit, SubSynth, WaveTable, Sampler and Particle Sampler no longer
  allocate memory on the audio thread. Each built its numbered parameters'
  names as text on every block (Keys about 170 times a block), which can
  cause dropouts when the computer is busy.
- Twelve instruments and four effects keep their low end at high sample
  rates. Their output DC filter was written for 48 kHz: a 38 Hz low cut
  there, it became 76 Hz at 96 kHz and 153 Hz at 192 kHz, costing 5 to 10 dB
  of a low E. It is 38 Hz at every rate now, so 48 kHz sessions sound as
  they did. Affects Bass, Organ, Circuit, Drone Machine, Soap Bubbles,
  Electric Garden, Operator Arcade, Cabinet of Things, Wire Choir, Breath
  Engine, Ghost Choir, Particle Sampler, Flanger, Rotary, Looper and Spring
  Tank.
- Amp stays in time when bypassed. It reports 60 samples of delay but passed
  audio through undelayed when bypassed, moving the track against the
  others.
- An export with an automatic tail ends in silence. The tail was cut once
  it fell below -66 dBFS, with no fade, so a reverb could still be heard
  stopping. It now waits for -80 dBFS and fades the last quarter second.
- Undo reaches back through the whole session. With the Undo history setting
  on Unlimited, only about 30 steps were kept once steps were large, and
  adding a plug-in is a large step, so early edits in a busy session could
  not be undone.
- Keys shows each FM operator's Level slider. The operator strips were
  shorter than their three sliders, so Level was drawn below the edge of its
  strip and could not be seen or reached in the editor.
- Delay's editor shows its knobs again. Its window was still the size drawn
  for four controls after Taps, Tap Mix and Spread were added, so the dials
  were squeezed away and only their numbers showed. The seven knobs now sit
  in two rows and the window is sized from them.
- Send to sampler and the Auto-sampler load their slices and recordings into
  the new Sampler. The Sampler used to ignore them, because they were stored
  in a form the VST3 host does not pass to the plug-in.
- Send to sampler cuts the clip as it sounds on the timeline. It used to cut
  the clip's source file at the same times, so the slices of a stretched or
  warped clip (or one following the project tempo at another BPM) held the
  wrong part of the audio for the notes that play them. Looped clips need
  consolidating first, as for other clip processing.
- Plug-in windows stay in front of the main window. Clicking the main window
  used to bury popped-out plug-in windows behind it; they are now its tool
  windows, kept above it but never above other applications. An isolated
  plug-in's own editor (NATIVE UI) does the same on Linux.
- Samples dragged from the browser onto a plug-in's own editor now drop into
  the plug-in. Beats and DrumMachine load the sample on the pad under the
  pointer, Sampler and Particle Sampler take it as their sound, and other
  plug-ins whose editors accept dropped files receive it as well. On Linux
  this includes isolated plug-ins' editors.
- The computer keyboard (Keys) keeps playing notes while a plug-in's editor
  has the keyboard. Clicking a DrumMachine pad or any button in a plug-in used
  to stop the notes on Linux, and a key held during that click could keep its
  note sounding. Notes now play in every Dish Soap window, plug-in editors and
  isolated plug-ins' editors included, and stop when another application has
  the keyboard. With Keys on, typing in a plug-in's own text box also plays
  notes.
- Clicking Dish Soap's own controls takes the keyboard back from a plug-in's
  editor in the same window, so Space and the other shortcuts work again. A
  docked editor used to keep the keyboard until you switched windows.
- Labels in the main window are no longer cut short:
  - The transport's edit tools read Select, Cut, Pen, Erase and Mute instead
    of Sel, Cut, Pen, Del and Mut, and Back to Arr. reads Back to
    arrangement. Each control is sized to its label, and the transport
    measures which controls fit before showing them, so none are squeezed
    in a narrower window. The load readout is only as wide as "999%" needs,
    which leaves the tools room in the default 1280 px window.
  - The master strip's EQ, compressor and limiter power buttons show their
    dot instead of "..", and a track's high-pass button has room for its
    cutoff.
  - In a narrow Sounds column the tag filter moves to a row of its own, so
    it shows its text instead of just its arrow.
  - The Sounds column's folder buttons no longer run off its left edge
    when the column is narrow: Home, Sub and Pin take their own row, and
    the folder name moves beside Saved, so it shows at the default width
    too. Pin and Saved have room for Unpin and for the dot Saved shows
    while a collection is open.
  - The MIDI editor's scale menu fits its longest scale, its Oct-/Oct+ and
    Piano/Score/Drum buttons are no longer squeezed, and the clip name is
    shown whole when the controls can make room on the second row.
- The signal-flow line down the Devices panel no longer runs through the
  section headings, such as Instrument · one per track, or through the
  greyed-out + Instrument button on an audio track. It breaks around them.
- The MIDI editor's toolbar no longer keeps empty room for Chord, Melody
  and Arp when no clip is open, which left a gap and pushed Oct- and Oct+
  onto a second row. Before the first clip was opened it also showed the
  drum grid's pattern controls, with an empty variation menu.
- The load readout's "0%" looks the same from the start. It used to show
  bright until the load first moved and dim afterwards. After a theme
  switch it also kept the old theme's colour until the load changed again.
- Panels such as the Plugin manager, Settings and Export open below the
  transport and the Arrange / Mix / Edit row, as plug-in windows do. A tall
  panel used to open with its top edge across that row, cutting the tab
  labels in half.
- Status rows such as the Plugin manager's "59 plugins available" are
  readable in the Paper theme. Their shadow was drawn as a dark grey slab
  under the row's light tint, so the dark text sat on dark grey. Status rows
  in the Graphite and High Contrast themes are slightly lighter for the same
  reason.
- Soft divider lines follow the theme again. Rows in the Plugin manager,
  the command palette, the preset picker and the Sounds browser, the
  oscilloscope's grid, the vocal editor's minor grid and the ruler's
  subdivision ticks were drawn as strong grey lines in Graphite and Paper,
  stronger than the main hairlines and the oscilloscope's centre line. In
  High Contrast they were faded to near black. They now use the theme's own
  soft line, as the rest of the app does.
- A newly added Dish Soap plug-in starts on the first program it lists as
  current. It used to run its raw parameter defaults while naming that
  program, so an "Init" Compressor ran -18 dB 4:1 instead of -12 dB 2:1.
- Bass with Legato on no longer swallows a note that starts during the last
  note's release: only touching or overlapping notes slide, and a note after
  any gap is played afresh.
- Eight DrumSynth programs ("Wide Percussion", "Industrial Drive", "Soft
  Vintage", "House Club", "Drum and Bass", "Cinematic Low", "Brush Circuit"
  and "Latin Electro") played 10–13 dB louder than the rest of the bank; every
  program now plays within about 5 dB of the others.
- Particle Sampler plays the written note. Its generated sources were not
  tuned to Root, so every program sounded 3 to 31 semitones low ("Init
  Particle Field" played A1 for a written C3); each source is now built at
  the program's Root. Projects saved earlier keep their old source until a
  program is chosen again.
- Resonator rings at its Root Note or the played notes. Body Size transposed
  the bank by up to 3 semitones and Body Coupling pulled it flat, by
  several semitones on low roots such as "Sub Pipe"; Body Size now
  shapes the tone, fuller or thinner, and Body Coupling damps without
  detuning. A MIDI note now always plucks it, wherever it falls in the
  audio block. "Resonance Engine" rings and fades like the other programs
  instead of droning on flat after the input stops.
- Circuit's Voltage Sag no longer holds notes flat: "Bass: Melted Battery"
  played 1.4 semitones flat and "Short Notice" 1.5. Raising the sag under a
  held note still droops the pitch, which recovers over half a second.
- Keys programs play at the same loudness as Init and the other bundled
  instruments. Their Output values predated the shared level reference and
  played 4-15 dB hot ("EP: Soft Suitcase" soloed about 10 dB above any other
  instrument in a song test).
- Changing Breath Engine's Instrument Model by hand no longer jumps the
  level by 20 dB or more: Brass and Hybrid carry a fixed level of their own,
  and their programs' Output values move up to match, so every program
  sounds as loud as before. Projects saved earlier keep their loudness;
  Output automation recorded on a Brass or Hybrid track plays quieter.
- Operator Arcade plays the written note in every program. Eleven programs
  ("Copper Bell", "Digital Harp", "Mutation Garden" and others) sounded an
  octave low at some or all notes, two a fifth high at some notes, and
  others up to 38 cents off; carriers and the modulators driving them now take exact ratios.
  Mutation Amount and Seed can now be used without the editor: turning the
  new Mutate Trigger parameter on mutates the patch once, like the Mutate
  button, and a mutation always leaves the output operators on musical
  ratios.
- Arp, Filter Lab's step sequencer and synced Tremolo follow the song
  position while the song plays, so their patterns sit on the bar wherever
  playback starts or loops; stopped, they run freely as before. A new Arp
  chord starts its pattern from the first step (it used to carry on from
  the last chord, and the very first chord began on the second step), and
  a note held across two back-to-back chords in a clip is no longer
  dropped.
- The first sample loaded onto a Beats pad replaces its starter sound, as
  in DrumMachine, instead of playing as a second layer behind it; further
  samples on that pad still become layers.
- Distortion's "Velcro Fuzz" asked for 40 dB of Drive on a 36 dB control and
  is now set to the 36 dB it actually played.
- Tape Machine's hiss and splice thumps and BitCrush's noise follow the
  input and die away within half a second after it stops, instead of playing
  through silent passages and keeping an export's automatic tail running.
- Distortion is silent when its input is. Any Bias left a constant offset
  that came back as a low thump (-26 to -45 dBFS) at the start of every
  export or analysis and never fully settled afterwards; the sound while
  playing is unchanged.
- Flanger programs with high Feedback no longer howl forever. Path Drive
  raised the feedback loop's gain above 1, so fifteen programs ("BBD
  Electric", "Jet Stream", "Static Comb" and others) rang on at full level
  after the input stopped, the BBD ones even with no input at all. The loop
  is now held just below unity: they still ring, then die away, and their
  Output values move up to keep the bank's level. Projects that already use
  one keep their saved Output and play quieter; reload the program to
  restore it. The Vintage BBD hiss follows the input.
- Agent access: a plug-in choice typed with a digit in it that matched no
  choice (such as "1/8D" for a delay division) silently picked the first one
  ("1/1"); it is now refused with the list of choices, which plug-in details
  now show for hosted plug-ins too. Loading the program a plug-in already has
  selected now reloads it, undoing tweaks made since. While an agent's
  analysis render runs, the transport no longer reports it as playback, and a
  second analysis is told the app is busy rather than asked to stop playback.
- Automation on the master strip's EQ, compressor and limiter moved the
  control but not the sound, in playback and in exports. It now changes the
  sound.
- An export or analysis that started inside a held note was silent until the
  next note began; held notes now sound from the start, as they now do when
  playback starts there. A render no longer picks up notes or release tails
  left sounding by the previous render.
- Saturation in Tape Delay, the drum instruments, Glitch and Radio no longer
  adds rounding noise to quiet signals. In Tape Delay's feedback loop that
  noise (about -64 dBFS) never died away.
- Tape Delay's Age hiss follows the signal on the tape and fades with the
  echoes, instead of hissing under every silent stretch and keeping an
  export's automatic tail running to its 30-second limit. Export now says
  when the automatic tail stopped at that limit.
- After an agent's analysis the master true-peak readout and the clip lights
  start afresh, instead of showing peaks from audio nobody heard.
- An agent's analysis stops when the agent that asked for it disconnects,
  and the agent leaves the connected list at once.
- The mixer scrolls sideways when its strips do not fit, and shows a newly
  added track. Strips past the window edge (often a new return) could not be
  reached before.
- Linux and Windows menus show Ctrl shortcuts instead of macOS's Cmd. File >
  Quit (Ctrl+Q) is added there, and Settings appears only in the Edit menu.
- On Linux with KDE file dialogs, Export and a first Save suggest a file name
  (the project's) instead of opening with an empty Name field.
- The loop range is saved with the project and restored when it opens; a
  project without one opens with no loop instead of keeping the previous
  project's. The project file's own name follows Save As.
- Plug-in windows close with Ctrl+W (Cmd+W on macOS), or with Escape when it
  is not cancelling MIDI Learn.
- Send levels on mixer strips sit beside the slider's thumb instead of under
  it, with the destination's name when there is room.
- Bundled plug-in parameters without a step size show about four significant
  figures ("80.00") instead of seven decimals ("79.9999847").
- An agent's mix analysis counts a peak that flickers across full scale as
  one clipping region instead of listing the same time many times.
- New tracks are numbered within their kind: the first return is "Return 1",
  not "Return 9" because eight other tracks exist.
- Settings > Audio no longer draws the monitor outputs over the device's
  channel lists and MIDI inputs; the page scrolls instead.
- An export or an agent's analysis that ends inside held notes no longer
  leaves their release tails playing on the live output afterwards.
- After an agent's analysis the momentary, short-term and integrated
  loudness readouts start afresh too, instead of drifting while stopped.
- The M, S, R and A buttons in the arrangement's track headers work again
  after scrolling past the start of a clip, instead of grabbing the clip
  underneath.
- Transport buttons show their whole labels ("Loop", "Tap", "Panic", the
  time signature) instead of cutting them off or squeezing them.
- Radio no longer hisses on silent tracks or with Noise at zero; its hiss
  follows the signal and is limited by High Cut like the music.
- Exports and agent analyses start with every effect cleared, and live
  playback afterwards starts without the render's reverb and delay tails.
- The engine-load display no longer counts dropouts (A) during exports and
  agent analyses, which never had a real-time deadline.
- Dish Soap hosts the bundled plug-ins that came with it, and finds new ones
  after an update without a manual rescan.
- When an open menu blocks an agent's edits, the agent is told it is a menu
  and how to close it.
- Save, export and import requests from an agent bring Dish Soap to the
  front.
- After an agent moves the playhead, the reported position is the new one.
- Positions such as 65.2.900 no longer read 65.2.899.
- Undoing back to where the project was saved clears its unsaved-changes
  mark.
- The EQ, Compressor and Limiter (and the master strip) show units, and the
  EQ's filter slopes are named choices.
- Agent results are clearer: Mute lanes read "unmuted"/"muted", note edits
  count the notes they changed, a quiet analysis range is explained, and
  plug-ins are listed in signal order.
- An agent is warned when one of Dish Soap's plug-ins is an older build
  than the description it was given.
- The master loudness readout printed every digit ("-15.3444"); it now shows
  one decimal. After an agent's offline analysis render it starts afresh
  instead of keeping a reading no playback produced.
- Dish Soap Note Filter and Dish Soap Humanize were inserted as audio effects,
  after the instrument, where they did nothing. A newly added effect is now
  checked when it loads and moved before the instrument on a MIDI track if it
  processes MIDI. Once a plug-in has loaded, the browser also lists it under
  the right kind of effect.
- Linux playback no longer cuts out when the desktop is busy: the ALSA audio
  callback now runs on a realtime thread when the system allows it, instead of
  an ordinary thread that other programs could delay. Graph render workers now
  run below PipeWire's own audio thread.
- Choosing a starting template in the welcome dialog no longer crashes the
  app on first launch, and running a command from the command palette no
  longer reads the palette after it has closed.
- Stuck notes: stopping playback, Panic, bypassing an instrument, or bypassing
  or changing a MIDI effect in front of it now ends exactly the notes the
  instrument was holding, on every MIDI channel, and lifts held pedals. This
  no longer depends on the plug-in honouring all-notes-off.
- Chord no longer leaves a note ringing when two held chords share a pitch;
  the shared note is re-struck and ends with the last chord holding it.
- Arpeggiator: turning Hold off releases latched notes that are no longer
  held, and the first key after letting go starts a new latched chord.
- Save (Cmd/Ctrl+S) writes straight to the current project instead of opening
  a file chooser and an overwrite prompt every time. Save As
  (Cmd/Ctrl+Shift+S) is a separate command.
- Solo: solo-safe tracks keep playing while others are soloed, and soloing a
  bus or return plays the tracks that feed it instead of silencing them.
- Exported files start on the timeline when the project or the master chain
  has latency (for example the master limiter), and no longer lose the same
  amount from the end.
- Stem exports wait for each stem's mix to be prepared, however long that
  takes, instead of rendering the previous stem's audio after five seconds.
- Changing the sample rate or buffer size, or a plug-in's sidechain or output
  buses, during playback no longer reconfigures plug-ins and the built-in
  master modules while the audio thread is using them.
- Notes or controllers played on a MIDI controller during an export are no
  longer rendered into the exported file.
- Export, freeze, consolidate and bounce-in-place are refused while
  recording, instead of interrupting the take and misplacing what follows.
- A plug-in whose state cannot be read at save time (for example a CLAP
  plug-in that is busy) keeps its last saved state instead of losing it.
- Audio clips at the project sample rate and normal speed play their exact
  samples. Clip starts that fall between samples no longer dull the top end
  (a 20 kHz tone lost almost 5 dB).
- Limiter: the gain now reaches the level each peak needs before the peak
  arrives, so transients are no longer overshot and hard-clipped.
- Limiter: peaks between samples (true peaks) are held to the ceiling too, so
  a -1 dB ceiling now means -1 dBTP. Latency grows by 6 samples, which delay
  compensation absorbs.
- Interface text with dashes, arrows, ellipses and other characters beyond
  ASCII no longer shows garbled (for example "Exported mix â†’").
- The position readout no longer shows a grid position one tick early
  ("21.1.999" for 21.2.000).
- Zoom to fit frames a whole song in a small window; when bars are close
  together the ruler numbers every 2nd, 4th or 8th bar instead of none.
- Automation lane mouse handlers retain their lane data when hovering, adding
  points, and dragging. The lane selector offers live plugin parameters by name,
  and choosing a parameter in Devices reveals its automation lane.
- Linux musical typing recognizes lowercase key events, keeping note keys from
  triggering Solo or Loop. The MIDI editor piano uses the app's single musical
  typing mapping instead of JUCE's competing default mapping.
- Effects placed after track instruments now process the instrument output.
- MIDI clips opened from the Dumpster can be edited like timeline clips.
- Piano-roll notes snap to the selected grid during creation and movement.
- The MIDI editor toolbar remains usable when the left pane reduces available
  width.
- Dumpster clips and their MIDI content survive save/reopen without regenerated,
  duplicated, or altered notes.

### Release preparation

- Added public-repository privacy checks in local hooks and CI to reject common
  private identifiers, local-only development artifacts, and unsafe commit
  history before publication.
- Added issue templates, support and security guidance, contributor rules,
  release packaging, checksums, and a first-public-release checklist.

See [ROADMAP.md](ROADMAP.md) for forward-looking work. Features listed here
still need platform and real-world testing before the beta is published.
