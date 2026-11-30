# Agent access (MCP)

**Status:** part of the 0.1.0 alpha, off by default. Linux and macOS only for
now; Windows is not supported yet.

Agent access lets an AI agent, or any other tool that speaks the
[Model Context Protocol](https://modelcontextprotocol.io) (MCP), work with the
project open in a running Dish Soap: read it, measure the mix, make edits that
you can undo, and ask you to save or export. It is opt-in, local to your
computer, and limited to your own user account.

```
MCP client ──stdio (MCP)──▶ dishsoap-mcp ──per-user Unix socket──▶ Dish Soap
```

`dishsoap-mcp` is a small helper that MCP clients start themselves. It answers
the MCP handshake and the tool list on its own and forwards each tool call to
the app. Dish Soap never opens a network port, and neither does the helper.

## What an agent can do for you

Once connected, you can ask an AI agent for help in plain words, and it works
in your open project the way you would:

- **Make music:** set the tempo, key and time signature; create tracks; pick
  and set up instruments; write drum patterns, bass lines, chords and melodies
  as MIDI clips; repeat and arrange them into sections; add markers.
- **Mix:** set volume, pan, mute and solo; add effects such as EQ, compression,
  reverb and delay; build reverb and delay returns and sends; route tracks into
  buses; set up the master EQ, compressor and limiter; draw automation for
  fades, builds and filter sweeps.
- **Listen by numbers:** measure loudness (LUFS), peaks and the spectrum of the
  whole mix or single tracks, so it can tell what is too loud, muddy or dull.
- **Explain:** describe your project, a plug-in, or why it made a change.

Things to try: "Add some reverb to the vocal track", "Mix my song so it's ready
for streaming", "Make a four-bar house beat at 124 BPM", "My mix sounds muddy,
can you help?", "Add a filter sweep into the chorus".

The agent reads a built-in guide (the `get_guide` tool, also in
[AGENT_GUIDE.md](AGENT_GUIDE.md)) with step-by-step recipes for requests like
these and a description of what each bundled plug-in sounds like.

**What stays with you:** every edit is one undo step you can take back; saving,
exporting and importing audio only happen when you confirm them; and the agent
cannot open or delete files, load samples or impulse responses, record audio,
or route a sidechain. It cannot hear the result either: it measures, and asks
you to listen.

## Turn it on

1. In Dish Soap, open **Settings > General > Agent access** and choose:
   - **Off** (the default): no socket exists, so every connection is refused.
   - **Read only**: agents can inspect the project and analyse the mix.
   - **Read and edit**: agents can also make the undoable edits listed below.
2. While access is on, an **Agent** item shows on the rail at the left of the
   window. It lights up while an agent is connected, its tooltip says who, and
   a brief message names each agent as it connects. Click the item to see who is
   connected, drop their connections (a helper reconnects on its next call
   while access stays on), change the access level, or turn access off.

## Connect an MCP client

Your MCP client (Claude Code, Claude Desktop, or any client that can start a
local "stdio" server) starts `dishsoap-mcp` itself. You tell it once which
command to run; use absolute paths.

**1. Find the command for your install**

| How you installed Dish Soap | Command | Arguments |
| --- | --- | --- |
| AppImage | the AppImage file itself, e.g. `/home/user/Applications/DishSoap-0.1.0-Linux-x86_64.AppImage` | `--dishsoap-mcp` |
| Release archive (`.tar.gz`) | `dishsoap-mcp` in the extracted folder, next to `Dish Soap` | none |
| macOS app | `/Applications/Dish Soap.app/Contents/MacOS/dishsoap-mcp` | none |
| Built from source | `<build>/src/app/DishSoapApp_artefacts/<Config>/dishsoap-mcp` (target `DishSoapMcpBridge`) | none |

The AppImage needs the switch because its contents are mounted at a different
place on every launch; `--dishsoap-mcp` starts the helper inside it. Keep the
AppImage where it is once your client points at it.

**2. Add it to your client** (examples use the AppImage; for the other installs
use their command and leave out `--dishsoap-mcp`)

- **Claude Code:** run

  ```bash
  claude mcp add --transport stdio --scope user dishsoap -- /path/to/DishSoap-0.1.0-Linux-x86_64.AppImage --dishsoap-mcp
  ```

  Everything after `--` is the command and its arguments. `--scope user` makes
  Dish Soap available in all your projects; leave it out to add it to the
  current project only, or use `--scope project` to share it through the
  project's `.mcp.json`.
- **Claude Desktop:** open **Settings**, then **Developer**, then **Edit
  Config**, and add the entry below to `claude_desktop_config.json` (on Linux
  `~/.config/Claude/claude_desktop_config.json`, on macOS
  `~/Library/Application Support/Claude/claude_desktop_config.json`). Quit
  Claude Desktop completely and start it again. (Check that your Claude Desktop
  build supports your operating system; Dish Soap's agent access itself runs on
  Linux and macOS.)
- **Other clients** use the same shape, often in a file called `.mcp.json` or
  `mcp.json`:

```json
{
  "mcpServers": {
    "dishsoap": {
      "command": "/path/to/DishSoap-0.1.0-Linux-x86_64.AppImage",
      "args": ["--dishsoap-mcp"]
    }
  }
}
```

**3. Try it.** With Dish Soap running and agent access on, ask your agent
something like "What's in my Dish Soap project?" The indicator in Dish Soap
changes to **Agent connected**. The client can list the tools even before Dish
Soap is running; calls then explain that the app must be running with agent
access turned on. The helper reconnects by itself when Dish Soap restarts or
access is turned back on.

**If it doesn't connect:** check that Dish Soap is running and Settings >
General > Agent access is not Off; that the path in your client's config is
absolute and correct (run the same command with `--print-socket` in a terminal:
it should print a socket path and exit); and your client's MCP log, where the
helper's own messages appear.

Options: `--socket <absolute path>` (or the `DISHSOAP_AGENT_SOCKET` environment
variable with an absolute path, which the app honours too) uses another socket;
its folder must already be private to you or not exist yet. `--print-socket`
prints the path that would be used.

## Tools

Positions are in **beats**: quarter notes counted from the song start, starting
at 0, with `bar.beat.tick` alongside (ticks are thousandths of a beat) and
seconds too. Note velocities are MIDI 1–127. Ids come from the read tools; the
master bus is the track `"master"`, and its native EQ, compressor and limiter
are the plug-ins `"master:eq"`, `"master:compressor"` and `"master:limiter"`.

**Reading** (needs *Read only* or more):

| Tool | What it does |
| --- | --- |
| `get_guide` | The guide for agents: with no topic, the essentials and the list of topics; with a topic, that section. Recipes for common requests (add reverb, mix a song, make it louder, fix mud, punchier drums, start a song in a genre), how to write parts and mix, and an entry per bundled plug-in saying what it sounds like and how to use it. |
| `get_project_summary` | Tracks (kind, mix, routing, sends, clips, plug-ins with a capped parameter list), the master bus (fader, native strip, inserts), tempo / time-signature / key maps, markers, transport state. |
| `get_track_details` | One track, or `"master"`, in full: input stage, automation lanes (by name), every clip in timeline order (MIDI notes included; `includeClips: false` leaves them out), the drum pads of a drum-mode MIDI track, and plug-in parameters with their displayed values (filterable by name; VST3 "MIDI CC" stand-in parameters are counted rather than listed). Linked clips share a `linkGroup`. |
| `get_automation` | A track's or the master's automation lanes with their points: what each lane controls, its unit and range, and each point's beat, value (with the plug-in's own text) and curve. |
| `list_installed_plugins` | Plug-ins from the last scan, filterable by text and instrument/effect. Loads nothing. |
| `get_plugin_info` | One plug-in in depth: for Dish Soap's bundled plug-ins a one-line description, the drum note map and which parameter sets the output level (with a `warning` if the loaded copy lacks a parameter that description relies on, a sign of an older build); factory programs; every parameter with its range as the plug-in displays it. Bundled plug-ins can be inspected without inserting them; third-party plug-ins once inserted. |
| `analyze_mix` | Offline render of up to 600 s through the export path, then integrated loudness (BS.1770-4 gating), maximum short-term loudness, true peak, sample peak, samples over full scale and where, and an octave-band spectrum. With `tracks`, each listed track is also measured alone (as in a stem export) without touching solo or mute. Values that silence or a short range cannot have are `null`. |
| `get_undo_history` | Undo and redo steps, most recent first, marking the ones an agent made. |
| `get_request_status` | What became of a save, export or audio import request. |

