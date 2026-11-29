#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "hosting/PluginRoles.h"
#include <memory>
#include <optional>
#include <vector>

namespace dishsoap
{
    class ProjectModel;
}

namespace dishsoap::agent
{
    struct TransportSnapshot
    {
        bool playing = false;
        bool recording = false;
        double playheadSeconds = 0.0;
        bool loopOn = false;
        double loopStartSeconds = 0.0;
        double loopEndSeconds = 0.0;
        bool metronome = false;
        double sampleRate = 0.0;
        // Non-empty while the engine is busy with something other than the
        // user's playback ("renderingForAgent", "exporting"); playing is then
        // false even though the engine is running.
        juce::String busy;
    };

    // Transport changes an agent asks for; unset fields are left alone.
    struct TransportRequest
    {
        std::optional<double> positionSeconds;
        std::optional<bool> loopOn;
        std::optional<double> loopStartSeconds, loopEndSeconds;   // both or neither
        std::optional<bool> metronome;
        std::optional<bool> play;   // true = play, false = stop
    };

    struct ParameterInfo
    {
        int index = 0;
        juce::String name;
        juce::String text;       // the value as the plug-in displays it
        juce::String label;      // unit, e.g. "dB"
        float value = 0.0f;      // normalised 0..1
        float defaultValue = 0.0f;
        int numSteps = 0;        // 0 = continuous
        bool discrete = false;
        bool automatable = true;
        // How the plug-in displays its range ends and default; empty when the
        // host could not ask (tests, some formats).
        juce::String minText, maxText, defaultText;
        juce::StringArray valueStrings;   // choices of a discrete parameter, when it names them
    };

    // A plug-in's factory programs (presets), as its host interface reports them.
    struct ProgramInfo
    {
        int current = -1;
        juce::StringArray names;
    };

    struct InstalledPlugin
    {
        juce::String name;
        juce::String manufacturer;
        juce::String format;
        juce::String category;
        juce::String version;
        juce::String identifier;
        bool instrument = false;
        bool midiEffect = false;   // goes in the MIDI-effect slot before the instrument
        bool disabled = false;
    };

    // What a temporary, never-inserted instance of an installed plug-in shows.
    struct PluginProbe
    {
        std::vector<ParameterInfo> parameters;
        ProgramInfo programs;
        plugin_roles::MidiTraits midi;
    };

    struct RenderResult
    {
        juce::AudioBuffer<float> audio;   // stereo
        double sampleRate = 0.0;
        juce::String error;               // non-empty = nothing was rendered
    };

    // A save or export an agent asked for. The app shows its own dialog and
    // nothing happens until the user confirms there.
    struct UserRequest
    {
        juce::String id;
        juce::String kind;      // "save" | "export" | "importAudio"
        juce::String state;     // "waitingForUser" | "done" | "queued" | "cancelled" | "failed"
        juce::String detail;    // what happened, for the agent
        juce::String file;      // the saved, exported or imported file once known
        std::optional<double> truePeakDb;   // exports
        juce::String clipId;    // imports: the clip the file became
        juce::Time created;
    };

    // Options an agent may suggest for an export; the user can change them.
    struct ExportRequest
    {
        juce::String range = "song";    // "song" | "loop"
        juce::String format = "wav24";  // "wav24" | "wav16" | "flac" | "ogg"
        bool normalize = false;
        juce::String tail = "auto";     // "auto" | "fixed" | "none"
        double sampleRate = 0.0;        // 0 = the device rate
    };

    // Where an audio file the user picks for an agent should land.
    struct ImportAudioRequest
    {
        juce::String trackId;           // an audio track
        double startSeconds = 0.0;
    };

    // Live plug-in parameters. Held by undo actions through a weak_ptr, so an
    // undo step that outlives the app's plug-in instances becomes a no-op.
    class PluginParameterAccess
    {
    public:
        virtual ~PluginParameterAccess() = default;
        // std::nullopt when the plug-in has no live instance (missing or failed).
        virtual std::optional<std::vector<ParameterInfo>> getParameters (const juce::String& pluginId) = 0;
        virtual bool setParameter (const juce::String& pluginId, int index, float normalisedValue) = 0;

        // The normalised value the plug-in itself would set for a typed-in
        // display value ("-1.0 dB", "250 Hz", "Saw"). std::nullopt when the
        // plug-in or parameter is unknown.
        virtual std::optional<float> valueForText (const juce::String& /*pluginId*/, int /*index*/,
                                                   const juce::String& /*text*/) { return std::nullopt; }

        // How the plug-in would display a normalised value (for automation
        // points); empty when unknown.
        virtual juce::String textForValue (const juce::String& /*pluginId*/, int /*index*/,
                                           float /*normalisedValue*/) { return {}; }

