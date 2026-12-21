#include "AgentToolCatalog.h"
#include "AgentProtocol.h"

namespace dishsoap::agent
{
    namespace
    {
        // Shared schema fragments.
        constexpr const char* noteItemSchema = R"json({
            "type": "object",
            "properties": {
                "pitch": { "type": "integer", "minimum": 0, "maximum": 127, "description": "MIDI note number; 60 = middle C." },
                "startBeat": { "type": "number", "minimum": 0, "description": "Beats from the clip start." },
                "lengthBeats": { "type": "number", "exclusiveMinimum": 0 },
                "velocity": { "type": "integer", "minimum": 1, "maximum": 127, "default": 100 }
            },
            "required": ["pitch", "startBeat", "lengthBeats"],
            "additionalProperties": false
        })json";

        juce::String withNotes (const char* schema)
        {
            return juce::String (schema).replace ("\"$NOTE\"", noteItemSchema);
        }
    }

    const std::vector<ToolSpec>& toolCatalog()
    {
        // Positions are beats: quarter notes counted from the song start (0-based).
        static const juce::String addMidiClipSchema = withNotes (R"json({
            "type": "object",
            "properties": {
                "track": { "type": "string", "description": "Id or exact name of a MIDI track." },
                "startBeat": { "type": "number", "minimum": 0 },
                "lengthBeats": { "type": "number", "exclusiveMinimum": 0, "maximum": 4096 },
                "name": { "type": "string", "maxLength": 128 },
                "notes": { "type": "array", "maxItems": 4096, "items": "$NOTE" }
            },
            "required": ["track", "startBeat", "lengthBeats"],
            "additionalProperties": false
        })json");

        static const juce::String editNotesSchema = withNotes (R"json({
            "type": "object",
            "properties": {
                "clipId": { "type": "string" },
                "removeAll": { "type": "boolean", "default": false, "description": "Remove every note the clip shows first." },
                "remove": {
                    "type": "array", "maxItems": 4096,
                    "items": {
                        "type": "object",
                        "properties": {
                            "pitch": { "type": "integer", "minimum": 0, "maximum": 127 },
                            "startBeat": { "type": "number", "minimum": 0, "description": "Beats from the clip start." }
                        },
                        "required": ["pitch", "startBeat"],
                        "additionalProperties": false
                    }
                },
                "transpose": { "type": "integer", "minimum": -127, "maximum": 127, "description": "Semitones, applied to the notes that remain." },
                "quantizeBeats": { "type": "number", "exclusiveMinimum": 0, "maximum": 16, "description": "Snap note starts to this grid, e.g. 0.25 = sixteenths." },
                "velocityScale": { "type": "number", "minimum": 0, "maximum": 4, "description": "Multiply velocities, e.g. 0.8." },
                "add": { "type": "array", "maxItems": 4096, "items": "$NOTE" }
            },
            "required": ["clipId"],
            "additionalProperties": false
        })json");

        static const std::vector<ToolSpec> tools {
            // ── Guidance ──────────────────────────────────────────────────
            {
                "get_guide",
                "Guide for agents",
                "Dish Soap's guide for agents: how to help someone who is new to music "
                "production, step-by-step recipes for common requests (add reverb to a track, mix "
                "a song, make it louder, fix a muddy mix, make drums punchier, start a song in a "
                "genre), how a project is organised, how to write parts and mix, and what every "
                "bundled plug-in sounds like and how to play and set it. Call it with no topic "
                "first: it returns the essentials and the list of topics. Then pass a topic (a "
                "section title, a recipe, or a plug-in name such as \"Guitar\" or \"Dish Soap "
                "Reverb\") for that section. Read-only.",
                R"json({
                    "type": "object",
                    "properties": {
                        "topic": {
                            "type": "string",
                            "description": "A topic from the list returned with no topic: a section or recipe title, or a bundled plug-in's name."
                        }
                    },
                    "additionalProperties": false
                })json",
                false, true
            },
            // ── Reading ───────────────────────────────────────────────────
            {
                "get_project_summary",
                "Project summary",
                "Summarise the project open in Dish Soap: tracks (kind, mix, routing, sends), "
                "their clips and plug-ins (with a capped list of parameters), the master bus "
                "(fader, native EQ/compressor/limiter strip, inserts), tempo, time-signature "
                "and key maps, markers, and the transport state. Musical positions are in beats "
                "(quarter notes from the song start, 0-based) with bar.beat.tick alongside; "
                "seconds are given too. Ids in the result are what the other tools expect.",
                R"json({
                    "type": "object",
                    "properties": {
                        "maxParametersPerPlugin": {
                            "type": "integer", "minimum": 0, "maximum": 256, "default": 16,
                            "description": "How many parameters to list per plug-in (get_track_details lists them all)."
                        },
                        "maxClipsPerTrack": {
                            "type": "integer", "minimum": 0, "maximum": 1000, "default": 64,
                            "description": "How many clips to list per track."
                        }
                    },
                    "additionalProperties": false
                })json",
                false, true
            },
            {
                "get_track_details",
                "Track details",
                "Everything about one track, or the master bus (track \"master\"): mix and input "
                "settings, routing and sends, every clip in timeline order (MIDI clips include "
                "their notes), the drum pads of a drum-mode MIDI track, its automation lanes (by "
                "name; get_automation lists their points), and every parameter of each plug-in "
                "with its current value (VST3 MIDI CC stand-in parameters are left out and "
                "counted). Note positions are beats relative to the clip start; velocities are "
                "MIDI 1-127.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": {
                            "type": "string",
                            "description": "Track id from get_project_summary (preferred), the track's exact name, or \"master\"."
                        },
                        "includeClips": { "type": "boolean", "default": true, "description": "false leaves the clip list out (clipCount stays)." },
                        "includeNotes": { "type": "boolean", "default": true },
                        "maxNotesPerClip": {
                            "type": "integer", "minimum": 0, "maximum": 4096, "default": 512
                        },
                        "maxParametersPerPlugin": {
                            "type": "integer", "minimum": 0, "maximum": 10000, "default": 256
                        },
                        "parameterQuery": {
                            "type": "string",
                            "description": "Only list parameters whose name contains this text (case-insensitive)."
                        }
                    },
                    "required": ["track"],
                    "additionalProperties": false
                })json",
                false, true
            },
            {
                "list_installed_plugins",
                "Installed plug-ins",
                "List the plug-ins Dish Soap knows about from its last scan (name, maker, format, "
                "instrument or effect), including a capability description and usage tip for every "
                "bundled Dish Soap plug-in. query also searches descriptions (e.g. \"piano\", \"pad\", "
                "\"choir\", \"808\", \"guitar\"). Read-only; does not load anything. midiEffect is a "
                "guess from the scan and can miss MIDI effects; add_plugin checks the loaded plug-in. "
                "get_plugin_info describes one plug-in in full depth.",
                R"json({
                    "type": "object",
                    "properties": {
                        "query": {
                            "type": "string",
                            "description": "Case-insensitive filter on name, manufacturer, category, or bundled plug-in description."
                        },
                        "kind": { "type": "string", "enum": ["any", "instrument", "effect"], "default": "any" },
                        "includeDisabled": { "type": "boolean", "default": false },
                        "limit": { "type": "integer", "minimum": 1, "maximum": 1000, "default": 100 }
                    },
                    "additionalProperties": false
                })json",
                false, true
            },
            {
                "get_plugin_info",
                "Plug-in details",
                "Describe one plug-in: a one-line description and drum note map for Dish Soap's "
                "bundled plug-ins, which parameter sets its output level, its factory programs "
                "(presets) and every parameter with its range as the plug-in displays it. Pass "
                "pluginId for a plug-in in the project (including the master strip modules "
                "\"master:eq\", \"master:compressor\", \"master:limiter\"), or plugin for an "
                "installed one; bundled plug-ins are inspected without inserting them.",
                R"json({
                    "type": "object",
                    "properties": {
                        "pluginId": { "type": "string", "description": "A plug-in in the project." },
                        "plugin": { "type": "string", "description": "An installed plug-in's identifier (preferred) or exact name." },
                        "parameterQuery": { "type": "string", "description": "Only list parameters whose name contains this text." },
                        "maxParameters": { "type": "integer", "minimum": 0, "maximum": 10000, "default": 512 },
                        "maxPrograms": { "type": "integer", "minimum": 0, "maximum": 10000, "default": 256 }
                    },
                    "additionalProperties": false
                })json",
                false, true
            },
            {
                "analyze_mix",
                "Analyse mix",
                "Render a time range offline (the same path as Export) and measure it: integrated "
                "loudness (LUFS, ITU-R BS.1770-4 gating), maximum short-term loudness, true peak "
                "(dBTP), sample peak, crest factor (dB), stereo correlation (full and below 150 Hz), "
                "stereo width, L/R balance (dB), samples over full scale with where they occur, and "
                "a coarse octave-band spectrum. Values that silence cannot have are null. With tracks, each "
                "listed track is also rendered alone through its own routing and the master, as in "
                "a stem export, without changing solo or mute. Dish Soap shows a progress window "
                "and its output is silent while rendering; the playhead is put back afterwards. "
                "Refused while playing or recording. At most 600 seconds per call.",
                R"json({
                    "type": "object",
                    "properties": {
                        "startSeconds": { "type": "number", "minimum": 0, "default": 0 },
                        "lengthSeconds": {
                            "type": "number", "exclusiveMinimum": 0, "maximum": 600,
                            "description": "Defaults to the end of the last clip."
                        },
                        "tracks": {
                            "type": "array", "maxItems": 16, "items": { "type": "string" },
                            "description": "Track ids or names to measure one by one."
                        },
                        "includeMix": {
                            "type": "boolean",
                            "description": "Also measure the full mix. Defaults to true without tracks, false with them."
                        }
                    },
                    "additionalProperties": false
                })json",
                false, true
            },
            {
                "get_undo_history",
                "Undo history",
                "List Dish Soap's undo and redo steps, most recent first, marking the ones an "
                "agent made. Agents can undo and redo only their own steps.",
                R"json({
                    "type": "object",
                    "properties": {
                        "limit": { "type": "integer", "minimum": 1, "maximum": 200, "default": 20 }
                    },
                    "additionalProperties": false
                })json",
                false, true
            },
            {
                "get_request_status",
                "Save/export request status",
                "Report what happened to request_save, request_export and request_import_audio "
                "calls: waitingForUser, done (with the file; for exports the true peak, for "
                "imports the new clipId), queued, cancelled or failed.",
                R"json({
                    "type": "object",
                    "properties": {
                        "requestId": { "type": "string", "description": "Leave out to list this session's recent requests." }
                    },
                    "additionalProperties": false
                })json",
                false, true
            },

            // ── Tracks and clips ──────────────────────────────────────────
            {
                "create_midi_track",
                "Create MIDI track",
                "Add a MIDI track at the end of the track list. It plays through the built-in "
                "synth until an instrument is added. One undo step in Dish Soap.",
                R"json({
                    "type": "object",
                    "properties": {
                        "name": { "type": "string", "maxLength": 128, "description": "Defaults to \"MIDI <n>\"." }
                    },
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "delete_track",
                "Delete track",
                "Delete a track with its clips and plug-ins. Tracks routed into it fall back to "
                "the master and sends to it are removed. One undo step restores everything. The "
                "last remaining track cannot be deleted.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string", "description": "Track id or exact name." }
                    },
                    "required": ["track"],
                    "additionalProperties": false
                })json",
                true, false, true
            },
            {
                "add_midi_clip",
                "Add MIDI clip",
                "Create a MIDI clip on a MIDI track and fill it with notes, as one undo step. "
                "startBeat is the clip position in beats from the song start; each note's "
                "startBeat is relative to the clip start. To repeat a pattern, add it once and "
                "use duplicate_clip with count.",
                addMidiClipSchema.toRawUTF8(),
                true, false
            },
            {
                "duplicate_clip",
                "Duplicate clip",
                "Copy a clip count times, back to back after the original (or from startBeat, "
                "optionally on another track of the same kind), as one undo step. Copies are "
                "independent unless linked is true, in which case they share the original's "
                "notes or audio and change with it.",
                R"json({
                    "type": "object",
                    "properties": {
                        "clipId": { "type": "string" },
                        "count": { "type": "integer", "minimum": 1, "maximum": 256, "default": 1 },
                        "startBeat": { "type": "number", "minimum": 0, "description": "Where the first copy starts; defaults to the end of the original." },
                        "track": { "type": "string", "description": "Track id or name for the copies; defaults to the original's track." },
                        "linked": { "type": "boolean", "default": false }
                    },
                    "required": ["clipId"],
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "move_clip",
                "Move clip",
                "Move a clip to a new start beat and/or another track of the same kind (MIDI or "
                "audio), as one undo step.",
                R"json({
                    "type": "object",
                    "properties": {
                        "clipId": { "type": "string" },
                        "startBeat": { "type": "number", "minimum": 0 },
                        "track": { "type": "string", "description": "Track id or exact name." }
                    },
                    "required": ["clipId"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "delete_clip",
                "Delete clips",
                "Delete one or more clips from the timeline, as one undo step. Nothing is deleted "
                "if any id is unknown.",
                R"json({
                    "type": "object",
                    "properties": {
                        "clipId": { "type": "string" },
                        "clipIds": { "type": "array", "maxItems": 1024, "items": { "type": "string" } }
                    },
                    "additionalProperties": false
                })json",
                true, false, true
            },
            {
                "edit_midi_notes",
                "Edit MIDI notes",
                "Change the notes of an existing MIDI clip, as one undo step. In order: remove "
                "notes (all, or by pitch and start), then transpose, quantize starts and scale "
                "velocities of the notes that remain, then add new notes. Positions are beats "
                "from the clip start. Clips linked to this one share its notes and change too.",
                editNotesSchema.toRawUTF8(),
                true, false
            },

            // ── Mix and plug-ins ──────────────────────────────────────────
            {
                "set_track_mix",
                "Set track mix",
                "Set any of a track's fader gain, pan, mute, solo and automation mode, or the "
                "master fader and automation mode (track \"master\"; its fader sits after the "
                "master inserts), as one undo step. Values that already match change nothing and "
                "make no undo step. Automation plays back in every mode except off.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string", "description": "Track id or exact name, or \"master\"." },
                        "gainDb": { "type": "number", "minimum": -60, "maximum": 6 },
                        "pan": { "type": "number", "minimum": -1, "maximum": 1, "description": "-1 = hard left, 0 = centre, 1 = hard right." },
                        "mute": { "type": "boolean" },
                        "solo": { "type": "boolean" },
                        "automationMode": {
                            "type": "string", "enum": ["off", "read", "touch", "latch", "write", "trim"],
                            "description": "read plays the lanes back; off ignores them. touch, latch, write and trim also record the user's moves while playing."
                        }
                    },
                    "required": ["track"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "add_plugin",
                "Add plug-in",
                "Insert an installed plug-in on a track or the master bus, as one undo step. "
                "Instruments go on MIDI tracks (one per track), MIDI effects before the "
                "instrument on MIDI tracks, and audio effects at the end of any track's "
                "chain. The plug-in is loaded straight away; if it fails to load, nothing "
                "changes. The result includes the plug-in's description, usage tip, factory "
                "programs (presets), drum noteMap (when applicable), and first parameters.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": {
                            "type": "string",
                            "description": "Track id or exact name, or \"master\" for the master bus."
                        },
                        "plugin": {
                            "type": "string",
                            "description": "identifier from list_installed_plugins (preferred), or the plug-in's exact name."
                        },
                        "replaceInstrument": {
                            "type": "boolean", "default": false,
                            "description": "Allow replacing the track's current instrument."
                        },
                        "slot": {
                            "type": "string", "enum": ["auto", "midiEffect", "audioEffect"], "default": "auto",
                            "description": "For effects: auto checks how the loaded plug-in handles MIDI. Override only if that places it wrongly."
                        }
                    },
                    "required": ["track", "plugin"],
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "remove_plugin",
                "Remove plug-in",
                "Remove a plug-in from its track or the master bus, as one undo step (Undo "
                "brings it back as it sounds now). The master strip's EQ, compressor and "
                "limiter cannot be removed; switch them off with set_plugin_enabled.",
                R"json({
                    "type": "object",
                    "properties": {
                        "pluginId": { "type": "string" }
                    },
                    "required": ["pluginId"],
                    "additionalProperties": false
                })json",
                true, false, true
            },
            {
                "set_plugin_enabled",
                "Bypass or enable plug-in",
                "Switch a plug-in on or bypass it (enabled: false), as one undo step. Also "
                "switches the master strip modules \"master:eq\", \"master:compressor\" and "
                "\"master:limiter\".",
                R"json({
                    "type": "object",
                    "properties": {
                        "pluginId": { "type": "string" },
                        "enabled": { "type": "boolean" }
                    },
                    "required": ["pluginId", "enabled"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "set_plugin_parameter",
                "Set plug-in parameter",
                "Set one parameter of a loaded plug-in, as one undo step: either value "
                "(normalised 0 to 1) or displayValue, the value as you would type it into the "
                "plug-in (\"-1.0 dB\", \"250 Hz\", \"Saw\"), which the plug-in converts itself. "
                "Identify the parameter by index or exact name. The result shows the value as "
                "the plug-in displays it and the parameter's range.",
                R"json({
                    "type": "object",
                    "properties": {
                        "pluginId": { "type": "string", "description": "Plug-in id from get_project_summary or get_track_details, or a master strip module such as \"master:limiter\"." },
                        "parameterIndex": { "type": "integer", "minimum": 0 },
                        "parameterName": { "type": "string" },
                        "value": { "type": "number", "minimum": 0, "maximum": 1 },
                        "displayValue": { "type": ["string", "number"], "description": "As the plug-in shows it, e.g. \"-1.0 dB\" or -1." }
                    },
                    "required": ["pluginId"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "set_plugin_program",
                "Load plug-in program",
                "Load one of a plug-in's factory programs (presets) by index or name, as one "
                "undo step that restores the previous settings. get_plugin_info lists them.",
                R"json({
                    "type": "object",
                    "properties": {
                        "pluginId": { "type": "string" },
                        "program": { "type": ["integer", "string"], "description": "Program index or exact name." }
                    },
                    "required": ["pluginId", "program"],
                    "additionalProperties": false
                })json",
                true, true
            },

            // ── Timeline ──────────────────────────────────────────────────
            {
                "set_tempo",
                "Set tempo",
                "Set the tempo at the song start (atBeat 0) or add/change a tempo change at "
                "another beat, as one undo step. rampToNext makes the tempo glide to the next "
                "change. Clips keep their musical positions.",
                R"json({
                    "type": "object",
                    "properties": {
                        "bpm": { "type": "number", "minimum": 20, "maximum": 300 },
                        "atBeat": { "type": "number", "minimum": 0, "default": 0 },
                        "rampToNext": { "type": "boolean" }
                    },
                    "required": ["bpm"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "set_time_signature",
                "Set time signature",
                "Set the time signature from a bar (1-based; default bar 1), as one undo step.",
                R"json({
                    "type": "object",
                    "properties": {
                        "numerator": { "type": "integer", "minimum": 1, "maximum": 32 },
                        "denominator": { "type": "integer", "enum": [1, 2, 4, 8, 16, 32] },
                        "atBar": { "type": "integer", "minimum": 1, "default": 1 }
                    },
                    "required": ["numerator", "denominator"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "set_key_signature",
                "Set key",
                "Set the song's key from the start, or a key change at a later beat (moved to "
                "the nearest bar line), as one undo step.",
                R"json({
                    "type": "object",
                    "properties": {
                        "root": { "type": "string", "description": "Note name, e.g. \"A\", \"F#\", \"Bb\"." },
                        "mode": { "type": "string", "enum": ["major", "minor"] },
                        "atBeat": { "type": "number", "minimum": 0, "default": 0 }
                    },
                    "required": ["root", "mode"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "add_marker",
                "Add marker or section",
                "Add a named marker at a beat, or a section (with lengthBeats) such as "
                "\"Chorus\", as one undo step.",
                R"json({
                    "type": "object",
                    "properties": {
                        "name": { "type": "string", "maxLength": 128 },
                        "startBeat": { "type": "number", "minimum": 0 },
                        "lengthBeats": { "type": "number", "exclusiveMinimum": 0 }
                    },
                    "required": ["name", "startBeat"],
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "delete_timeline_item",
                "Delete marker or timeline change",
                "Delete a marker or section by id, or a tempo, time-signature or key change at a "
                "beat, as one undo step. The values at the song start can be changed but not "
                "deleted.",
                R"json({
                    "type": "object",
                    "properties": {
                        "markerId": { "type": "string" },
                        "kind": { "type": "string", "enum": ["tempo", "timeSignature", "key"] },
                        "atBeat": { "type": "number", "minimum": 0 }
                    },
                    "additionalProperties": false
                })json",
                true, false, true
            },

            // ── Undo, save and export ─────────────────────────────────────
            {
                "undo",
                "Undo agent steps",
                "Undo the most recent steps, stopping at the first one an agent did not make "
                "(agents never undo the user's own edits).",
                R"json({
                    "type": "object",
                    "properties": {
                        "steps": { "type": "integer", "minimum": 1, "maximum": 100, "default": 1 }
                    },
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "redo",
                "Redo agent steps",
                "Redo steps undone before, stopping at the first one an agent did not make.",
                R"json({
                    "type": "object",
                    "properties": {
                        "steps": { "type": "integer", "minimum": 1, "maximum": 100, "default": 1 }
                    },
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "request_save",
                "Ask the user to save",
                "Ask the user to save the project. Dish Soap shows its own confirmation (and, for "
                "an untitled project, its Save dialog); nothing is written unless the user "
                "confirms. Returns a requestId for get_request_status.",
                R"json({
                    "type": "object",
                    "properties": {},
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "request_export",
                "Ask the user to export",
                "Open Dish Soap's Export mix dialog pre-filled with these options. The user can "
                "change them, chooses the file and confirms; nothing is written otherwise. "
                "Returns a requestId; get_request_status reports the file and true peak.",
                R"json({
                    "type": "object",
                    "properties": {
                        "range": { "type": "string", "enum": ["song", "loop"], "default": "song" },
                        "format": { "type": "string", "enum": ["wav24", "wav16", "flac", "ogg"], "default": "wav24" },
                        "normalize": { "type": "boolean", "default": false, "description": "Normalise to -1 dBTP." },
                        "tail": { "type": "string", "enum": ["auto", "fixed", "none"], "default": "auto" },
                        "sampleRate": { "type": "number", "enum": [0, 44100, 48000, 88200, 96000], "default": 0 }
                    },
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "request_import_audio",
                "Ask the user to import audio",
                "Ask the user to pick an audio file in Dish Soap's own file chooser; it lands on "
                "the given audio track at startBeat (default: the playhead). Agents never read "
                "files themselves. The import is the user's own undo step. Returns a requestId; "
                "get_request_status reports the file and the new clipId.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string", "description": "An audio track's id or exact name (create_track kind \"audio\" makes one)." },
                        "startBeat": { "type": "number", "minimum": 0 }
                    },
                    "required": ["track"],
                    "additionalProperties": false
                })json",
                true, false
            },

            // ── Tracks and routing ────────────────────────────────────────
            {
                "create_track",
                "Create track",
                "Add a track at the end of the track list, as one undo step: midi (plays through "
                "the built-in synth until an instrument is added), audio, bus (tracks output into "
                "it with set_track_output) or return (fed by sends, see set_send). Default names "
                "count tracks of that kind, e.g. \"Return 1\".",
                R"json({
                    "type": "object",
                    "properties": {
                        "kind": { "type": "string", "enum": ["midi", "audio", "bus", "return"] },
                        "name": { "type": "string", "maxLength": 128 }
                    },
                    "required": ["kind"],
                    "additionalProperties": false
                })json",
                true, false
            },
            {
                "rename_track",
                "Rename track",
                "Rename a track, as one undo step.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string", "description": "Track id or exact name." },
                        "name": { "type": "string", "maxLength": 128 }
                    },
                    "required": ["track", "name"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "set_track_output",
                "Route track output",
                "Send a track's output to the master or into a bus or return track, as one undo "
                "step. Routing that would loop back into the track is refused.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string", "description": "Track id or exact name." },
                        "output": { "type": "string", "description": "\"master\", or a bus or return track's id or exact name." }
                    },
                    "required": ["track", "output"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "set_send",
                "Add or change send",
                "Add a send from a track to a bus or return track, or change an existing one "
                "(level, pre/post fader, on, pan), as one undo step. A new send starts at -6 dB, "
                "post-fader and on, before the values given here. Sends that would loop are refused.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string", "description": "The sending track's id or exact name." },
                        "dest": { "type": "string", "description": "A bus or return track's id or exact name." },
                        "levelDb": { "type": "number", "minimum": -60, "maximum": 6 },
                        "preFader": { "type": "boolean" },
                        "on": { "type": "boolean" },
                        "pan": { "type": "number", "minimum": -1, "maximum": 1 }
                    },
                    "required": ["track", "dest"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "remove_send",
                "Remove send",
                "Remove a track's send to a bus or return track, as one undo step.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string" },
                        "dest": { "type": "string" }
                    },
                    "required": ["track", "dest"],
                    "additionalProperties": false
                })json",
                true, false, true
            },
            {
                "set_clip",
                "Change clip",
                "Rename a clip, set its gain or mute it, or change a MIDI clip's length (notes past "
                "a shortened end are kept, unheard), as one undo step.",
                R"json({
                    "type": "object",
                    "properties": {
                        "clipId": { "type": "string" },
                        "name": { "type": "string", "maxLength": 128 },
                        "gainDb": { "type": "number", "minimum": -24, "maximum": 12 },
                        "muted": { "type": "boolean" },
                        "lengthBeats": { "type": "number", "exclusiveMinimum": 0, "maximum": 4096, "description": "MIDI clips only." }
                    },
                    "required": ["clipId"],
                    "additionalProperties": false
                })json",
                true, true
            },

            // ── Automation and transport ──────────────────────────────────
            {
                "get_automation",
                "Automation lanes",
                "List a track's (or the master's) automation lanes with their points: what each "
                "lane controls, its unit and range, and each point's beat, position, value (with "
                "the plug-in's own text for plug-in parameters) and curve. Points are beats from "
                "the song start.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string", "description": "Track id or exact name, or \"master\"." },
                        "laneId": { "type": "string", "description": "Only this lane (laneId as listed)." },
                        "maxPoints": { "type": "integer", "minimum": 0, "maximum": 4096, "default": 1024 }
                    },
                    "required": ["track"],
                    "additionalProperties": false
                })json",
                false, true
            },
            {
                "set_automation",
                "Write automation",
                "Write automation points into one lane, as one undo step. Name the lane by "
                "control (\"gain\" in dB, \"pan\" -1 to 1, \"mute\" 0/1 or true/false, \"send\" "
                "in dB with sendTo), by pluginId with parameterName or parameterIndex (value 0 to 1, "
                "or displayValue as the plug-in shows it; \"master:eq\" etc. for the master strip), "
                "or by laneId from get_automation. replace \"range\" (default) first removes the "
                "lane's points between the first and last new beat, \"lane\" clears the lane, "
                "\"none\" only replaces points at the same beats. Values glide linearly between "
                "points unless curve bends the segment that leaves a point (-1 to 1).",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string", "description": "Track id or exact name, or \"master\". Optional with pluginId." },
                        "control": { "type": "string", "enum": ["gain", "pan", "mute", "send"] },
                        "sendTo": { "type": "string", "description": "With control \"send\": the bus or return the send goes to." },
                        "pluginId": { "type": "string" },
                        "parameterName": { "type": "string" },
                        "parameterIndex": { "type": "integer", "minimum": 0 },
                        "laneId": { "type": "string" },
                        "points": {
                            "type": "array", "minItems": 1, "maxItems": 4096,
                            "items": {
                                "type": "object",
                                "properties": {
                                    "beat": { "type": "number", "minimum": 0 },
                                    "value": { "type": ["number", "boolean"] },
                                    "displayValue": { "type": ["string", "number"], "description": "Plug-in parameters only, e.g. \"2.5 kHz\"." },
                                    "curve": { "type": "number", "minimum": -1, "maximum": 1, "default": 0 }
                                },
                                "required": ["beat"],
                                "additionalProperties": false
                            }
                        },
                        "replace": { "type": "string", "enum": ["range", "lane", "none"], "default": "range" }
                    },
                    "required": ["points"],
                    "additionalProperties": false
                })json",
                true, true
            },
            {
                "clear_automation",
                "Clear automation",
                "Remove a lane's automation points between startBeat and endBeat, or all of them, "
                "as one undo step; an emptied lane is removed. Name the lane as for set_automation.",
                R"json({
                    "type": "object",
                    "properties": {
                        "track": { "type": "string" },
                        "control": { "type": "string", "enum": ["gain", "pan", "mute", "send"] },
                        "sendTo": { "type": "string" },
                        "pluginId": { "type": "string" },
                        "parameterName": { "type": "string" },
                        "parameterIndex": { "type": "integer", "minimum": 0 },
                        "laneId": { "type": "string" },
                        "startBeat": { "type": "number", "minimum": 0 },
                        "endBeat": { "type": "number", "minimum": 0 }
                    },
                    "additionalProperties": false
                })json",
                true, true, true
            },
            {
                "set_transport",
                "Transport",
                "Move the playhead, set or switch the loop (a loop range without on switches the "
                "loop on), switch the metronome, and start or stop playback, in that order. "
                "Playback is heard on the user's speakers. Transport changes are not undo steps. "
                "The result is the transport state afterwards.",
                R"json({
                    "type": "object",
                    "properties": {
                        "action": { "type": "string", "enum": ["play", "stop"] },
                        "positionBeat": { "type": "number", "minimum": 0 },
                        "loop": {
                            "type": "object",
                            "properties": {
                                "on": { "type": "boolean" },
                                "startBeat": { "type": "number", "minimum": 0 },
                                "endBeat": { "type": "number", "minimum": 0 }
                            },
                            "additionalProperties": false
                        },
                        "metronome": { "type": "boolean" }
                    },
                    "additionalProperties": false
                })json",
                true, false
            },
        };
        return tools;
    }

    const ToolSpec* findTool (const juce::String& name)
    {
        for (const auto& tool : toolCatalog())
            if (name == tool.name)
                return &tool;
        return nullptr;
    }

    juce::var toolToMcp (const ToolSpec& tool)
    {
        return Json()
            .set ("name", tool.name)
            .set ("title", tool.title)
            .set ("description", tool.description)
            .set ("inputSchema", juce::JSON::parse (tool.inputSchemaJson))
            .set ("annotations", Json()
                .set ("title", tool.title)
                .set ("readOnlyHint", ! tool.edits)
                .set ("destructiveHint", tool.destructive)
                .set ("idempotentHint", tool.idempotent)
                .set ("openWorldHint", false));
    }

    juce::String serverInstructions()
    {
        return "These tools inspect and edit the project open in the running Dish Soap app on "
               "this computer. Call get_guide first: it explains how to help with requests like "
               "'mix my song' or 'add reverb to the vocal' step by step, and what each bundled "
               "plug-in sounds like. Then use get_project_summary to learn track, clip and "
               "plug-in ids; list_installed_plugins includes descriptions and tips for every "
               "bundled Dish Soap instrument and effect, and add_plugin returns the loaded "
               "plug-in's factory programs (presets) and drum note map. "
               "To avoid dry, basic-MIDI results: choose expressive bundled instruments that fit "
               "the genre (e.g. Electric Garden, Soap Bubbles, Dish Soap Bass, Dish Soap Organ, "
               "Wire Choir, Cabinet of Things, Breath Engine, Ghost Choir, Dish Soap DrumSynth), "
               "always load a fitting factory program with set_plugin_program instead of leaving "
               "Init, pair Dish Soap Guitar with Dish Soap Amp, vary velocities and note lengths "
               "(or insert Dish Soap Humanize), and add shared Reverb/Ping-Pong returns plus EQ "
               "and compression. Beats are quarter "
               "notes counted from the song start (0-based). Edits need 'Read and edit' access "
               "in Dish Soap (Settings > General > Agent access); each call is exactly one undo "
               "step named 'Agent: ...' (or none, with changed: false, when nothing changed), "
               "and agents can undo only their own steps. Edits are refused while Dish Soap "
               "shows a dialog. Saving, exporting and importing audio only happen when the user "
               "confirms them in Dish Soap (request_save, request_export, request_import_audio). "
               "Routing (create_track, set_track_output, set_send), automation (get_automation, "
               "set_automation) and the transport (set_transport) have tools of their own.";
    }
}