**Editing** (needs *Read and edit*):

| Tool | What it does |
| --- | --- |
| `create_track` / `create_midi_track` / `delete_track` | Add a MIDI, audio, bus or return track (a MIDI track plays through the built-in synth until it has an instrument), or delete a track with its clips and plug-ins (never the last one). |
| `rename_track` | Rename a track. |
| `set_track_output` | Route a track's output to the master or into a bus or return track. |
| `set_send` / `remove_send` | Add a send to a bus or return track or change its level, pre/post-fader, on and pan; remove one. |
| `add_midi_clip` | Add a MIDI clip with notes to a MIDI track. |
| `duplicate_clip` | Repeat a clip `count` times back to back, or from `startBeat`, optionally onto another track of the same kind; `linked` copies share their notes. |
| `move_clip` / `delete_clip` | Move a clip in time and/or to another track of the same kind; delete one or more clips. |
| `edit_midi_notes` | Change an existing MIDI clip: remove notes (all, or by pitch and start), transpose, quantize starts, scale velocities, add notes. |
| `set_clip` | Rename a clip, set its gain (−24 to +12 dB) or mute it, or change a MIDI clip's length. |
| `set_track_mix` | Fader gain (−60 to +6 dB), pan, mute, solo and automation mode of a track; on `"master"`, the master fader (it sits after the master inserts) and automation mode. |
| `set_automation` / `clear_automation` | Write points into one automation lane, or remove them (a range, or the whole lane). See *Automation* below. |
| `add_plugin` / `remove_plugin` | Insert an installed plug-in on a track or the master bus (instruments on MIDI tracks, replacing one needs `replaceInstrument`; MIDI effects before the instrument; audio effects at the end of the chain), or remove one. |
| `set_plugin_enabled` | Bypass a plug-in or switch it back on, including the master strip modules. |
| `set_plugin_parameter` | Set one parameter by index or name, either normalised (`value`, 0–1) or as the plug-in displays it (`displayValue`, e.g. `"-1.0 dB"`); the plug-in converts the text itself. |
| `set_plugin_program` | Load one of a plug-in's factory programs by index or name. |
| `set_tempo`, `set_time_signature`, `set_key_signature` | Set the value at the song start or add a change later on (key and meter changes sit on bar lines). |
| `add_marker` / `delete_timeline_item` | Add a marker, or a section with a length; delete a marker, or a tempo, meter or key change (the song-start values can only be changed). |
| `undo` / `redo` | Step back or forward through **agent** steps only, stopping at the first edit the user made. |
| `set_transport` | Move the playhead, set or switch the loop, switch the metronome, start or stop playback. Not undo steps; playback is heard on your speakers. |
| `request_save` / `request_export` / `request_import_audio` | Ask the user to save, to export the mix, or to pick an audio file for an audio track, through Dish Soap's own dialogs (see below). |