        // The parameter's stable id inside its plug-in, which the master
        // strip's native automation lanes are keyed by; empty when unknown.
        virtual juce::String parameterId (const juce::String& /*pluginId*/, int /*index*/) { return {}; }

        // Factory programs, and the complete plug-in state (used to undo a
        // program change, which can move every parameter at once).
        virtual std::optional<ProgramInfo> getPrograms (const juce::String&) { return std::nullopt; }
        virtual bool setProgram (const juce::String&, int /*index*/) { return false; }
        virtual std::optional<juce::MemoryBlock> getState (const juce::String&) { return std::nullopt; }
        virtual bool setState (const juce::String&, const juce::MemoryBlock&) { return false; }
    };

    // What the agent tools need from the running app. The app implements it on
    // the message thread; tests implement it around a bare ProjectModel.
    class AgentHost
    {
    public:
        virtual ~AgentHost() = default;

        virtual ProjectModel& model() = 0;
        virtual TransportSnapshot transport() = 0;
        virtual juce::String projectName() = 0;
        virtual bool hasUnsavedChanges() = 0;
        virtual std::shared_ptr<PluginParameterAccess> pluginParameters() = 0;
        virtual std::vector<InstalledPlugin> installedPlugins() = 0;

        // The stored description (the model's Plugin `desc` XML) for an
        // installed plug-in's identifier; empty when unknown.
        virtual juce::String pluginDescriptionXml (const juce::String& identifier) = 0;

        // Load a temporary instance of an installed plug-in to read its
        // parameters and programs, then discard it. The app only does this for
        // its own bundled plug-ins: loading a third-party plug-in outside the
        // isolation the user chose for it could take the app down.
        virtual std::optional<PluginProbe> probeInstalledPlugin (const juce::String& /*identifier*/,
                                                                 juce::String& whyNot)
        {
            whyNot = "Inspecting plug-ins that are not inserted is not available here.";
            return std::nullopt;
        }

        // Load and unload plug-in instances to match the model now, instead of
        // on the next message-loop pass, so a tool can see whether an inserted
        // plug-in actually loaded.
        virtual void applyModelChanges() {}

        // Copy a loaded plug-in's current state into its model node (outside
        // undo), so undoing its removal brings back how it sounds now rather
        // than how it sounded at the last save.
        virtual void preservePluginState (const juce::String& /*pluginId*/) {}

        // How a loaded plug-in handles MIDI. Scans do not record whether a
        // plug-in is a MIDI effect, and hosted VST3s never say so directly
        // (only Audio Units report isMidiEffect), so the MIDI buses of the
        // loaded instance are the reliable answer.
        using LoadedPluginTraits = plugin_roles::MidiTraits;
        virtual LoadedPluginTraits loadedPluginTraits (const juce::String& pluginId) = 0;

        // Empty when edits may run now; otherwise why not (recording, a
        // dialog is open, a render is in progress...).
        virtual juce::String editBlockReason() = 0;

        // Offline-render [start, start + length) and return the transport to
        // where it was. With a track id, only that track sounds (its routing,
        // buses and the master stay in the path), as in a stem export; the
        // project's solo and mute settings are not touched. Message thread.
        virtual RenderResult renderForAnalysis (double startSeconds, double lengthSeconds,
                                                const juce::String& soloTrackId = {}) = 0;

        // Ask the user to save the project, or to export the mix, through the
        // app's own dialogs. Returns the new request (state "waitingForUser"),
        // or one in state "failed" saying why it could not be shown.
        virtual UserRequest requestSave()
        {
            UserRequest r;
            r.kind = "save";
            r.state = "failed";
            r.detail = "Saving is not available here.";
            return r;
        }
        virtual UserRequest requestExport (const ExportRequest&)
        {
            UserRequest r;
            r.kind = "export";
            r.state = "failed";
            r.detail = "Exporting is not available here.";
            return r;
        }
        // Ask the user to pick an audio file in the app's own file chooser;
        // the file then lands on the given audio track. Same lifecycle as a
        // save request.
        virtual UserRequest requestImportAudio (const ImportAudioRequest&)
        {
            UserRequest r;
            r.kind = "importAudio";
            r.state = "failed";
            r.detail = "Importing audio is not available here.";
            return r;
        }
        // Recent requests, newest first.
        virtual std::vector<UserRequest> userRequests() { return {}; }

        // Move the playhead, set the loop or metronome, start or stop
        // playback. Returns why it could not, or empty when done.
        virtual juce::String applyTransport (const TransportRequest&)
        {
            return "Transport control is not available here.";
        }

        // A short line for the status bar after an agent changed something.
        virtual void noteAgentAction (const juce::String&) {}
    };
}
