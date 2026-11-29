#pragma once

// Internal to the agent tools (AgentTools*.cpp): argument checking, lookups,
// description builders and the undo-step guard the tool handlers share.

#include "AgentHost.h"
#include "AgentProtocol.h"
#include "model/ProjectModel.h"

#include <optional>
#include <stdexcept>

namespace dishsoap::agent::tools
{
    // A message for the agent. Thrown inside handlers, caught in callTool.
    struct ToolError : std::runtime_error
    {
        explicit ToolError (const juce::String& message)
            : std::runtime_error (message.toStdString()) {}
    };

    [[noreturn]] void fail (const juce::String& message);

    // Strict on purpose: an unknown key is usually a misspelt one, and
    // silently ignoring "gain" when "gainDb" was meant would be worse than
    // saying so.
    class Args
    {
    public:
        // `prefix` names nested objects in messages, e.g. "notes[3].".
        Args (const juce::var& value, std::initializer_list<const char*> allowed,
              juce::String prefix = {});

        bool has (const char* key) const;
        juce::var raw (const char* key) const;
        juce::String string (const char* key, std::optional<juce::String> fallback = {}) const;
        double number (const char* key, double minimum, double maximum,
                       std::optional<double> fallback = {}) const;
        int integer (const char* key, int minimum, int maximum,
                     std::optional<int> fallback = {}) const;
        bool boolean (const char* key, std::optional<bool> fallback = {}) const;
        // One of `choices`, e.g. "auto" | "midiEffect".
        juce::String choice (const char* key, std::initializer_list<const char*> choices,
                             std::optional<juce::String> fallback = {}) const;
        // An array argument (empty when absent), at most `maxItems` long.
        juce::Array<juce::var> array (const char* key, int maxItems) const;
        const juce::String& prefix() const noexcept { return path; }

        static double checkedNumber (const juce::var& v, const juce::String& key,
                                     double minimum, double maximum);
        static int checkedInteger (const juce::var& v, const juce::String& key,
                                   int minimum, int maximum);

    private:
        juce::DynamicObject* object = nullptr;
        juce::String path;
    };

    struct Context
    {
        AgentHost& host;
        ProjectModel& model;
        std::shared_ptr<PluginParameterAccess> parameters;
    };

    // ── One agent call = one undo step ─────────────────────────────────────
    // Opens a step named "Agent: <action>" that every model edit made during
    // the call joins (model methods that would open their own step join it
    // too, see ProjectModel::ScopedUndoStep). finish(true) keeps it; anything
    // else - finish(false), an exception, or never finishing - takes back
    // whatever was recorded, so a call that changed nothing leaves no step and
    // the user's redo history is restored.
    class EditStep
    {
    public:
        EditStep (Context& c, const juce::String& action);
        ~EditStep();

        // Keep the step when `changed`; returns `changed` for the result.
        bool finish (bool changed);

    private:
        ProjectModel& model;
        std::optional<ProjectModel::ScopedUndoStep> scope;
        bool keep = false;
        JUCE_DECLARE_NON_COPYABLE (EditStep)
    };

    // ── Lookups ────────────────────────────────────────────────────────────
    // A track by id or unique (case-insensitive) name.
    juce::ValueTree resolveTrack (ProjectModel&, const juce::String& reference);
    // As resolveTrack, but "master" (when no track has that id) is the master bus.
    juce::ValueTree resolveTrackOrMaster (ProjectModel&, const juce::String& reference,
                                          bool& isMaster);
    int trackIndex (ProjectModel&, const juce::ValueTree& track);
    // A timeline clip by id: the clip and the track that holds it.
    juce::ValueTree resolveClip (ProjectModel&, const juce::String& clipId, juce::ValueTree& track);
    // A plug-in node by id, or a native master-strip module ("master:eq",
    // "master:compressor", "master:limiter"); `nativeModule` is set for those.
    juce::ValueTree resolvePlugin (ProjectModel&, const juce::String& pluginId,
                                   std::optional<ProjectModel::NativeModule>& nativeModule);
    juce::String nativeModuleId (ProjectModel::NativeModule);
    juce::String nativeModuleName (ProjectModel::NativeModule);

    struct PluginIdentity
    {
        juce::String plugin, manufacturer, format, category;
        bool instrument = false;
    };
    PluginIdentity identityOf (const juce::ValueTree& pluginNode);

    // Which installed plug-in an agent means: an exact identifier, else a
    // unique enabled name. Fails with a helpful message otherwise.
    InstalledPlugin findInstalledPlugin (AgentHost&, const juce::String& wanted);