Every editing call is **exactly one undo step** named `Agent: …` (for example
*Undo Agent: Repeat clip 3 times* in the Edit menu), however many changes it
makes, so Undo reverts exactly what that call did. A call that turns out to
change nothing (setting a value it already has) leaves **no** step, keeps the
user's redo history, and returns `"changed": false`. Arguments are validated
before anything changes; a rejected call leaves the project and its undo
history untouched.

`analyze_mix` is refused while Dish Soap is playing, recording, exporting or
already rendering for an agent (the transport then reports `busy` rather than
`playing`), and whenever edits are refused because you are in the middle of
something (a dialog, menu, file chooser, or the Settings or Export window).
During the render Dish Soap shows a progress window with **Cancel**, its audio
output is silent, and afterwards the playhead is put back where it was. If the
agent disconnects before the result is ready, the render stops and the rest of
the request is skipped. The render uses
the same preparation as Export, so it measures what an export would contain.
Each render starts from silence, with notes held across `startSeconds` already
sounding, as playback from that point plays them.
Renders are not yet bit-identical run to run (free-running modulation in some
plug-ins), so true peak can differ by a few hundredths of a dB between runs for
the mix and by up to a few tenths for a single track with such a plug-in. A bus
or return track measured on its own hears nothing: the tracks and sends that
feed it are not part of its stem, and the result says so.

