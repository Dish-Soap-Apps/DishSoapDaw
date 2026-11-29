# Dish Soap architecture

Dish Soap is a C++17/JUCE application with a shared project model, a real-time
playback engine, and a message-thread interface. The repository also contains
the separate Dish Soap Audio editor and bundled VST3/standalone plugins.

## Design priorities

- Familiar timeline, mixer, transport, and piano-roll workflows.
- Sensible defaults and advanced controls that do not obstruct basic tasks.
- Non-destructive project edits, recoverable saves, and predictable undo/redo.
- Keyboard access alongside visible controls and consistent drag/drop behavior.

## Boundaries

`src/app/model/` owns the project state as a JUCE `ValueTree`. UI code requests
model edits on the message thread, using the `UndoManager`. Playback state is
prepared from the model and handed to `src/app/engine/`; the callback must not
walk mutable UI state or wait for it.

Use bounded lock-free queues or atomics for commands, meters, and playhead
updates. File loading, plugin discovery, analysis, and rendering preparation
belong off the audio callback. A change to one layer must preserve these
threading and ownership boundaries.

Optional agent access (`src/app/agent/`, see [AGENT_ACCESS.md](AGENT_ACCESS.md))
is one more model client, not a parallel path: socket threads only frame and
check requests, every tool runs on the message thread through `ProjectModel`
and its `UndoManager` (one named step per call, joined by the model's own
steps through `ProjectModel::ScopedUndoStep`, and none when nothing changed),
and analysis renders reuse the export path with the live callback silenced.
Transport requests go through the same transport-bar and ruler callbacks as a
click. Saves, exports and audio imports are only ever requested; the user
confirms them in the app's own dialogs and file chooser. The local socket exists only while the user has enabled it.

## Project model: clips and content

A clip is an arrangement instance; its content lives in a separate Source:

```text
Project
  Tracks
    Track (audio, MIDI, bus, return, ...)
      Clips
        Clip (start, length, contentRef, contentOffset, fades, gain, ...)
      Automation
        Lane
  ClipSources
    Source (audio file or MIDI content)
  ClipTray (the Dumpster)
    TrayClip (references a Source)
```

- Copy/paste creates an independent Source. Clone/link shares an existing Source.
- Names and arrangement positions belong to clip instances, not shared content.
- Stashing a clip in the Dumpster does not remove its timeline instance.
- Piano-roll and drum-grid modes are views of the same MIDI data; switching
  editors must never regenerate or discard notes or controller events.
- Reference and ownership checks must include timeline, Dumpster, launcher, and
  take workflows. Removing a visible clip must not invalidate another owner.
- Save/open, Undo/Redo, clipboard operations, and tempo changes must preserve
  musical timing and metadata, including controller events and shared content.

`src/app/model/Ids.h` and `ProjectModel` are the authoritative schema and mutation
API. Regression tests in `tests/ModelTests.cpp` cover editing and serialization.

## Real-time audio rules

In the device callback and every plugin `processBlock`, work must be bounded.
Do not allocate/free heap memory, acquire locks, wait, perform file/network I/O,
log, throw exceptions, or call code with unbounded execution time.

Pre-allocate buffers and delay lines. Prepare graph changes and latency
compensation off-thread. Transfer ownership safely, publish small state through
atomics or bounded lock-free FIFOs, and smooth continuous parameters.
Recording disk I/O and error handling must not block the callback.

On Linux, graph workers must obtain realtime scheduling before the device
callback can depend on them. If that permission is unavailable, render the graph
on the device thread and retry worker creation only after the next audio-device
prepare. Each dependency level wakes only the workers its width can use, and
every render thread sets its own denormal guard.

## Routing and plugins

Tracks route to other tracks or the master, with buses, returns, sends, and
automation. The processing graph accounts for plugin latency and recording
compensation. Track EQ and compression are optional inserts in the plugin chain,
not a fixed per-track processing stage.

Bundled and third-party plugins use the same hosting path in `src/app/hosting/`.
Discovery and optional runtime isolation use separate helper processes. Project
saves preserve plugin identity and state; reusable presets are separate files.
Do not perform plugin scans or opaque plugin-state serialization in the callback.

Popped-out plug-in windows are tool windows of the main window:
`ui/DesktopWindowOwnership` gives them the platform's owner relation
(WM_TRANSIENT_FOR on X11, an owner window on Windows, a floating level that
hides with the app on macOS) before they are first shown, and the isolated
worker does the same for its editor with the main window's id from shared
memory. A plug-in's editor runs its own toolkit (each bundled plug-in carries
its own copy of JUCE), so in-app drags cannot reach it: over a plug-in editor,
a sample drag becomes a system file drag (`ui/PluginEditorDrops.h` and the
JUCE patches in `cmake/JuceDragDropFixes.cmake`). Whether a drag is over an
editor is decided the way JUCE finds drop targets: look past windows that take
no clicks, above all the drag's own image, which sits in a window of its own
under the pointer. `Desktop::findComponentAt` does not do this.

Keyboard focus follows the same split. A plug-in control that takes the focus
moves it into the plug-in's own window, so the plug-in gets the key events and
the app's JUCE never sees them. On X11 the computer keyboard
(`ui/ComputerKeyboardPlayer`) therefore reads the keys held from the X server.
It plays while the focus is in any of the app's windows, plug-in editors
included (`desktop_windows::keyboardFocus`), and polls every 8 ms while a
plug-in has the keyboard. A click on the app's own controls hands the keyboard
back to JUCE (`desktop_windows::KeyboardReclaimer`).

Offline renders (Export, stems, freeze, agent analysis) drive the same
`PlaybackEngine::process()` as playback, so a bounce matches what plays. Each
offline pass starts from silence: the engine ends every note it sent, sends
all-sound-off to instruments and resets the built-in synth, whatever the last
render or playback left sounding. Wherever playback or a render starts, notes
that began earlier and are still held there are started with their remaining
length (note chase).

Automation reaches a bare in-process processor (the master strip's native
modules) through a notifying parameter write, as JUCE's plug-in wrappers do,
because its parameter state only follows notifications.

Scans cannot tell a MIDI effect from an audio effect (VST3 has no such flag), so
slot roles come from loaded instances: a plug-in that takes MIDI in and sends
MIDI out is a MIDI effect. `hosting/PluginRoles.h` holds the rule; the host
remembers each plug-in's role once loaded, and a new insert is re-placed in the
same undo step if needed. Slots already saved in a project are never moved.

## Media and recovery

Decode/load media asynchronously, invalidate caches when sources change, and
validate document identity before applying asynchronous results. Preserve user
files on failed writes. Cleanup must protect active recordings, Undo history,
and saved recovery points. Ambiguous missing-media matches require an explicit
choice rather than guessing by filename.

The browser and instrument sample engines share playback/DSP utilities from
`src/shared/`. Offline export and sample processing write new output and report
failures without silently replacing valuable source media.

## Working on the code

Keep changes focused, explain threading and ownership decisions in comments,
and add regressions for state transitions and error paths. Use theme tokens from
`src/app/ui/theme/` for interface work. Build and run affected tests before
submitting; see [CONTRIBUTING.md](../CONTRIBUTING.md) and
[RELEASE.md](../RELEASE.md) for validation commands.