    // "bar.beat.tick" (1-based bar and beat, ticks in thousandths of a beat).
    juce::String positionText (ProjectModel&, double quarter);
    double projectEndSeconds (ProjectModel&);
    juce::String pitchClassName (int pitchClass);
    // "C", "c#", "Db", "F#"... -> 0..11, or -1.
    int parsePitchClass (const juce::String&);
    // Bar (1-based) -> beat, through the time-signature map.
    double beatOfBar (ProjectModel&, int bar);

    // ── Descriptions ───────────────────────────────────────────────────────
    juce::var describeParameter (const ParameterInfo&, bool withRange = false);
    // JUCE gives every hosted VST3 2,080 "MIDI CC <channel>|<number>"
    // stand-in parameters; listings leave them out.
    bool isMidiCcProxy (const ParameterInfo&);
    std::vector<ParameterInfo> visibleParameters (const std::vector<ParameterInfo>& all,
                                                  const juce::String& query, int& hiddenProxies);
    juce::var describePlugins (Context&, const juce::ValueTree& owner, int maxParameters,
                               const juce::String& query = {});
    juce::var describeNativeStrip (Context&, int maxParameters, const juce::String& query = {});

    struct NoteView { int pitch; double startBeat, lengthBeats; int velocity; };
    // Notes visible in the clip's window (one loop pass for looped clips),
    // relative to the clip start, in time then pitch order.
    std::vector<NoteView> clipNotes (const juce::ValueTree& clip, const juce::ValueTree& source);
    juce::var describeClip (Context&, const juce::ValueTree& clip, bool includeNotes, int maxNotes);
    // Clips in timeline order.
    juce::Array<juce::ValueTree> clipsInTimelineOrder (ProjectModel&, const juce::ValueTree& track);
    juce::var describeTimeline (ProjectModel&);
    juce::var describeTransport (Context&);

    // An automation lane on a track or the master bus: what it controls (by
    // name, not just its internal paramRef), its unit and, optionally, its
    // points in beats (AgentAutomationTools.cpp).
    juce::var describeLane (Context&, const juce::ValueTree& owner, const juce::ValueTree& lane,
                            bool withPoints, int maxPoints = 4096);
    // The live automation lane for a plug-in parameter (or master strip
    // module parameter) with at least one point, if any; with `ownerOut`.
    juce::ValueTree automationLaneFor (Context&, const juce::String& pluginId, int parameterIndex,
                                       juce::ValueTree& ownerOut);

    // Tool handlers, one per catalogued tool.
    using Handler = juce::var (*) (Context&, const juce::var&);
    Handler findHandler (const juce::String& toolName);

    // Edit tools (AgentEditTools.cpp).
    juce::var createMidiTrack (Context&, const juce::var&);
    juce::var deleteTrack (Context&, const juce::var&);
    juce::var addMidiClip (Context&, const juce::var&);
    juce::var duplicateClip (Context&, const juce::var&);
    juce::var moveClip (Context&, const juce::var&);
    juce::var deleteClip (Context&, const juce::var&);
    juce::var editMidiNotes (Context&, const juce::var&);
    juce::var setTrackMix (Context&, const juce::var&);
    juce::var addPlugin (Context&, const juce::var&);
    juce::var removePlugin (Context&, const juce::var&);
    juce::var setPluginEnabled (Context&, const juce::var&);
    juce::var setPluginParameter (Context&, const juce::var&);
    juce::var setPluginProgram (Context&, const juce::var&);
    juce::var createTrack (Context&, const juce::var&);
    juce::var renameTrack (Context&, const juce::var&);
    juce::var setTrackOutput (Context&, const juce::var&);
    juce::var setSend (Context&, const juce::var&);
    juce::var removeSend (Context&, const juce::var&);
    juce::var setClip (Context&, const juce::var&);

    // Automation and transport (AgentAutomationTools.cpp).
    juce::var getAutomation (Context&, const juce::var&);
    juce::var setAutomation (Context&, const juce::var&);
    juce::var clearAutomation (Context&, const juce::var&);
    juce::var setTransport (Context&, const juce::var&);

    // Project tools (AgentProjectTools.cpp).
    juce::var getPluginInfo (Context&, const juce::var&);
    juce::var getGuide (Context&, const juce::var&);
    juce::var setTempo (Context&, const juce::var&);
    juce::var setTimeSignature (Context&, const juce::var&);
    juce::var setKeySignature (Context&, const juce::var&);
    juce::var addMarker (Context&, const juce::var&);
    juce::var deleteTimelineItem (Context&, const juce::var&);
    juce::var getUndoHistory (Context&, const juce::var&);
    juce::var undoAgentSteps (Context&, const juce::var&);
    juce::var redoAgentSteps (Context&, const juce::var&);
    juce::var requestSave (Context&, const juce::var&);
    juce::var requestExport (Context&, const juce::var&);
    juce::var requestImportAudio (Context&, const juce::var&);
    juce::var getRequestStatus (Context&, const juce::var&);
}