`set_plugin_parameter` takes `displayValue` as the plug-in displays it. For a
parameter with named steps (a waveform, a note division such as `1/8.`) the
text must be one of its choices, which `get_plugin_info` lists; anything else
is refused rather than guessed.

`add_plugin` loads the plug-in at once and changes nothing if it fails to load.
Plug-in scans do not record whether an effect is a MIDI effect (and hosted VST3s
never say so), so after loading it checks the plug-in's MIDI connections: one
that takes MIDI in and sends MIDI out goes before the instrument, one that takes
no MIDI is an audio effect whatever its name. An agent can override this with
`slot` (`midiEffect` or `audioEffect`).
When it replaces an instrument, removes a plug-in or deletes a track, the
plug-ins' current state is kept with the project first, so Undo brings back how
they sounded. Only plug-ins from Dish Soap's last scan that are enabled in the
plug-in manager can be added. `get_plugin_info` loads a temporary copy only of
Dish Soap's own plug-ins: a third-party plug-in you run isolated would otherwise
run inside the app.

### Automation

A lane is named the way you would describe it: `control` `"gain"` (dB, −60 to
+6), `"pan"` (−1 to 1), `"mute"` (0/1 or true/false), `"send"` with `sendTo`
(dB), a plug-in parameter by `pluginId` with `parameterName` or
`parameterIndex` (normalised 0–1, or `displayValue` as the plug-in shows it;
the master strip modules are `"master:eq"` etc.), or the `laneId` that
`get_automation` lists. Points are beats from the song start; values glide
between points, and `curve` (−1 to 1) bends the segment leaving a point.
`set_automation` replaces the lane's points between its first and last new
point by default (`replace: "range"`), or clears the whole lane first
(`"lane"`), or only replaces points at the same beats (`"none"`). Lanes play
back unless the track's automation mode is Off; `set_track_mix` sets the mode.
`clear_automation` removes points (and an emptied lane); a plug-in parameter
then keeps the value the automation last gave it until something sets it.
`set_plugin_parameter` on an automated parameter says so (`automated: true`),
since playback follows the lane. Trim lanes and dual-pan lanes are listed but
read-only for agents.

### Saving, exporting and importing audio

Agents cannot read or write files. Each of these requests brings Dish Soap to
the front (or, where the window manager prevents that, marks it as wanting
attention). `request_save` shows a confirmation in Dish Soap
(and, for an untitled project, the usual Save dialog); `request_export` opens
the **Export mix** window, titled *requested by an agent*, filled in with the
suggested range, format, normalisation, tail and sample rate. Nothing is written
unless you confirm, and you can change any option or choose another file. Both
return a `requestId` at once; `get_request_status` then reports
`waitingForUser`, `done` (with the file and, for exports, the true peak),
`queued` (you added the export to the export queue), `cancelled` or `failed`.
`request_import_audio` opens Dish Soap's file chooser, titled *requested by an
agent*; the file you pick lands on the audio track and beat the agent named,
and `done` carries the new `clipId`. The import is your own undo step, not an
agent step.

There are still no tools that open projects, scan for plug-ins, change
settings, or set up sidechains.

## Security model

- **Opt-in.** Access is off until you choose otherwise, and off means the socket
  does not exist. Turning it off, or resetting settings, disconnects every agent
  at once.
- **Local only.** The only transport is a Unix domain socket. Neither process
  opens a TCP or UDP port, and the app keeps its no-networking build
  (`JUCE_USE_CURL=0`); the helper links only `juce_core`.
- **Your account only.** The socket lives in a per-user folder that must be
  owned by you and closed to others (mode `0700`; Linux:
  `$XDG_RUNTIME_DIR/dishsoap-<uid>/agent.sock`, macOS:
  `$TMPDIR/dishsoap-<uid>/agent.sock`, falling back to `/tmp/dishsoap-<uid>/`).
  The socket itself is `0600`. The app checks each connecting process's user id
  (`SO_PEERCRED` / `getpeereid`) and the helper checks the app's, so neither
  side talks to another user's process, and the helper refuses a folder anyone
  else could have prepared. Sockets are close-on-exec, so plug-in workers and
  other child processes never inherit them. Connections are non-blocking, so a
  frozen Dish Soap cannot hang the helper.
- **What that trusts.** While access is on, any program running under your
  account can connect, just as it could already read or change your project
  files. The indicator shows every connection.
- **Limited, reversible edits.** Edits require *Read and edit*, run on the
  app's main thread through the same model and undo history as the UI, and are
  refused while recording, exporting or bouncing, while an analysis render is
  running, and while you are in the middle of something: a dialog, menu or file
  chooser, or one of Dish Soap's own windows such as Settings or Export (the
  tuner, oscilloscope and help windows do not count). Each call is one undo
  step, and agents can only undo their own steps. Agents never save, export or
  import by themselves; you confirm each one in Dish Soap. Transport requests
  (playhead, loop, metronome, play/stop) are not edits and have no undo step;
  they act exactly like the transport buttons and need *Read and edit* too.
- **Bounded requests.** A request is at most 1 MiB, at most four agents can be
  connected, a MIDI clip or note edit takes at most 4096 notes, an automation
  call at most 4096 points, a clip is
  repeated at most 256 times per call, and one analysis covers at most 600
  seconds (and 16 tracks).
- **Plug-ins run as usual.** An inserted plug-in runs its own code exactly as if
  you had added it yourself (isolated in a worker process when plug-in
  isolation is on).
- **Project text is data.** Track names, clip names and markers are passed to
  the agent as they are. Treat agent edits like any other change you review.

## Notes and limits

- Plug-in parameter changes are undone through Dish Soap's undo history even
  though the value lives in the plug-in. If the plug-in has since been removed
  or failed to reload, undoing that step does nothing.
- A parameter change made by an agent while the transport is playing behaves
  like touching the control: in Touch, Latch or Write automation modes it is
  recorded as automation.
- Windows support (a named pipe with the same rules) is not implemented.
- If Dish Soap is killed outright, the socket file can stay behind; the next
  start replaces it. A normal quit, `SIGTERM` or `SIGHUP` removes it.
- Sidechains, VCA and folder assignments, and clip automation (envelopes
  inside clips) have no tools yet.
- The app ↔ helper protocol is versioned (`hello` carries the protocol number);
  use the helper built with your Dish Soap.

## For maintainers

Code lives in `src/app/agent/`:

- `AgentProtocol.h`: framing and the three app methods (`hello`, `callTool`,
  `ping`), one compact JSON-RPC 2.0 object per line.
- `AgentSocket.*`: the private folder and socket rules above.
- `AgentServer.*`: the app's listener; requests run on the message thread.
- `AgentToolCatalog.*`: the single list of tools and JSON schemas used by both
  processes.
- `AgentTools.cpp` (read tools, shared helpers, dispatch), `AgentEditTools.cpp`
  (tracks, routing, clips, notes, mix, plug-ins), `AgentAutomationTools.cpp`
  (automation lanes, transport), `AgentProjectTools.cpp` (plug-in info,
  timeline, undo, save/export/import requests), `AgentToolSupport.h`,
  `AgentHost.h`, `AgentAnalysis.*`: GUI-free handlers and measurements;
  `MainComponent`'s `AgentBridge` implements `AgentHost`.
- `BundledPluginGuide.h`: descriptions, drum note maps and output parameters of
  the bundled plug-ins; update it when a bundled plug-in is added or changes.
- `docs/AGENT_GUIDE.md` is built into the app (`DishSoapAgentGuide`) and served
  by `get_guide`; `AgentGuide.*` splits it into sections, and `get_plugin_info`
  adds a bundled plug-in's `### <product>` entry. Update the entry when a
  plug-in's sound, parameters or programs change; `AgentAccessTests` checks that
  every bundled plug-in has one.
- One call, one undo step: handlers wrap their edits in `EditStep`, which holds
  a `ProjectModel::ScopedUndoStep`. Model methods that open a step of their own
  call `ProjectModel::beginUndoStep()`, which joins the outer step instead.
- `McpSession.*`, `AgentClient.*`, `McpBridgeMain.cpp`: the helper.

`AgentAccessTests` covers the handlers against a bare `ProjectModel`, the
loudness and spectrum measurements, the MCP session, and the socket transport
end to end. To try the helper by hand with the app running and access on:

```bash
printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}}' '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"get_project_summary","arguments":{}}}' | ./dishsoap-mcp
```
