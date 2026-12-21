// Agent access (MCP) tests: the tool handlers against a bare ProjectModel,
// the offline mix analysis, the helper's MCP session, and the local-socket
// transport end to end. No GUI, audio device or running app is involved.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "agent/AgentAnalysis.h"
#include "agent/AgentClient.h"
#include "agent/AgentGuide.h"
#include "agent/BundledPluginGuide.h"
#include "agent/AgentServer.h"
#include "agent/AgentSocket.h"
#include "agent/AgentToolCatalog.h"
#include "agent/AgentTools.h"
#include "agent/McpSession.h"
#include "model/ProjectModel.h"

#include <cmath>
#include <functional>
#include <map>
#include <thread>

#if JUCE_LINUX || JUCE_MAC || JUCE_BSD
 #include <csignal>
 #include <sys/stat.h>
 #include <sys/wait.h>
 #include <unistd.h>
 #define AGENT_TESTS_POSIX 1
#else
 #define AGENT_TESTS_POSIX 0
#endif

using namespace dishsoap;
using namespace dishsoap::agent;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::ContainsSubstring;

namespace
{
    constexpr double pi = 3.14159265358979323846;

    std::vector<ParameterInfo> makeParameters (std::initializer_list<const char*> names)
    {
        std::vector<ParameterInfo> list;
        for (auto* name : names)
        {
            ParameterInfo p;
            p.index = (int) list.size();
            p.name = name;
            p.value = 0.5f;
            p.text = "50 %";
            list.push_back (p);
        }
        return list;
    }

    struct FakeParameters final : PluginParameterAccess
    {
        std::map<juce::String, std::vector<ParameterInfo>> plugins;
        int writes = 0;

        std::optional<std::vector<ParameterInfo>> getParameters (const juce::String& id) override
        {
            const auto it = plugins.find (id);
            if (it == plugins.end()) return std::nullopt;
            return it->second;
        }

        bool setParameter (const juce::String& id, int index, float value) override
        {
            const auto it = plugins.find (id);
            if (it == plugins.end() || index < 0 || index >= (int) it->second.size()) return false;
            auto& p = it->second[(size_t) index];
            p.value = value;
            p.text = juce::String (value * 100.0f, 0) + " %";
            ++writes;
            return true;
        }

        // Like a plug-in showing "0 %" to "100 %": the number before the unit.
        std::optional<float> valueForText (const juce::String& id, int, const juce::String& text) override
        {
            if (plugins.count (id) == 0 || ! text.containsAnyOf ("0123456789"))
                return std::nullopt;
            return text.getFloatValue() / 100.0f;
        }
        juce::String textForValue (const juce::String& id, int, float value) override
        {
            return plugins.count (id) ? juce::String (value * 100.0f, 0) + " %" : juce::String();
        }
        juce::String parameterId (const juce::String& id, int index) override
        {
            return plugins.count (id) ? "param" + juce::String (index) : juce::String();
        }

        // Programs set every parameter to index / 10; the state is the values.
        std::map<juce::String, int> currentProgram;
        std::optional<ProgramInfo> getPrograms (const juce::String& id) override
        {
            if (plugins.count (id) == 0) return std::nullopt;
            ProgramInfo info;
            info.names = { "Init", "Warm Pad", "Bright Lead" };
            info.current = currentProgram.count (id) ? currentProgram[id] : 0;
            return info;
        }
        bool setProgram (const juce::String& id, int index) override
        {
            if (plugins.count (id) == 0) return false;
            currentProgram[id] = index;
            for (auto& p : plugins[id]) p.value = (float) index / 10.0f;
            return true;
        }
        std::optional<juce::MemoryBlock> getState (const juce::String& id) override
        {
            if (plugins.count (id) == 0) return std::nullopt;
            juce::MemoryOutputStream out;
            out.writeInt (currentProgram.count (id) ? currentProgram[id] : 0);
            for (const auto& p : plugins[id]) out.writeFloat (p.value);
            return out.getMemoryBlock();
        }
        bool setState (const juce::String& id, const juce::MemoryBlock& state) override
        {
            if (plugins.count (id) == 0) return false;
            juce::MemoryInputStream in (state, false);
            currentProgram[id] = in.readInt();
            for (auto& p : plugins[id]) p.value = in.readFloat();
            return true;
        }
    };

    struct FakeHost final : AgentHost
    {
        ProjectModel project;
        TransportSnapshot transportState;
        std::shared_ptr<FakeParameters> parameters = std::make_shared<FakeParameters>();
        std::vector<InstalledPlugin> installed;
        juce::String blockReason;
        std::function<RenderResult (double, double)> render;
        int renderCalls = 0;
        juce::StringArray soloRenders;   // track ids rendered alone ("" = the mix)
        std::vector<UserRequest> requests;
        ExportRequest lastExport;
        juce::StringArray actions;
        juce::StringArray failToLoad;   // plug-in names whose instances fail to load
        juce::StringArray preserved;    // plug-in ids whose state was captured
        std::map<juce::String, PluginProbe> probes;   // installed identifier -> what loading it shows

        std::optional<PluginProbe> probeInstalledPlugin (const juce::String& identifier,
                                                         juce::String& whyNot) override
        {
            if (const auto found = probes.find (identifier); found != probes.end())
                return found->second;
            return AgentHost::probeInstalledPlugin (identifier, whyNot);
        }
        // Plug-ins that, once loaded, take MIDI in and put MIDI out. Like a
        // hosted VST3 they never report isMidiEffect() themselves.
        juce::StringArray loadsAsMidiEffect;

        FakeHost() { transportState.sampleRate = 48000.0; }

        ProjectModel& model() override { return project; }
        TransportSnapshot transport() override { return transportState; }
        juce::String projectName() override { return "Test song"; }
        bool hasUnsavedChanges() override { return false; }
        std::shared_ptr<PluginParameterAccess> pluginParameters() override { return parameters; }
        std::vector<InstalledPlugin> installedPlugins() override { return installed; }
        juce::String pluginDescriptionXml (const juce::String& identifier) override
        {
            for (const auto& p : installed)
                if (p.identifier == identifier)
                    return "<PLUGIN name=\"" + p.name + "\" format=\"" + p.format
                         + "\" manufacturer=\"" + p.manufacturer + "\" isInstrument=\""
                         + (p.instrument ? "1" : "0") + "\"/>";
            return {};
        }
        // Stands in for the app's rebuild: every new Plugin node "loads".
        void applyModelChanges() override
        {
            auto load = [this] (const juce::ValueTree& owner)
            {
                for (const auto node : ProjectModel::getPlugins (owner))
                {
                    const auto id = node[ids::id].toString();
                    if (parameters->plugins.count (id) == 0
                        && ! failToLoad.contains (node[ids::name].toString()))
                        parameters->plugins[id] = makeParameters ({ "Cutoff", "Resonance" });
                }
            };
            for (const auto track : project.tracks()) load (track);
            load (project.master());
        }
        void preservePluginState (const juce::String& id) override { preserved.add (id); }
        LoadedPluginTraits loadedPluginTraits (const juce::String& id) override
        {
            LoadedPluginTraits traits;
            const auto name = project.getPluginNodeById (id)[ids::name].toString();
            traits.acceptsMidi = traits.producesMidi = loadsAsMidiEffect.contains (name);
            return traits;
        }
        juce::String editBlockReason() override { return blockReason; }
        RenderResult renderForAnalysis (double start, double length, const juce::String& soloTrackId) override
        {
            ++renderCalls;
            soloRenders.add (soloTrackId);
            return render ? render (start, length) : RenderResult {};
        }
        UserRequest requestSave() override
        {
            UserRequest r;
            r.id = "save-" + juce::String ((int) requests.size() + 1);
            r.kind = "save";
            r.state = "waitingForUser";
            requests.push_back (r);
            return r;
        }
        UserRequest requestExport (const ExportRequest& options) override
        {
            lastExport = options;
            UserRequest r;
            r.id = "export-" + juce::String ((int) requests.size() + 1);
            r.kind = "export";
            r.state = "waitingForUser";
            requests.push_back (r);
            return r;
        }
        ImportAudioRequest lastImport;
        UserRequest requestImportAudio (const ImportAudioRequest& request) override
        {
            lastImport = request;
            UserRequest r;
            r.id = "importAudio-" + juce::String ((int) requests.size() + 1);
            r.kind = "importAudio";
            r.state = "waitingForUser";
            requests.push_back (r);
            return r;
        }
        std::vector<UserRequest> userRequests() override { return { requests.rbegin(), requests.rend() }; }
        void noteAgentAction (const juce::String& text) override { actions.add (text); }

        // The transport follows requests the way the app's would.
        int transportCalls = 0;
        juce::String refuseTransport;
        juce::String applyTransport (const TransportRequest& r) override
        {
            ++transportCalls;
            if (refuseTransport.isNotEmpty())
                return refuseTransport;
            if (r.positionSeconds) transportState.playheadSeconds = *r.positionSeconds;
            if (r.loopStartSeconds)
            {
                transportState.loopStartSeconds = *r.loopStartSeconds;
                transportState.loopEndSeconds = *r.loopEndSeconds;
                transportState.loopOn = r.loopOn.value_or (true);
            }
            else if (r.loopOn) transportState.loopOn = *r.loopOn;
            if (r.metronome) transportState.metronome = *r.metronome;
            if (r.play) transportState.playing = *r.play;
            return {};
        }
    };

    juce::var args (const juce::String& json)
    {
        return juce::JSON::parse (json);
    }

    juce::var prop (const juce::var& v, const char* key) { return v.getProperty (key, juce::var()); }

    juce::String identityFormat (const juce::ValueTree& pluginNode)
    {
        if (auto xml = juce::parseXML (pluginNode[ids::desc].toString()))
            return xml->getStringAttribute ("format");
        return {};
    }

    juce::ValueTree addTestPlugin (ProjectModel& model, juce::ValueTree owner, const juce::String& name)
    {
        model.undo.beginNewTransaction();
        const auto node = model.addPlugin (owner,
            "<PLUGIN name=\"" + name + "\" format=\"VST3\" manufacturer=\"Test Co\" isInstrument=\"0\"/>",
            name, pluginslot::audiofx);
        model.undo.clearUndoHistory();
        return node;
    }

    // Stereo sine, same signal in both channels.
    juce::AudioBuffer<float> sine (double sampleRate, double seconds, double hz, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto x = amplitude * (float) std::sin (2.0 * pi * hz * i / sampleRate);
            buffer.setSample (0, i, x);
            buffer.setSample (1, i, x);
        }
        return buffer;
    }

    struct StateWatch final : juce::ValueTree::Listener
    {
        explicit StateWatch (juce::ValueTree s) : state (std::move (s)) { state.addListener (this); }
        ~StateWatch() override { state.removeListener (this); }
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { ++changes; }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override { ++changes; }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { ++changes; }
        juce::ValueTree state;
        int changes = 0;
    };
}

// ── Catalogue ────────────────────────────────────────────────────────────────

TEST_CASE ("Every catalogued tool has a schema and a handler", "[agent][tools]")
{
    FakeHost host;
    juce::StringArray names;
    for (const auto& tool : toolCatalog())
    {
        INFO (tool.name);
        REQUIRE_FALSE (names.contains (tool.name));
        names.add (tool.name);

        const auto schema = juce::JSON::parse (tool.inputSchemaJson);
        REQUIRE (schema.isObject());
        CHECK (prop (schema, "type").toString() == "object");
        CHECK_FALSE ((bool) prop (schema, "additionalProperties"));

        const auto mcp = toolToMcp (tool);
        CHECK (prop (mcp, "name").toString() == tool.name);
        CHECK ((bool) prop (prop (mcp, "annotations"), "readOnlyHint") == ! tool.edits);

        // A bogus argument is rejected by the handler itself.
        const auto outcome = callTool (host, AccessLevel::readWrite, tool.name, args (R"({"bogus":1})"));
        CHECK_FALSE (outcome.ok);
        CHECK_THAT (outcome.error.toStdString(), ContainsSubstring ("Unknown argument 'bogus'"));
    }
    CHECK (names.size() == 41);
}

TEST_CASE ("Access levels gate the tools", "[agent][tools]")
{
    FakeHost host;
    auto refused = callTool (host, AccessLevel::off, "get_project_summary", {});
    CHECK_FALSE (refused.ok);

    CHECK (callTool (host, AccessLevel::readOnly, "get_project_summary", {}).ok);

    const auto before = host.project.tracks().getNumChildren();
    auto write = callTool (host, AccessLevel::readOnly, "create_midi_track", {});
    CHECK_FALSE (write.ok);
    CHECK_THAT (write.error.toStdString(), ContainsSubstring ("Read and edit"));
    CHECK (host.project.tracks().getNumChildren() == before);

    host.blockReason = "Dish Soap is recording.";
    write = callTool (host, AccessLevel::readWrite, "create_midi_track", {});
    CHECK_FALSE (write.ok);
    CHECK (write.error == "Dish Soap is recording.");
    CHECK (host.project.tracks().getNumChildren() == before);

    CHECK_FALSE (callTool (host, AccessLevel::readWrite, "delete_everything", {}).ok);
}

// ── Reads ────────────────────────────────────────────────────────────────────

TEST_CASE ("The project summary describes tracks, clips, plug-ins and timing without editing",
           "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto keys = m.addMidiTrack ("Keys");
    auto bus = m.addBusTrack ("Drum Bus");
    m.setTrackOutput (keys, bus[ids::id].toString());
    m.setTrackGainDb (keys, -4.5f);
    const auto sourceId = m.addMidiSource();
    auto clip = m.addClip (keys, sourceId, m.beatsToSeconds (8.0), m.beatSpanToSeconds (8.0, 4.0), "Riff");
    m.addNoteBeats (m.getSourceById (sourceId), 64, 1.0, 0.5, 100.0f / 127.0f);
    m.addMarker (m.beatsToSeconds (16.0), "Chorus");
    m.undo.clearUndoHistory();
    const auto eq = addTestPlugin (m, keys, "Fake EQ");
    host.parameters->plugins[eq[ids::id].toString()] = makeParameters ({ "Low", "Mid", "High" });

    const auto before = m.state.createCopy();
    const StateWatch watch (m.state);

    const auto outcome = callTool (host, AccessLevel::readOnly, "get_project_summary",
                                   args (R"({"maxParametersPerPlugin":2})"));
    REQUIRE (outcome.ok);
    const auto& summary = outcome.value;

    CHECK (prop (prop (summary, "project"), "name").toString() == "Test song");
    const auto* tracks = prop (summary, "tracks").getArray();
    REQUIRE (tracks != nullptr);
    REQUIRE (tracks->size() == 3);   // the default audio track + Keys + Drum Bus

    const auto keysJson = tracks->getReference (1);
    CHECK (prop (keysJson, "kind").toString() == "midi");
    CHECK ((double) prop (keysJson, "gainDb") == -4.5);
    CHECK (prop (prop (keysJson, "routing"), "output").toString() == bus[ids::id].toString());
    CHECK (prop (prop (keysJson, "routing"), "outputName").toString() == "Drum Bus");
    CHECK (prop (prop (tracks->getReference (0), "routing"), "output").toString() == "master");

    const auto clipJson = prop (keysJson, "clips")[0];
    CHECK (prop (clipJson, "id").toString() == clip[ids::id].toString());
    CHECK_THAT ((double) prop (clipJson, "startBeat"), WithinAbs (8.0, 1.0e-6));
    CHECK_THAT ((double) prop (clipJson, "lengthBeats"), WithinAbs (4.0, 1.0e-6));
    CHECK (prop (clipJson, "position").toString() == "3.1.000");
    CHECK ((int) prop (clipJson, "noteCount") == 1);
    CHECK_FALSE (clipJson.getDynamicObject()->hasProperty ("notes"));   // summary keeps it short

    const auto pluginJson = prop (keysJson, "plugins")[0];
    CHECK (prop (pluginJson, "plugin").toString() == "Fake EQ");
    CHECK (prop (pluginJson, "manufacturer").toString() == "Test Co");
    CHECK ((bool) prop (pluginJson, "loaded"));
    CHECK ((int) prop (pluginJson, "parameterCount") == 3);
    CHECK (prop (pluginJson, "parameters").getArray()->size() == 2);
    CHECK ((bool) prop (pluginJson, "parametersTruncated"));

    const auto timeline = prop (summary, "timeline");
    CHECK_THAT ((double) prop (prop (timeline, "tempo")[0], "bpm"), WithinAbs (m.getBpm(), 1.0e-3));
    CHECK ((int) prop (prop (timeline, "timeSignatures")[0], "numerator") == 4);
    CHECK (prop (prop (timeline, "markers")[0], "name").toString() == "Chorus");
    CHECK (prop (prop (summary, "transport"), "playing").isBool());

    // Reading never touches the document or its history.
    CHECK (watch.changes == 0);
    CHECK (m.state.isEquivalentTo (before));
    CHECK_FALSE (m.undo.canUndo());
}

TEST_CASE ("Track details include notes relative to the clip and every parameter", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto keys = m.addMidiTrack ("Keys");
    const auto sourceId = m.addMidiSource();
    auto clip = m.addClip (keys, sourceId, m.beatsToSeconds (4.0), m.beatSpanToSeconds (4.0, 8.0), "Verse");
    clip.setProperty (ids::contentOffset, 2.0, nullptr);   // window starts two beats into the source
    auto source = m.getSourceById (sourceId);
    m.addNoteBeats (source, 60, 1.0, 1.0, 0.5f);   // before the window: hidden
    m.addNoteBeats (source, 62, 3.0, 1.0, 1.0f);   // clip beat 1
    m.addNoteBeats (source, 64, 2.0, 0.5, 0.25f);  // clip beat 0
    m.undo.clearUndoHistory();
    const auto synthNode = addTestPlugin (m, keys, "Fake Synth");
    host.parameters->plugins[synthNode[ids::id].toString()] = makeParameters ({ "A", "B", "C", "D" });

    const auto outcome = callTool (host, AccessLevel::readOnly, "get_track_details", args (R"({"track":"keys"})"));
    REQUIRE (outcome.ok);
    const auto notes = prop (prop (outcome.value, "clips")[0], "notes");
    REQUIRE (notes.getArray()->size() == 2);
    CHECK ((int) prop (notes[0], "pitch") == 64);
    CHECK_THAT ((double) prop (notes[0], "startBeat"), WithinAbs (0.0, 1.0e-9));
    CHECK ((int) prop (notes[0], "velocity") == 32);
    CHECK ((int) prop (notes[1], "pitch") == 62);
    CHECK_THAT ((double) prop (notes[1], "startBeat"), WithinAbs (1.0, 1.0e-9));
    CHECK ((int) prop (notes[1], "velocity") == 127);
    CHECK (prop (prop (outcome.value, "plugins")[0], "parameters").getArray()->size() == 4);
    CHECK (prop (outcome.value, "inputStage").isObject());

    // VST3 MIDI CC stand-ins are counted, not listed; a name filter narrows the rest.
    auto& synthParameters = host.parameters->plugins[synthNode[ids::id].toString()];
    for (int cc = 0; cc < 130; ++cc)
    {
        ParameterInfo proxy;
        proxy.index = (int) synthParameters.size();
        proxy.name = "MIDI CC 0|" + juce::String (cc);
        synthParameters.push_back (proxy);
    }
    const auto filtered = callTool (host, AccessLevel::readOnly, "get_track_details",
                                    args (R"({"track":"Keys","includeNotes":false,"parameterQuery":"b"})"));
    REQUIRE (filtered.ok);
    const auto synthJson = prop (filtered.value, "plugins")[0];
    CHECK ((int) prop (synthJson, "parameterCount") == 4);
    CHECK ((int) prop (synthJson, "hiddenMidiCcParameters") == 130);
    CHECK ((int) prop (synthJson, "matchingParameters") == 1);
    CHECK (prop (prop (synthJson, "parameters")[0], "name").toString() == "B");

    auto missing = callTool (host, AccessLevel::readOnly, "get_track_details", args (R"({"track":"Nope"})"));
    CHECK_FALSE (missing.ok);
    CHECK_THAT (missing.error.toStdString(), ContainsSubstring ("get_project_summary"));
}

TEST_CASE ("Installed plug-ins can be filtered", "[agent][tools]")
{
    FakeHost host;
    host.installed = {
        { "Warm Synth", "Acme", "VST3", "Instrument|Synth", "1.0", "VST3-Warm", true, false, false },
        { "Clean EQ", "Acme", "CLAP", "Fx|EQ", "2.1", "CLAP-EQ", false, false, false },
        { "Old Delay", "Other", "VST3", "Fx|Delay", "0.9", "VST3-Delay", false, false, true },
    };
    auto all = callTool (host, AccessLevel::readOnly, "list_installed_plugins", {});
    REQUIRE (all.ok);
    CHECK ((int) prop (all.value, "matched") == 2);   // the disabled one is hidden

    auto instruments = callTool (host, AccessLevel::readOnly, "list_installed_plugins", args (R"({"kind":"instrument"})"));
    REQUIRE (instruments.ok);
    CHECK (prop (prop (instruments.value, "plugins")[0], "name").toString() == "Warm Synth");

    auto query = callTool (host, AccessLevel::readOnly, "list_installed_plugins",
                           args (R"({"query":"delay","includeDisabled":true})"));
    REQUIRE (query.ok);
    CHECK ((int) prop (query.value, "matched") == 1);
    CHECK ((bool) prop (prop (query.value, "plugins")[0], "disabled"));
}

// ── Writes: one undo step each ───────────────────────────────────────────────

TEST_CASE ("Creating a MIDI track is one named undo step", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    const auto before = m.state.createCopy();

    const auto outcome = callTool (host, AccessLevel::readWrite, "create_midi_track", args (R"({"name":"Bass"})"));
    REQUIRE (outcome.ok);
    const auto track = m.getTrackById (prop (outcome.value, "trackId").toString());
    REQUIRE (track.isValid());
    CHECK (track[ids::kind].toString() == "midi");
    CHECK (track[ids::name].toString() == "Bass");
    CHECK (m.undo.getUndoDescription() == "Agent: Create MIDI track");
    CHECK (host.actions.size() == 1);

    REQUIRE (m.undo.undo());
    CHECK (m.state.isEquivalentTo (before));
    CHECK_FALSE (m.undo.canUndo());
}

TEST_CASE ("Adding a MIDI clip with notes is one undo step and validates first", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto keys = m.addMidiTrack ("Keys");
    m.undo.clearUndoHistory();
    const auto before = m.state.createCopy();

    SECTION ("valid clip")
    {
        const auto outcome = callTool (host, AccessLevel::readWrite, "add_midi_clip", args (R"({
            "track": "Keys", "startBeat": 16, "lengthBeats": 4, "name": "Chords",
            "notes": [ {"pitch": 60, "startBeat": 0, "lengthBeats": 1, "velocity": 90},
                       {"pitch": 64, "startBeat": 0, "lengthBeats": 1},
                       {"pitch": 67, "startBeat": 2.5, "lengthBeats": 1.5, "velocity": 127} ] })"));
        REQUIRE (outcome.ok);
        CHECK ((int) prop (outcome.value, "noteCount") == 3);

        const auto clips = keys.getChildWithName (ids::Clips);
        REQUIRE (clips.getNumChildren() == 1);
        const auto clip = clips.getChild (0);
        CHECK ((double) clip[ids::start] == 16.0);
        CHECK ((double) clip[ids::length] == 4.0);
        CHECK (clip[ids::name].toString() == "Chords");
        const auto notes = ProjectModel::getNotes (m.getSourceById (clip[ids::contentRef].toString()));
        REQUIRE (notes.getNumChildren() == 3);
        CHECK ((int) notes.getChild (1)[ids::note] == 64);
        CHECK_THAT ((double) (float) notes.getChild (1)[ids::velocity], WithinAbs (100.0 / 127.0, 1.0e-6));
        CHECK_THAT ((double) notes.getChild (2)[ids::start], WithinAbs (2.5, 1.0e-9));

        CHECK (m.undo.getUndoDescription() == "Agent: Add MIDI clip");
        REQUIRE (m.undo.undo());
        CHECK (m.state.isEquivalentTo (before));   // clip, source and notes all gone
    }

    SECTION ("invalid input changes nothing")
    {
        const auto audioTrack = m.tracks().getChild (0)[ids::id].toString();
        REQUIRE (m.tracks().getChild (0)[ids::kind].toString() == "audio");
        for (const juce::String& bad : std::initializer_list<juce::String> { "{\"track\":\"" + audioTrack + "\",\"startBeat\":0,\"lengthBeats\":4}",   // not a MIDI track
                          R"({"track":"Keys","startBeat":0,"lengthBeats":4,"notes":[{"pitch":60,"startBeat":4,"lengthBeats":1}]})",
                          R"({"track":"Keys","startBeat":0,"lengthBeats":4,"notes":[{"pitch":128,"startBeat":0,"lengthBeats":1}]})",
                          R"({"track":"Keys","startBeat":0,"lengthBeats":4,"notes":[{"pitch":60,"startBeat":0}]})",
                          R"({"track":"Keys","startBeat":0,"lengthBeats":0})",
                          R"({"track":"Keys","startBeat":0,"lengthBeats":4,"notes":[{"pitch":60,"start":0,"lengthBeats":1}]})" })
        {
            INFO (bad);
            const auto outcome = callTool (host, AccessLevel::readWrite, "add_midi_clip", args (bad));
            CHECK_FALSE (outcome.ok);
            CHECK (outcome.error.isNotEmpty());
            CHECK (m.state.isEquivalentTo (before));
            CHECK_FALSE (m.undo.canUndo());
        }
    }
}

TEST_CASE ("Track mix changes land together in one undo step", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    auto track = m.tracks().getChild (0);
    const auto before = m.state.createCopy();

    const auto outcome = callTool (host, AccessLevel::readWrite, "set_track_mix",
        args ("{\"track\":\"" + track[ids::id].toString() + "\",\"gainDb\":-6.5,\"pan\":-0.25,\"mute\":true}"));
    REQUIRE (outcome.ok);
    CHECK (ProjectModel::getTrackGainDb (track) == -6.5f);
    CHECK (ProjectModel::getTrackPan (track) == -0.25f);
    CHECK (ProjectModel::getTrackMute (track));
    CHECK (m.undo.getUndoDescription().startsWith ("Agent: "));

    REQUIRE (m.undo.undo());
    CHECK (m.state.isEquivalentTo (before));

    const auto id = track[ids::id].toString();
    auto refused = callTool (host, AccessLevel::readWrite, "set_track_mix",
                             args ("{\"track\":\"" + id + "\",\"gainDb\":20}"));
    CHECK_FALSE (refused.ok);
    CHECK_THAT (refused.error.toStdString(), ContainsSubstring ("between -60 and 6"));
    refused = callTool (host, AccessLevel::readWrite, "set_track_mix", args ("{\"track\":\"" + id + "\"}"));
    CHECK_FALSE (refused.ok);
    CHECK_THAT (refused.error.toStdString(), ContainsSubstring ("at least one"));
    CHECK (m.state.isEquivalentTo (before));
}

TEST_CASE ("Plug-in parameter changes are undoable", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    const auto node = addTestPlugin (m, m.tracks().getChild (0), "Fake Comp");
    const auto id = node[ids::id].toString();
    host.parameters->plugins[id] = makeParameters ({ "Threshold", "Ratio", "Mix", "mix" });

    auto byName = callTool (host, AccessLevel::readWrite, "set_plugin_parameter",
                            args ("{\"pluginId\":\"" + id + "\",\"parameterName\":\"ratio\",\"value\":0.8}"));
    REQUIRE (byName.ok);
    CHECK ((int) prop (byName.value, "parameterIndex") == 1);
    CHECK_THAT ((double) prop (byName.value, "previousValue"), WithinAbs (0.5, 1.0e-6));
    CHECK_THAT ((double) prop (byName.value, "value"), WithinAbs (0.8, 1.0e-6));
    CHECK (prop (byName.value, "text").toString() == "80 %");
    CHECK (m.undo.getUndoDescription() == "Agent: Set Ratio on Fake Comp");

    REQUIRE (m.undo.undo());
    CHECK (host.parameters->plugins[id][1].value == 0.5f);
    REQUIRE (m.undo.redo());
    CHECK (host.parameters->plugins[id][1].value == 0.8f);

    // Ambiguous names, bad indices, unknown or unloaded plug-ins are refused.
    const auto writes = host.parameters->writes;
    CHECK_FALSE (callTool (host, AccessLevel::readWrite, "set_plugin_parameter",
                           args ("{\"pluginId\":\"" + id + "\",\"parameterName\":\"Mix\",\"value\":0.1}")).ok);
    CHECK_FALSE (callTool (host, AccessLevel::readWrite, "set_plugin_parameter",
                           args ("{\"pluginId\":\"" + id + "\",\"parameterIndex\":9,\"value\":0.1}")).ok);
    CHECK_FALSE (callTool (host, AccessLevel::readWrite, "set_plugin_parameter",
                           args ("{\"pluginId\":\"" + id + "\",\"parameterIndex\":0,\"value\":1.5}")).ok);
    CHECK_FALSE (callTool (host, AccessLevel::readWrite, "set_plugin_parameter",
                           args (R"({"pluginId":"missing","parameterIndex":0,"value":0.1})")).ok);
    host.parameters->plugins.erase (id);
    const auto unloaded = callTool (host, AccessLevel::readWrite, "set_plugin_parameter",
                                    args ("{\"pluginId\":\"" + id + "\",\"parameterIndex\":0,\"value\":0.1}"));
    CHECK_FALSE (unloaded.ok);
    CHECK_THAT (unloaded.error.toStdString(), ContainsSubstring ("not loaded"));
    CHECK (host.parameters->writes == writes);

    // An undo step that outlives the plug-in host is harmless.
    host.parameters.reset();
    CHECK (m.undo.undo());
}

TEST_CASE ("Adding plug-ins follows the slot rules and undoes in one step", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    host.installed = {
        { "Warm Synth", "Acme", "VST3", "Instrument|Synth", "1.0", "VST3-Warm", true, false, false },
        { "Pluck", "Acme", "VST3", "Instrument", "1.0", "VST3-Pluck", true, false, false },
        { "Clean EQ", "Acme", "CLAP", "Fx|EQ", "2.1", "CLAP-EQ", false, false, false },
        { "Arp", "Acme", "VST3", "Fx|MIDI", "1.0", "VST3-Arp", false, true, false },
        { "Broken", "Acme", "VST3", "Fx", "1.0", "VST3-Broken", false, false, false },
        { "Old Delay", "Other", "VST3", "Fx|Delay", "0.9", "VST3-Delay", false, false, true },
        { "Twin", "One", "VST3", "Fx", "1.0", "VST3-Twin", false, false, false },
        { "Twin", "Two", "CLAP", "Fx", "1.0", "CLAP-Twin", false, false, false },
        { "Note Filter", "Acme", "VST3", "Fx", "1.0", "VST3-NoteFilter", false, false, false },
        { "Midi Verb", "Acme", "VST3", "Fx|Reverb", "1.0", "VST3-MidiVerb", false, true, false },
    };
    host.failToLoad.add ("Broken");
    host.loadsAsMidiEffect.addArray ({ "Note Filter", "Arp" });
    m.undo.beginNewTransaction();
    const auto keys = m.addMidiTrack ("Keys");
    m.undo.clearUndoHistory();
    const auto audioId = m.tracks().getChild (0)[ids::id].toString();
    const auto keysId = keys[ids::id].toString();
    auto add = [&] (const juce::String& track, const juce::String& plugin, bool replace = false)
    {
        return callTool (host, AccessLevel::readWrite, "add_plugin",
                         Json().set ("track", track).set ("plugin", plugin)
                               .set ("replaceInstrument", replace));
    };

    SECTION ("an effect on an audio track, by name, undone in one step")
    {
        const auto before = m.state.createCopy();
        const auto outcome = add (audioId, "clean eq");
        REQUIRE (outcome.ok);
        CHECK (prop (outcome.value, "slot").toString() == "audiofx");
        CHECK ((int) prop (outcome.value, "parameterCount") == 2);
        CHECK (prop (prop (outcome.value, "parameters")[0], "name").toString() == "Cutoff");
        const auto node = m.getPluginNodeById (prop (outcome.value, "pluginId").toString());
        REQUIRE (node.isValid());
        CHECK (identityFormat (node) == "CLAP");
        CHECK (m.undo.getUndoDescription() == "Agent: Add Clean EQ");
        REQUIRE (m.undo.undo());
        CHECK (m.state.isEquivalentTo (before));
    }

    SECTION ("instruments: MIDI tracks only, replacing needs consent and undoes cleanly")
    {
        const auto first = add (keysId, "VST3-Warm");
        REQUIRE (first.ok);
        CHECK (prop (first.value, "slot").toString() == "instrument");
        const auto warmId = prop (first.value, "pluginId").toString();
        const auto withWarm = m.state.createCopy();

        const auto refused = add (keysId, "Pluck");
        CHECK_FALSE (refused.ok);
        CHECK_THAT (refused.error.toStdString(), ContainsSubstring ("replaceInstrument"));
        CHECK (m.state.isEquivalentTo (withWarm));

        const auto replaced = add (keysId, "Pluck", true);
        REQUIRE (replaced.ok);
        CHECK (prop (prop (replaced.value, "replaced"), "name").toString() == "Warm Synth");
        CHECK (host.preserved.contains (warmId));   // its sound is kept for undo
        CHECK (ProjectModel::getInstrument (keys)[ids::name].toString() == "Pluck");

        REQUIRE (m.undo.undo());
        CHECK (ProjectModel::getInstrument (keys)[ids::id].toString() == warmId);

        CHECK_THAT (add (audioId, "Warm Synth").error.toStdString(), ContainsSubstring ("MIDI tracks"));
        CHECK_THAT (add ("master", "Warm Synth").error.toStdString(), ContainsSubstring ("MIDI tracks"));
    }

    SECTION ("a MIDI effect the scan missed is placed by what the loaded plug-in says")
    {
        const auto before = m.state.createCopy();
        const auto placed = add (keysId, "Note Filter");
        REQUIRE (placed.ok);
        CHECK (prop (placed.value, "slot").toString() == "midifx");
        const auto plugins = ProjectModel::getPlugins (keys);
        REQUIRE (plugins.getNumChildren() == 1);   // moved, not duplicated
        CHECK (plugins.getChild (0)[ids::slot].toString() == "midifx");
        CHECK (plugins.getChild (0)[ids::id].toString() == prop (placed.value, "pluginId").toString());
        REQUIRE (m.undo.undo());                   // still a single undo step
        CHECK (m.state.isEquivalentTo (before));

        const auto onAudio = add (audioId, "Note Filter");
        CHECK_FALSE (onAudio.ok);
        CHECK_THAT (onAudio.error.toStdString(), ContainsSubstring ("MIDI effect"));
        CHECK (m.state.isEquivalentTo (before));

        // The opposite mistake: a name that sounds like MIDI on a plug-in that
        // takes no MIDI stays an audio effect, on any track.
        CHECK (prop (add (keysId, "Midi Verb").value, "slot").toString() == "audiofx");
        CHECK (prop (add (audioId, "Midi Verb").value, "slot").toString() == "audiofx");

        // An explicit choice wins over the check, within the track rules.
        auto explicitSlot = [&] (const juce::String& track, const juce::String& plugin,
                                 const juce::String& slot)
        {
            return callTool (host, AccessLevel::readWrite, "add_plugin",
                             Json().set ("track", track).set ("plugin", plugin).set ("slot", slot));
        };
        CHECK (prop (explicitSlot (keysId, "Clean EQ", "midiEffect").value, "slot").toString() == "midifx");
        CHECK (prop (explicitSlot (keysId, "Note Filter", "audioEffect").value, "slot").toString() == "audiofx");
        CHECK_THAT (explicitSlot (audioId, "Clean EQ", "midiEffect").error.toStdString(),
                    ContainsSubstring ("MIDI tracks"));
        CHECK_THAT (explicitSlot (keysId, "Warm Synth", "audioEffect").error.toStdString(),
                    ContainsSubstring ("effects only"));
        CHECK_FALSE (explicitSlot (keysId, "Clean EQ", "sideways").ok);
    }

    SECTION ("MIDI effects, the master bus, and refusals that change nothing")
    {
        CHECK (prop (add (keysId, "Arp").value, "slot").toString() == "midifx");
        CHECK_THAT (add (audioId, "Arp").error.toStdString(), ContainsSubstring ("MIDI effect"));

        const auto onMaster = add ("Master", "Clean EQ");
        REQUIRE (onMaster.ok);
        CHECK (prop (onMaster.value, "trackId").toString() == "master");
        CHECK (ProjectModel::getPlugins (m.master()).getNumChildren() == 1);

        const auto before = m.state.createCopy();
        const auto undoName = m.undo.getUndoDescription();
        const auto broken = add (audioId, "Broken");
        CHECK_FALSE (broken.ok);
        CHECK_THAT (broken.error.toStdString(), ContainsSubstring ("could not be loaded"));
        CHECK_THAT (add (audioId, "Old Delay").error.toStdString(), ContainsSubstring ("disabled"));
        CHECK_THAT (add (audioId, "Nope").error.toStdString(), ContainsSubstring ("list_installed_plugins"));
        const auto twin = add (audioId, "Twin");
        CHECK_THAT (twin.error.toStdString(), ContainsSubstring ("CLAP-Twin"));
        CHECK (add (audioId, "CLAP-Twin").ok == true);
        REQUIRE (m.undo.undo());   // only the last good insert
        CHECK (m.state.isEquivalentTo (before));
        CHECK (m.undo.getUndoDescription() == undoName);

        m.undo.beginNewTransaction();
        const auto folderId = m.addFolderTrack ("Folder")[ids::id].toString();
        CHECK_THAT (add (folderId, "Clean EQ").error.toStdString(), ContainsSubstring ("no audio"));
        CHECK_FALSE (callTool (host, AccessLevel::readOnly, "add_plugin",
                               Json().set ("track", audioId).set ("plugin", "Clean EQ")).ok);
    }
}

// ── One call, one undo step ──────────────────────────────────────────────────

TEST_CASE ("A call that changes nothing leaves no undo step and keeps redo", "[agent][tools][undo]")
{
    FakeHost host;
    auto& m = host.project;
    auto track = m.tracks().getChild (0);
    const auto id = track[ids::id].toString();
    m.undo.beginNewTransaction();
    m.setTrackGainDb (track, -1.0f);
    m.undo.clearUndoHistory();
    auto mix = [&] (const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, "set_track_mix", args ("{\"track\":\"" + id + "\"," + json + "}"));
    };

    const auto real = mix (R"("gainDb":0)");
    REQUIRE (real.ok);
    CHECK ((bool) prop (real.value, "changed"));
    CHECK (m.undo.getUndoDescriptions().size() == 1);

    // Mute is already off (an absent property); writing it would once have
    // cost an empty undo step that a later Undo silently spent.
    const auto before = m.state.createCopy();
    const StateWatch watch (m.state);
    for (int i = 0; i < 2; ++i)
    {
        const auto noop = mix (R"("mute":false,"gainDb":0)");
        REQUIRE (noop.ok);
        CHECK_FALSE ((bool) prop (noop.value, "changed"));
    }
    CHECK (watch.changes == 0);
    CHECK (m.state.isEquivalentTo (before));
    CHECK (m.undo.getUndoDescriptions().size() == 1);

    // So the next Undo is the real edit, as the user expects...
    REQUIRE (m.undo.undo());
    CHECK (ProjectModel::getTrackGainDb (track) == -1.0f);

    // ...and a no-op does not throw away the redo history either.
    REQUIRE (m.undo.canRedo());
    CHECK_FALSE ((bool) prop (mix (R"("mute":false)").value, "changed"));
    REQUIRE (m.undo.canRedo());
    REQUIRE (m.undo.redo());
    CHECK (ProjectModel::getTrackGainDb (track) == 0.0f);
}

TEST_CASE ("Model edits inside one agent call share one undo step", "[agent][tools][undo]")
{
    FakeHost host;
    auto& m = host.project;
    // These containers are created on first use, outside undo.
    m.markers();
    m.tempoPoints();
    m.timeSignaturePoints();
    m.keySignaturePoints();
    const auto before = m.state.createCopy();
    {
        // Each of these opens its own step when called from the UI.
        const ProjectModel::ScopedUndoStep step (m, "Agent: several");
        m.addMarker (1.0, "A");
        m.addTempoPoint (8.0, 100.0);
        m.addKeySignaturePoint (16.0, 9, 2);
    }
    CHECK (m.undo.getUndoDescriptions() == juce::StringArray { "Agent: several" });
    REQUIRE (m.undo.undo());
    CHECK (m.state.isEquivalentTo (before));

    // Outside a scope they still do.
    m.addMarker (1.0, "B");
    m.addMarker (2.0, "C");
    CHECK (m.undo.getUndoDescriptions().size() == 2);
}

TEST_CASE ("Tempo, meter, key and markers are one undo step each", "[agent][tools][timeline]")
{
    FakeHost host;
    auto& m = host.project;
    // These containers are created on first use, outside undo.
    m.markers();
    m.tempoPoints();
    m.timeSignaturePoints();
    m.keySignaturePoints();
    const auto before = m.state.createCopy();
    auto call = [&] (const char* tool, const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, tool, args (json));
    };

    REQUIRE (call ("set_tempo", R"({"bpm":124})").ok);
    CHECK_THAT (m.tempoMap().points[0].bpm, WithinAbs (124.0, 1.0e-9));
    CHECK (m.undo.getUndoDescription() == "Agent: Set tempo to 124 BPM");
    CHECK_FALSE ((bool) prop (call ("set_tempo", R"({"bpm":124})").value, "changed"));
    REQUIRE (call ("set_tempo", R"({"bpm":140,"atBeat":64})").ok);
    CHECK (m.tempoMap().points.size() == 2);

    REQUIRE (call ("set_time_signature", R"({"numerator":3,"denominator":4,"atBar":3})").ok);
    const auto meters = m.timeSignatureMap();
    REQUIRE (meters.points.size() == 2);
    CHECK_THAT (meters.points[1].quarter, WithinAbs (8.0, 1.0e-9));   // bar 3 of 4/4
    CHECK_THAT (call ("set_time_signature", R"({"numerator":7,"denominator":6})").error.toStdString(),
                ContainsSubstring ("denominator"));

    REQUIRE (call ("set_key_signature", R"({"root":"A","mode":"minor"})").ok);
    CHECK (m.keySignatureMap().points[0].signature.root == 9);
    CHECK (m.keySignatureMap().points[0].signature.mode == 2);
    CHECK_FALSE (call ("set_key_signature", R"({"root":"H","mode":"minor"})").ok);

    const auto section = call ("add_marker", R"({"name":"Drop","startBeat":80,"lengthBeats":48})");
    REQUIRE (section.ok);
    const auto marker = m.state.getChildWithName (ids::Markers).getChild (0);
    CHECK_THAT ((double) marker[ids::time], WithinAbs (80.0, 1.0e-9));
    CHECK_THAT ((double) marker[ids::length], WithinAbs (48.0, 1.0e-9));
    CHECK (m.undo.getUndoDescription() == "Agent: Add section \"Drop\"");

    const int steps = m.undo.getUndoDescriptions().size();
    CHECK (steps == 5);   // two tempos, the meter, the key and the section; refusals made none

    CHECK_THAT (call ("delete_timeline_item", R"({"kind":"tempo","atBeat":0})").error.toStdString(),
                ContainsSubstring ("start of the song"));
    REQUIRE (call ("delete_timeline_item", R"({"kind":"tempo","atBeat":64})").ok);
    CHECK (m.tempoMap().points.size() == 1);
    REQUIRE (call ("delete_timeline_item", "{\"markerId\":\"" + prop (section.value, "markerId").toString() + "\"}").ok);
    CHECK (m.state.getChildWithName (ids::Markers).getNumChildren() == 0);
    REQUIRE (m.undo.getUndoDescriptions().size() == steps + 2);

    for (int i = 0; i < steps + 2; ++i)
        REQUIRE (m.undo.undo());
    CHECK (m.state.isEquivalentTo (before));
}

// ── The master bus ───────────────────────────────────────────────────────────

TEST_CASE ("The master fader and native strip are reachable", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    auto call = [&] (const char* tool, const juce::var& arguments, AccessLevel level = AccessLevel::readWrite)
    {
        return callTool (host, level, tool, arguments);
    };

    const auto set = call ("set_track_mix", args (R"({"track":"master","gainDb":-0.5})"));
    REQUIRE (set.ok);
    CHECK_THAT ((double) m.getMasterGainDb(), WithinAbs (-0.5, 1.0e-6));
    CHECK (m.undo.getUndoDescription() == "Agent: Set \"Master\" mix");
    CHECK_THAT (call ("set_track_mix", args (R"({"track":"master","pan":0.2})")).error.toStdString(),
                ContainsSubstring ("fader (gainDb) only"));

    const auto details = call ("get_track_details", args (R"({"track":"master"})"), AccessLevel::readOnly);
    REQUIRE (details.ok);
    CHECK (prop (details.value, "kind").toString() == "master");
    CHECK_THAT ((double) prop (details.value, "gainDb"), WithinAbs (-0.5, 1.0e-6));
    const auto* strip = prop (details.value, "nativeStrip").getArray();
    REQUIRE (strip != nullptr);
    REQUIRE (strip->size() == 3);
    CHECK (prop ((*strip)[2], "id").toString() == "master:limiter");

    const bool limiterOn = (bool) prop ((*strip)[2], "enabled");
    const auto toggled = call ("set_plugin_enabled", Json().set ("pluginId", "master:limiter").set ("enabled", ! limiterOn));
    REQUIRE (toggled.ok);
    CHECK ((bool) prop (toggled.value, "changed"));
    CHECK (ProjectModel::getNativeModuleEnabled (m.master(), ProjectModel::NativeModule::limiter) == ! limiterOn);
    CHECK_FALSE ((bool) prop (call ("set_plugin_enabled", Json().set ("pluginId", "master:limiter")
                                                              .set ("enabled", ! limiterOn)).value, "changed"));
    CHECK_THAT (call ("remove_plugin", args (R"({"pluginId":"master:limiter"})")).error.toStdString(),
                ContainsSubstring ("cannot be removed"));
}

// ── Clips and notes ──────────────────────────────────────────────────────────

TEST_CASE ("Clips can be repeated, moved and deleted, one undo step each", "[agent][tools][clips]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto keys = m.addMidiTrack ("Keys");
    auto bass = m.addMidiTrack ("Bass");
    m.undo.clearUndoHistory();
    auto call = [&] (const char* tool, const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, tool, args (json));
    };
    const auto added = call ("add_midi_clip", R"({"track":"Keys","startBeat":0,"lengthBeats":4,
                                                  "notes":[{"pitch":60,"startBeat":0,"lengthBeats":1}]})");
    REQUIRE (added.ok);
    const auto clipId = prop (added.value, "clipId").toString();
    const auto afterAdd = m.state.createCopy();

    SECTION ("repeat")
    {
        const auto repeated = call ("duplicate_clip", "{\"clipId\":\"" + clipId + "\",\"count\":3}");
        REQUIRE (repeated.ok);
        const auto clips = keys.getChildWithName (ids::Clips);
        REQUIRE (clips.getNumChildren() == 4);
        CHECK_THAT ((double) prop (prop (repeated.value, "clips")[2], "startBeat"), WithinAbs (12.0, 1.0e-9));
        juce::StringArray sources;
        for (const auto clip : clips)
            sources.addIfNotAlreadyThere (clip[ids::contentRef].toString());
        CHECK (sources.size() == 4);   // independent copies
        CHECK (m.undo.getUndoDescription() == "Agent: Repeat clip 3 times");
        REQUIRE (m.undo.undo());
        CHECK (m.state.isEquivalentTo (afterAdd));

        const auto linked = call ("duplicate_clip",
                                  "{\"clipId\":\"" + clipId + "\",\"linked\":true,\"track\":\"Bass\",\"startBeat\":16}");
        REQUIRE (linked.ok);
        const auto copy = bass.getChildWithName (ids::Clips).getChild (0);
        CHECK (copy[ids::contentRef] == keys.getChildWithName (ids::Clips).getChild (0)[ids::contentRef]);
        CHECK_THAT ((double) copy[ids::start], WithinAbs (16.0, 1.0e-9));
    }

    SECTION ("move")
    {
        const auto moved = call ("move_clip", "{\"clipId\":\"" + clipId + "\",\"startBeat\":8,\"track\":\"Bass\"}");
        REQUIRE (moved.ok);
        CHECK ((bool) prop (moved.value, "changed"));
        CHECK (keys.getChildWithName (ids::Clips).getNumChildren() == 0);
        REQUIRE (bass.getChildWithName (ids::Clips).getNumChildren() == 1);
        CHECK ((double) bass.getChildWithName (ids::Clips).getChild (0)[ids::start] == 8.0);
        CHECK (m.undo.getUndoDescriptions().size() == 2);
        CHECK_FALSE ((bool) prop (call ("move_clip", "{\"clipId\":\"" + clipId + "\",\"startBeat\":8}").value, "changed"));
        CHECK (m.undo.getUndoDescriptions().size() == 2);

        const auto audioId = m.tracks().getChild (0)[ids::id].toString();
        CHECK_THAT (call ("move_clip", "{\"clipId\":\"" + clipId + "\",\"track\":\"" + audioId + "\"}").error.toStdString(),
                    ContainsSubstring ("cannot go on"));
        REQUIRE (m.undo.undo());
        CHECK (m.state.isEquivalentTo (afterAdd));
    }

    SECTION ("delete")
    {
        CHECK_FALSE (call ("delete_clip", "{\"clipIds\":[\"" + clipId + "\",\"nope\"]}").ok);
        CHECK (m.state.isEquivalentTo (afterAdd));
        REQUIRE (call ("delete_clip", "{\"clipId\":\"" + clipId + "\"}").ok);
        CHECK (keys.getChildWithName (ids::Clips).getNumChildren() == 0);
        REQUIRE (m.undo.undo());
        CHECK (m.state.isEquivalentTo (afterAdd));
    }
}

TEST_CASE ("Notes in an existing clip can be edited in one undo step", "[agent][tools][clips]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    m.addMidiTrack ("Keys");
    m.undo.clearUndoHistory();
    const auto added = callTool (host, AccessLevel::readWrite, "add_midi_clip", args (R"({
        "track":"Keys","startBeat":4,"lengthBeats":4,
        "notes":[{"pitch":60,"startBeat":0,"lengthBeats":1,"velocity":100},
                 {"pitch":64,"startBeat":1.1,"lengthBeats":0.5,"velocity":100},
                 {"pitch":67,"startBeat":2,"lengthBeats":1,"velocity":50}]})"));
    REQUIRE (added.ok);
    const auto clipId = prop (added.value, "clipId").toString();
    const auto afterAdd = m.state.createCopy();
    auto edit = [&] (const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, "edit_midi_notes", args ("{\"clipId\":\"" + clipId + "\"," + json + "}"));
    };

    const auto edited = edit (R"("remove":[{"pitch":60,"startBeat":0}],"transpose":2,"quantizeBeats":0.5,
                                 "velocityScale":0.5,"add":[{"pitch":72,"startBeat":3,"lengthBeats":1,"velocity":127}])");
    REQUIRE (edited.ok);
    CHECK ((int) prop (edited.value, "removed") == 1);
    CHECK ((int) prop (edited.value, "modified") == 2);   // both kept notes moved and re-velocitied
    CHECK ((int) prop (edited.value, "noteCount") == 3);
    CHECK (m.undo.getUndoDescriptions().size() == 2);

    const auto details = callTool (host, AccessLevel::readOnly, "get_track_details", args (R"({"track":"Keys"})"));
    const auto notes = prop (prop (details.value, "clips")[0], "notes");
    REQUIRE (notes.getArray()->size() == 3);
    CHECK ((int) prop (notes[0], "pitch") == 66);
    CHECK_THAT ((double) prop (notes[0], "startBeat"), WithinAbs (1.0, 1.0e-9));   // 1.1 snapped
    CHECK ((int) prop (notes[0], "velocity") == 50);
    CHECK ((int) prop (notes[1], "pitch") == 69);
    CHECK ((int) prop (notes[1], "velocity") == 25);
    CHECK ((int) prop (notes[2], "pitch") == 72);   // added after the scaling
    CHECK ((int) prop (notes[2], "velocity") == 127);

    REQUIRE (m.undo.undo());
    CHECK (m.state.isEquivalentTo (afterAdd));

    CHECK_THAT (edit (R"("remove":[{"pitch":61,"startBeat":0}])").error.toStdString(), ContainsSubstring ("no note 61"));
    CHECK_THAT (edit (R"("transpose":100)").error.toStdString(), ContainsSubstring ("outside the MIDI range"));
    CHECK_THAT (edit (R"("velocityScale":1)").error.toStdString(), ContainsSubstring ("Nothing to do"));
    CHECK (m.state.isEquivalentTo (afterAdd));
    CHECK (m.undo.getUndoDescriptions().size() == 1);
}

// ── Removing and bypassing ───────────────────────────────────────────────────

TEST_CASE ("Tracks and plug-ins can be removed or bypassed and come back with Undo", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto keys = m.addMidiTrack ("Keys");
    m.undo.clearUndoHistory();
    const auto keysId = keys[ids::id].toString();
    auto eq = addTestPlugin (m, keys, "Fake EQ");
    const auto eqId = eq[ids::id].toString();
    host.parameters->plugins[eqId] = makeParameters ({ "Gain" });
    const auto before = m.state.createCopy();
    auto call = [&] (const char* tool, const juce::var& arguments)
    {
        return callTool (host, AccessLevel::readWrite, tool, arguments);
    };

    const auto bypass = call ("set_plugin_enabled", Json().set ("pluginId", eqId).set ("enabled", false));
    REQUIRE (bypass.ok);
    CHECK ((bool) prop (bypass.value, "changed"));
    CHECK_FALSE ((bool) eq.getProperty (ids::enabled, true));
    CHECK_FALSE ((bool) prop (call ("set_plugin_enabled", Json().set ("pluginId", eqId).set ("enabled", false)).value,
                              "changed"));
    REQUIRE (m.undo.undo());
    CHECK (m.state.isEquivalentTo (before));

    REQUIRE (call ("remove_plugin", Json().set ("pluginId", eqId)).ok);
    CHECK (host.preserved.contains (eqId));   // Undo brings back how it sounds now
    CHECK (ProjectModel::getPlugins (keys).getNumChildren() == 0);
    REQUIRE (m.undo.undo());
    CHECK (m.state.isEquivalentTo (before));

    const auto deleted = call ("delete_track", Json().set ("track", "Keys"));
    REQUIRE (deleted.ok);
    CHECK_FALSE (m.getTrackById (keysId).isValid());
    CHECK (m.undo.getUndoDescription() == "Agent: Delete track \"Keys\"");
    REQUIRE (m.undo.undo());
    CHECK (m.state.isEquivalentTo (before));

    REQUIRE (call ("delete_track", Json().set ("track", keysId)).ok);
    const auto last = m.tracks().getChild (0)[ids::id].toString();
    CHECK_THAT (call ("delete_track", Json().set ("track", last)).error.toStdString(), ContainsSubstring ("only track"));
}

// ── Parameters in real units, programs and plug-in knowledge ─────────────────

TEST_CASE ("Parameters take display values and programs load as one undo step", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    const auto node = addTestPlugin (m, m.tracks().getChild (0), "Fake Synth");
    const auto id = node[ids::id].toString();
    host.parameters->plugins[id] = makeParameters ({ "Level", "Tone" });
    auto set = [&] (const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, "set_plugin_parameter",
                         args ("{\"pluginId\":\"" + id + "\"," + json + "}"));
    };

    const auto typed = set (R"("parameterName":"Level","displayValue":"25 %")");
    REQUIRE (typed.ok);
    CHECK_THAT ((double) prop (typed.value, "value"), WithinAbs (0.25, 1.0e-6));
    const auto number = set (R"("parameterName":"Level","displayValue":75)");
    REQUIRE (number.ok);
    CHECK_THAT ((double) prop (number.value, "value"), WithinAbs (0.75, 1.0e-6));
    CHECK_THAT (set (R"("parameterName":"Level","displayValue":"loud")").error.toStdString(),
                ContainsSubstring ("could not read"));
    CHECK_THAT (set (R"("parameterName":"Level")").error.toStdString(), ContainsSubstring ("exactly one"));
    CHECK_FALSE (set (R"("parameterName":"Level","value":0.5,"displayValue":"50")").ok);

    // Setting what is already there is not an edit.
    const auto steps = m.undo.getUndoDescriptions().size();
    const auto writes = host.parameters->writes;
    const auto same = set (R"("parameterIndex":1,"value":0.5)");
    REQUIRE (same.ok);
    CHECK_FALSE ((bool) prop (same.value, "changed"));
    CHECK (m.undo.getUndoDescriptions().size() == steps);
    CHECK (host.parameters->writes == writes);

    const auto info = callTool (host, AccessLevel::readOnly, "get_plugin_info", args ("{\"pluginId\":\"" + id + "\"}"));
    REQUIRE (info.ok);
    CHECK ((int) prop (prop (info.value, "programs"), "count") == 3);
    CHECK (prop (info.value, "kind").toString() == "audioEffect");

    const auto program = callTool (host, AccessLevel::readWrite, "set_plugin_program",
                                   args ("{\"pluginId\":\"" + id + "\",\"program\":\"warm pad\"}"));
    REQUIRE (program.ok);
    CHECK ((int) prop (program.value, "program") == 1);
    CHECK (host.parameters->plugins[id][0].value == 0.1f);
    CHECK (m.undo.getUndoDescription() == "Agent: Load Warm Pad on Fake Synth");
    REQUIRE (m.undo.undo());
    CHECK (host.parameters->plugins[id][0].value == 0.75f);
    CHECK (host.parameters->plugins[id][1].value == 0.5f);
    REQUIRE (m.undo.redo());
    CHECK (host.parameters->plugins[id][1].value == 0.1f);
    CHECK_FALSE (callTool (host, AccessLevel::readWrite, "set_plugin_program",
                           args ("{\"pluginId\":\"" + id + "\",\"program\":7}")).ok);
    CHECK_FALSE (callTool (host, AccessLevel::readWrite, "set_plugin_program",
                           args ("{\"pluginId\":\"" + id + "\",\"program\":\"Nope\"}")).ok);
}

TEST_CASE ("Plug-in info explains Dish Soap's own plug-ins", "[agent][tools]")
{
    FakeHost host;
    host.installed = {
        { "Dish Soap DrumSynth", "Dish Soap", "VST3", "Instrument", "1.0", "VST3-DrumSynth", true, false, false },
        { "Other Synth", "Acme", "VST3", "Instrument", "1.0", "VST3-Other", true, false, false },
    };
    const auto drums = callTool (host, AccessLevel::readOnly, "get_plugin_info", args (R"({"plugin":"Dish Soap DrumSynth"})"));
    REQUIRE (drums.ok);
    CHECK (prop (drums.value, "description").toString().isNotEmpty());
    CHECK (prop (prop (drums.value, "noteMap"), "36").toString().containsIgnoreCase ("kick"));
    CHECK (prop (drums.value, "kind").toString() == "instrument");
    CHECK (prop (drums.value, "note").toString().isNotEmpty());   // this host cannot load it

    const auto other = callTool (host, AccessLevel::readOnly, "get_plugin_info", args (R"({"plugin":"VST3-Other"})"));
    REQUIRE (other.ok);
    CHECK (prop (other.value, "description").isVoid());

    // The guide tells clients to set Drone Machine's Play; a copy without it
    // is an older build than the guide describes, and the result says so.
    host.installed.push_back ({ "Dish Soap Drone Machine", "Dish Soap", "VST3", "Instrument", "1.0",
                                "VST3-Drone", true, false, false });
    auto parameter = [] (const char* name)
    {
        ParameterInfo info;
        info.name = name;
        return info;
    };
    host.probes["VST3-Drone"].parameters = { parameter ("Output"), parameter ("Base Note") };
    const auto stale = callTool (host, AccessLevel::readOnly, "get_plugin_info", args (R"({"plugin":"VST3-Drone"})"));
    REQUIRE (stale.ok);
    CHECK (prop (stale.value, "warning").toString().contains ("'Play'"));
    CHECK_FALSE (prop (stale.value, "warning").toString().contains ("Base Note"));

    host.probes["VST3-Drone"].parameters.push_back (parameter ("Play"));
    const auto current = callTool (host, AccessLevel::readOnly, "get_plugin_info", args (R"({"plugin":"VST3-Drone"})"));
    REQUIRE (current.ok);
    CHECK (prop (current.value, "warning").isVoid());
    CHECK_FALSE (callTool (host, AccessLevel::readOnly, "get_plugin_info",
                           args (R"({"plugin":"Other Synth","pluginId":"x"})")).ok);
}

TEST_CASE ("The agent guide splits into sections and finds them by topic", "[agent][guide]")
{
    const auto sections = splitGuideSections (
        "# Title\nintro\n## Start here\nfirst\n```\n## not a heading\n```\n"
        "### Dish Soap Guitar\nstrums\n### Dish Soap Reverb\nspace\n## Recipes\n### Add reverb to a track\nsteps\n");
    REQUIRE (sections.size() == 5);
    CHECK (sections[0].title == "Start here");
    CHECK (sections[0].level == 2);
    CHECK (sections[0].text.contains ("## not a heading"));   // fenced, not a section
    CHECK (sections[1].level == 3);
    CHECK (sections[1].text == "### Dish Soap Guitar\nstrums");

    CHECK (findGuideSection (sections, "dish soap guitar")->title == "Dish Soap Guitar");
    CHECK (findGuideSection (sections, "Guitar")->title == "Dish Soap Guitar");        // prefix left off
    CHECK (findGuideSection (sections, "add reverb")->title == "Add reverb to a track"); // one title contains it
    CHECK (findGuideSection (sections, "reverb")->title == "Dish Soap Reverb");   // names one exactly
    CHECK (findGuideSection (sections, "dish soap") == nullptr);   // only partly in two titles: ambiguous
    CHECK (findGuideSection (sections, "") == nullptr);
}

TEST_CASE ("Every bundled plug-in has an entry in the agent guide", "[agent][guide]")
{
    REQUIRE (bundledPluginGuides().size() == 59);
    for (const auto& guide : bundledPluginGuides())
    {
        INFO (guide.product);
        const auto entry = pluginGuideEntry (guide.product);
        REQUIRE (entry.isNotEmpty());
        CHECK (entry.contains ("**Type:**"));
        CHECK (entry.contains ("**Sound:**"));
        CHECK (entry.contains ("**Good for:**"));
    }
    // The essentials and the recipes the tool description promises are there.
    for (const auto* topic : { "Start here", "Helping someone who is new to this", "Add reverb to a track",
                               "Mix my song", "Make it louder", "Bundled plug-ins" })
    {
        INFO (topic);
        CHECK (findGuideSection (guideSections(), topic) != nullptr);
    }
}

TEST_CASE ("get_guide serves the essentials, a topic list and single sections", "[agent][tools][guide]")
{
    FakeHost host;
    const auto start = callTool (host, AccessLevel::readOnly, "get_guide", args ("{}"));
    REQUIRE (start.ok);
    CHECK (prop (start.value, "text").toString().contains ("## Start here"));
    CHECK (prop (start.value, "text").toString().contains ("## Helping someone who is new to this"));
    const auto topics = prop (start.value, "topics");
    REQUIRE (topics.isArray());
    CHECK (topics.getArray()->contains ("Add reverb to a track"));
    CHECK (topics.getArray()->contains ("Dish Soap Guitar"));

    const auto guitar = callTool (host, AccessLevel::readOnly, "get_guide", args (R"({"topic":"guitar"})"));
    REQUIRE (guitar.ok);
    CHECK (prop (guitar.value, "topic").toString() == "Dish Soap Guitar");
    CHECK (prop (guitar.value, "text").toString().contains ("**Sound:**"));

    const auto missing = callTool (host, AccessLevel::readOnly, "get_guide", args (R"({"topic":"kazoo orchestra"})"));
    CHECK_FALSE (missing.ok);
    CHECK (missing.error.contains ("Topics:"));

    // get_plugin_info carries a bundled plug-in's whole entry.
    host.installed = { { "Dish Soap Reverb", "Dish Soap", "VST3", "Fx", "1.0", "VST3-Reverb", false, false, false } };
    const auto reverb = callTool (host, AccessLevel::readOnly, "get_plugin_info", args (R"({"plugin":"VST3-Reverb"})"));
    REQUIRE (reverb.ok);
    CHECK (prop (reverb.value, "guide").toString().startsWith ("### Dish Soap Reverb"));
}

// ── Undo history ─────────────────────────────────────────────────────────────

TEST_CASE ("Agents undo and redo only their own steps", "[agent][tools][undo]")
{
    FakeHost host;
    auto& m = host.project;
    auto track = m.tracks().getChild (0);
    m.undo.beginNewTransaction ("Rename track");
    m.setTrackName (track, "Vox");
    REQUIRE (callTool (host, AccessLevel::readWrite, "create_midi_track", args (R"({"name":"A"})")).ok);
    REQUIRE (callTool (host, AccessLevel::readWrite, "create_midi_track", args (R"({"name":"B"})")).ok);

    const auto history = callTool (host, AccessLevel::readOnly, "get_undo_history", {});
    REQUIRE (history.ok);
    const auto* undoList = prop (history.value, "undo").getArray();
    REQUIRE (undoList->size() == 3);
    CHECK ((bool) prop ((*undoList)[0], "byAgent"));
    CHECK_FALSE ((bool) prop ((*undoList)[2], "byAgent"));

    const auto undone = callTool (host, AccessLevel::readWrite, "undo", args (R"({"steps":5})"));
    REQUIRE (undone.ok);
    CHECK (prop (undone.value, "undone").getArray()->size() == 2);
    CHECK_THAT (prop (undone.value, "stoppedBefore").toString().toStdString(), ContainsSubstring ("Rename track"));
    CHECK (m.tracks().getNumChildren() == 1);
    CHECK (track[ids::name].toString() == "Vox");   // the user's own edit stays

    const auto refused = callTool (host, AccessLevel::readWrite, "undo", {});
    CHECK_FALSE (refused.ok);
    CHECK_THAT (refused.error.toStdString(), ContainsSubstring ("not made by an agent"));

    REQUIRE (callTool (host, AccessLevel::readWrite, "redo", {}).ok);
    CHECK (m.tracks().getNumChildren() == 2);
    CHECK_FALSE (callTool (host, AccessLevel::readOnly, "undo", {}).ok);   // needs edit access
}

// ── Save and export requests ─────────────────────────────────────────────────

TEST_CASE ("Saving and exporting are requests the user confirms", "[agent][tools]")
{
    FakeHost host;
    const auto save = callTool (host, AccessLevel::readWrite, "request_save", {});
    REQUIRE (save.ok);
    CHECK (prop (save.value, "state").toString() == "waitingForUser");
    CHECK (prop (save.value, "next").toString().isNotEmpty());
    CHECK_FALSE (callTool (host, AccessLevel::readOnly, "request_save", {}).ok);

    CHECK_THAT (callTool (host, AccessLevel::readWrite, "request_export", args (R"({"range":"loop"})")).error.toStdString(),
                ContainsSubstring ("loop is off"));
    CHECK_FALSE (callTool (host, AccessLevel::readWrite, "request_export", args (R"({"sampleRate":22050})")).ok);
    const auto exported = callTool (host, AccessLevel::readWrite, "request_export",
                                    args (R"({"format":"wav16","normalize":true,"sampleRate":48000})"));
    REQUIRE (exported.ok);
    CHECK (host.lastExport.format == "wav16");
    CHECK (host.lastExport.normalize);
    CHECK (host.lastExport.sampleRate == 48000.0);

    host.requests[0].state = "done";
    host.requests[0].file = "/songs/Glass Tide.dishsoap";
    const auto status = callTool (host, AccessLevel::readOnly, "get_request_status", args (R"({"requestId":"save-1"})"));
    REQUIRE (status.ok);
    CHECK (prop (status.value, "state").toString() == "done");
    CHECK (prop (status.value, "file").toString().endsWith ("Glass Tide.dishsoap"));
    CHECK (prop (callTool (host, AccessLevel::readOnly, "get_request_status", {}).value, "requests").getArray()->size() == 2);
    CHECK_FALSE (callTool (host, AccessLevel::readOnly, "get_request_status", args (R"({"requestId":"nope"})")).ok);
}

// ── Analysis ─────────────────────────────────────────────────────────────────

// ── Tracks, routing and sends ────────────────────────────────────────────────

TEST_CASE ("Tracks of every kind are created, renamed and routed without loops", "[agent][tools][routing]")
{
    FakeHost host;
    auto& m = host.project;
    auto call = [&] (const char* tool, const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, tool, args (json));
    };

    const auto ret = call ("create_track", R"({"kind":"return"})");
    REQUIRE (ret.ok);
    CHECK (prop (ret.value, "name").toString() == "Return 1");   // counted by kind, not track number
    CHECK (m.undo.getUndoDescription() == "Agent: Create return track");
    const auto bus = call ("create_track", R"({"kind":"bus","name":"Drum Bus"})");
    const auto audio = call ("create_track", R"({"kind":"audio"})");
    const auto keys = call ("create_track", R"({"kind":"midi","name":"Keys"})");
    REQUIRE ((bus.ok && audio.ok && keys.ok));
    CHECK (m.getTrackById (prop (audio.value, "trackId").toString())[ids::kind].toString() == "audio");
    CHECK_FALSE (call ("create_track", R"({"kind":"folder"})").ok);

    const auto renamed = call ("rename_track", R"({"track":"Return 1","name":"Hall"})");
    REQUIRE (renamed.ok);
    CHECK ((bool) prop (renamed.value, "changed"));
    const auto steps = m.undo.getUndoDescriptions().size();
    CHECK_FALSE ((bool) prop (call ("rename_track", R"({"track":"Hall","name":"Hall"})").value, "changed"));
    CHECK (m.undo.getUndoDescriptions().size() == steps);

    const auto routed = call ("set_track_output", R"({"track":"Keys","output":"Drum Bus"})");
    REQUIRE (routed.ok);
    const auto keysTrack = m.getTrackById (prop (keys.value, "trackId").toString());
    CHECK (ProjectModel::getTrackOutput (keysTrack) == prop (bus.value, "trackId").toString());
    CHECK (m.undo.getUndoDescription().startsWith ("Agent: Route \"Keys\""));

    // The bus feeds the return; routing the return into the bus would loop.
    REQUIRE (call ("set_track_output", R"({"track":"Drum Bus","output":"Hall"})").ok);
    CHECK_THAT (call ("set_track_output", R"({"track":"Hall","output":"Drum Bus"})").error.toStdString(),
                ContainsSubstring ("feedback loop"));
    CHECK_THAT (call ("set_track_output", R"({"track":"Keys","output":"Keys"})").error.toStdString(),
                ContainsSubstring ("itself"));
    CHECK_THAT (call ("set_track_output", "{\"track\":\"Drum Bus\",\"output\":\""
                                          + prop (audio.value, "trackId").toString() + "\"}").error.toStdString(),
                ContainsSubstring ("bus or return track only"));

    REQUIRE (call ("set_track_output", R"({"track":"Keys","output":"master"})").ok);
    CHECK (ProjectModel::getTrackOutput (keysTrack).isEmpty());
    REQUIRE (m.undo.undo());
    CHECK (ProjectModel::getTrackOutput (keysTrack) == prop (bus.value, "trackId").toString());
}

TEST_CASE ("Sends are added, changed and removed in one undo step each", "[agent][tools][routing]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto lead = m.addMidiTrack ("Lead");
    auto hall = m.addReturnTrack ("Hall");
    auto plate = m.addReturnTrack ("Plate");
    m.undo.clearUndoHistory();
    auto call = [&] (const char* tool, const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, tool, args (json));
    };

    const auto added = call ("set_send", R"({"track":"Lead","dest":"Hall","levelDb":-12,"preFader":true})");
    REQUIRE (added.ok);
    CHECK ((bool) prop (added.value, "created"));
    auto send = ProjectModel::getSends (lead).getChild (0);
    CHECK_THAT ((double) send[ids::level], WithinAbs (-12.0, 1.0e-6));
    CHECK (send[ids::prePost].toString() == "pre");
    CHECK (m.undo.getUndoDescriptions().size() == 1);

    // Same values again: no change, no step.
    CHECK_FALSE ((bool) prop (call ("set_send", R"({"track":"Lead","dest":"Hall","levelDb":-12})").value, "changed"));
    CHECK (m.undo.getUndoDescriptions().size() == 1);
    REQUIRE ((bool) prop (call ("set_send", R"({"track":"Lead","dest":"Hall","on":false})").value, "changed"));
    CHECK_FALSE ((bool) send.getProperty (ids::on, true));

    CHECK_THAT (call ("set_send", R"({"track":"Hall","dest":"Lead"})").error.toStdString(),
                ContainsSubstring ("bus or return track only"));
    // Sends count as routes: Hall -> Plate makes Plate -> Hall a loop.
    REQUIRE (call ("set_send", R"({"track":"Hall","dest":"Plate"})").ok);
    CHECK_THAT (call ("set_send", R"({"track":"Plate","dest":"Hall"})").error.toStdString(),
                ContainsSubstring ("feedback loop"));

    const auto details = callTool (host, AccessLevel::readOnly, "get_track_details", args (R"({"track":"Lead"})"));
    REQUIRE (details.ok);
    CHECK (prop (prop (prop (details.value, "routing"), "sends")[0], "destName").toString() == "Hall");

    REQUIRE (call ("remove_send", R"({"track":"Lead","dest":"Hall"})").ok);
    CHECK (ProjectModel::getSends (lead).getNumChildren() == 0);
    CHECK_FALSE (call ("remove_send", R"({"track":"Lead","dest":"Hall"})").ok);
    REQUIRE (m.undo.undo());
    CHECK (ProjectModel::getSends (lead).getNumChildren() == 1);
    juce::ignoreUnused (hall, plate);
}

TEST_CASE ("Clip names, gain, mute and MIDI length change in one undo step", "[agent][tools][clips]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    m.addMidiTrack ("Keys");
    m.undo.clearUndoHistory();
    auto call = [&] (const char* tool, const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, tool, args (json));
    };
    const auto added = call ("add_midi_clip", R"({"track":"Keys","startBeat":0,"lengthBeats":8,
                                                  "notes":[{"pitch":60,"startBeat":0,"lengthBeats":1},
                                                           {"pitch":62,"startBeat":6,"lengthBeats":1}]})");
    REQUIRE (added.ok);
    const auto clipId = prop (added.value, "clipId").toString();
    const auto clip = [&]
    {
        return m.tracks().getChildWithProperty (ids::name, "Keys").getChildWithName (ids::Clips)
                         .getChildWithProperty (ids::id, clipId);
    };
    const auto steps = m.undo.getUndoDescriptions().size();

    const auto changed = call ("set_clip", "{\"clipId\":\"" + clipId
                                           + "\",\"name\":\"Hook\",\"gainDb\":-3,\"muted\":true,\"lengthBeats\":4}");
    REQUIRE (changed.ok);
    CHECK ((bool) prop (changed.value, "changed"));
    CHECK (clip()[ids::name].toString() == "Hook");
    CHECK_THAT ((double) ProjectModel::getClipGainDb (clip()), WithinAbs (-3.0, 0.01));
    CHECK (ProjectModel::getClipMuted (clip()));
    CHECK_THAT ((double) clip()[ids::length], WithinAbs (4.0, 1.0e-9));
    CHECK ((int) prop (changed.value, "notesPastEnd") == 1);
    CHECK (m.undo.getUndoDescriptions().size() == steps + 1);

    CHECK_FALSE ((bool) prop (call ("set_clip", "{\"clipId\":\"" + clipId + "\",\"name\":\"Hook\"}").value, "changed"));
    CHECK (m.undo.getUndoDescriptions().size() == steps + 1);
    REQUIRE (m.undo.undo());
    CHECK (clip()[ids::name].toString() == "MIDI clip");
    CHECK_THAT ((double) clip()[ids::length], WithinAbs (8.0, 1.0e-9));
}

TEST_CASE ("Linked copies report their link group, and clip lists can be left out", "[agent][tools][clips]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    m.addMidiTrack ("Keys");
    m.undo.clearUndoHistory();
    auto call = [&] (const char* tool, const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, tool, args (json));
    };
    const auto added = call ("add_midi_clip", R"({"track":"Keys","startBeat":0,"lengthBeats":4})");
    REQUIRE (added.ok);
    REQUIRE (call ("duplicate_clip", "{\"clipId\":\"" + prop (added.value, "clipId").toString()
                                     + "\",\"linked\":true}").ok);
    const auto details = call ("get_track_details", R"({"track":"Keys"})");
    REQUIRE (details.ok);
    const auto clips = prop (details.value, "clips");
    REQUIRE (clips.size() == 2);
    CHECK (prop (clips[0], "linkGroup").toString().isNotEmpty());
    CHECK (prop (clips[0], "linkGroup") == prop (clips[1], "linkGroup"));

    const auto brief = call ("get_track_details", R"({"track":"Keys","includeClips":false})");
    REQUIRE (brief.ok);
    CHECK ((int) prop (brief.value, "clipCount") == 2);
    CHECK (prop (brief.value, "clips").isVoid());
}

// ── Automation and transport ─────────────────────────────────────────────────

TEST_CASE ("Automation lanes are written, read and cleared by name", "[agent][tools][automation]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto pad = m.addMidiTrack ("Pad");
    m.addReturnTrack ("Hall");
    m.undo.clearUndoHistory();
    const auto filter = addTestPlugin (m, pad, "Filter");
    const auto filterId = filter[ids::id].toString();
    host.parameters->plugins[filterId] = makeParameters ({ "Cutoff", "Resonance" });
    auto call = [&] (const char* tool, const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, tool, args (json));
    };

    // A fade: gain points in dB, one undo step.
    const auto fade = call ("set_automation", R"({"track":"Pad","control":"gain",
        "points":[{"beat":0,"value":0},{"beat":16,"value":-60,"curve":0.5}]})");
    REQUIRE (fade.ok);
    CHECK ((bool) prop (fade.value, "changed"));
    CHECK (m.undo.getUndoDescriptions().size() == 1);
    CHECK (m.undo.getUndoDescription() == "Agent: Automate Gain on Pad");
    auto lane = ProjectModel::getLane (pad, ids::gainDb);
    REQUIRE (lane.getNumChildren() == 2);
    CHECK_THAT ((double) lane.getChild (1)[ids::time], WithinAbs (16.0, 1.0e-9));
    CHECK_THAT ((double) lane.getChild (1)[ids::value], WithinAbs (-60.0, 1.0e-6));
    CHECK_THAT ((double) lane.getChild (1)[ids::curve], WithinAbs (0.5, 1.0e-6));

    // Writing the same points again changes nothing.
    CHECK_FALSE ((bool) prop (call ("set_automation", R"({"track":"Pad","control":"gain",
        "points":[{"beat":0,"value":0},{"beat":16,"value":-60,"curve":0.5}]})").value, "changed"));
    CHECK (m.undo.getUndoDescriptions().size() == 1);

    // "range" replaces only what lies between the new points.
    REQUIRE (call ("set_automation", R"({"track":"Pad","control":"gain",
        "points":[{"beat":4,"value":-6},{"beat":20,"value":-12}]})").ok);
    CHECK (lane.getNumChildren() == 3);   // beat 0 stays, 16 is replaced
    CHECK_THAT (call ("set_automation", R"({"track":"Pad","control":"gain","points":[{"beat":1,"value":12}]})")
                    .error.toStdString(), ContainsSubstring ("between -60"));

    // A plug-in parameter by name, written as the plug-in shows it.
    const auto cutoff = call ("set_automation", "{\"pluginId\":\"" + filterId + "\",\"parameterName\":\"Cutoff\","
                                                "\"points\":[{\"beat\":0,\"displayValue\":\"20 %\"},{\"beat\":8,\"value\":0.9}]}");
    REQUIRE (cutoff.ok);
    const auto ref = ProjectModel::pluginParameterLaneId (filterId, 0);
    CHECK_THAT ((double) ProjectModel::getLane (pad, ref).getChild (0)[ids::value], WithinAbs (0.2, 1.0e-6));
    CHECK (prop (prop (cutoff.value, "lane"), "label").toString() == "Filter: Cutoff");

    // Setting an automated parameter says so.
    const auto set = call ("set_plugin_parameter", "{\"pluginId\":\"" + filterId + "\",\"parameterName\":\"Cutoff\",\"value\":0.3}");
    REQUIRE (set.ok);
    CHECK ((bool) prop (set.value, "automated"));

    // Mute takes true/false; a send lane needs the send first.
    REQUIRE (call ("set_automation", R"({"track":"Pad","control":"mute","points":[{"beat":32,"value":true}]})").ok);
    CHECK_THAT ((double) ProjectModel::getLane (pad, ids::mute).getChild (0)[ids::value], WithinAbs (1.0, 1.0e-9));
    REQUIRE (call ("set_automation", R"({"track":"Pad","control":"mute","points":[{"beat":0,"value":false},{"beat":32,"value":true}]})").ok);
    {
        const auto muteLane = callTool (host, AccessLevel::readOnly, "get_automation",
                                        args (R"({"track":"Pad"})"));
        REQUIRE (muteLane.ok);
        const auto text = juce::JSON::toString (muteLane.value);
        CHECK (text.contains ("\"unmuted\""));   // not "on", which read as "mute on"
        CHECK (text.contains ("\"muted\""));
    }
    CHECK_THAT (call ("set_automation", R"({"track":"Pad","control":"send","sendTo":"Hall","points":[{"beat":0,"value":-6}]})")
                    .error.toStdString(), ContainsSubstring ("set_send first"));

    // Reading: lanes by name, points in beats with the plug-in's text.
    const auto read = callTool (host, AccessLevel::readOnly, "get_automation", args (R"({"track":"Pad"})"));
    REQUIRE (read.ok);
    const auto lanes = prop (read.value, "lanes");
    REQUIRE (lanes.size() == 3);
    bool sawCutoff = false;
    for (const auto& l : *lanes.getArray())
        if (prop (l, "control").toString() == "plugin")
        {
            sawCutoff = true;
            CHECK (prop (l, "parameterName").toString() == "Cutoff");
            CHECK (prop (prop (l, "points")[0], "text").toString() == "20 %");
        }
    CHECK (sawCutoff);
    const auto details = callTool (host, AccessLevel::readOnly, "get_track_details", args (R"({"track":"Pad","includeClips":false})"));
    CHECK (prop (prop (details.value, "automationLanes")[0], "label").toString().isNotEmpty());

    // Clearing a range keeps the rest; clearing all removes the lane.
    const auto partial = call ("clear_automation", R"({"track":"Pad","control":"gain","startBeat":10,"endBeat":30})");
    REQUIRE (partial.ok);
    CHECK ((int) prop (partial.value, "removedPoints") == 1);
    CHECK (ProjectModel::getLane (pad, ids::gainDb).getNumChildren() == 2);
    const auto all = call ("clear_automation", R"({"track":"Pad","control":"gain"})");
    REQUIRE (all.ok);
    CHECK ((bool) prop (all.value, "laneRemoved"));
    CHECK_FALSE (ProjectModel::getLane (pad, ids::gainDb).isValid());
    CHECK_FALSE ((bool) prop (call ("clear_automation", R"({"track":"Pad","control":"gain"})").value, "changed"));
    REQUIRE (m.undo.undo());
    CHECK (ProjectModel::getLane (pad, ids::gainDb).getNumChildren() == 2);

    // Off ignores the lanes; the tools say so and can switch it back.
    REQUIRE (call ("set_track_mix", R"({"track":"Pad","automationMode":"off"})").ok);
    CHECK (ProjectModel::getTrackAutoMode (pad) == ProjectModel::AutoMode::off);
    CHECK_THAT (prop (call ("set_automation", R"({"track":"Pad","control":"pan","points":[{"beat":0,"value":-1}]})").value,
                      "note").toString().toStdString(), ContainsSubstring ("Off"));
}

TEST_CASE ("The master strip's parameters are automated on the master", "[agent][tools][automation]")
{
    FakeHost host;
    auto& m = host.project;
    host.parameters->plugins["master:limiter"] = makeParameters ({ "Gain", "Ceiling" });
    const auto written = callTool (host, AccessLevel::readWrite, "set_automation", args (R"({
        "pluginId":"master:limiter","parameterName":"Gain","points":[{"beat":0,"value":0.1}]})"));
    REQUIRE (written.ok);
    const auto ref = ProjectModel::nativeParamRef (ProjectModel::NativeModule::limiter, "param0");
    CHECK (ProjectModel::getLane (m.master(), ref).getNumChildren() == 1);
    const auto read = callTool (host, AccessLevel::readOnly, "get_automation", args (R"({"track":"master"})"));
    REQUIRE (read.ok);
    CHECK (prop (prop (read.value, "lanes")[0], "pluginId").toString() == "master:limiter");
    CHECK (prop (prop (read.value, "lanes")[0], "parameterName").toString() == "Gain");
    CHECK_THAT (callTool (host, AccessLevel::readWrite, "set_automation",
                          args (R"({"track":"master","control":"pan","points":[{"beat":0,"value":0}]})")).error.toStdString(),
                ContainsSubstring ("gain only"));
}

TEST_CASE ("Transport requests reach the host and are not undo steps", "[agent][tools][transport]")
{
    FakeHost host;
    auto& m = host.project;
    auto call = [&] (const juce::String& json, AccessLevel level = AccessLevel::readWrite)
    {
        return callTool (host, level, "set_transport", args (json));
    };

    const auto moved = call (R"({"positionBeat":8,"loop":{"startBeat":8,"endBeat":24},"metronome":true,"action":"play"})");
    REQUIRE (moved.ok);
    CHECK_THAT (host.transportState.playheadSeconds, WithinAbs (m.beatsToSeconds (8.0), 1.0e-9));
    CHECK (host.transportState.loopOn);
    CHECK_THAT (host.transportState.loopEndSeconds, WithinAbs (m.beatsToSeconds (24.0), 1.0e-9));
    CHECK (host.transportState.metronome);
    CHECK ((bool) prop (prop (moved.value, "transport"), "playing"));
    CHECK (m.undo.getUndoDescriptions().isEmpty());

    REQUIRE (call (R"({"action":"stop","loop":{"on":false}})").ok);
    CHECK_FALSE (host.transportState.playing);
    CHECK_FALSE (host.transportState.loopOn);

    CHECK_THAT (call ("{}").error.toStdString(), ContainsSubstring ("Nothing to do"));
    CHECK_THAT (call (R"({"loop":{"startBeat":8}})").error.toStdString(), ContainsSubstring ("together"));
    CHECK_FALSE (call (R"({"action":"play"})", AccessLevel::readOnly).ok);
    host.refuseTransport = "Playback did not start: waiting for the external MIDI transport.";
    CHECK_THAT (call (R"({"action":"play"})").error.toStdString(), ContainsSubstring ("external MIDI"));
}

TEST_CASE ("Importing audio is a request the user answers", "[agent][tools]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    m.addMidiTrack ("Keys");
    m.undo.clearUndoHistory();
    CHECK_THAT (callTool (host, AccessLevel::readWrite, "request_import_audio", args (R"({"track":"Keys"})"))
                    .error.toStdString(), ContainsSubstring ("audio track"));
    const auto audioId = m.tracks().getChild (0)[ids::id].toString();
    REQUIRE (m.tracks().getChild (0)[ids::kind].toString() == "audio");
    const auto asked = callTool (host, AccessLevel::readWrite, "request_import_audio",
                                 Json().set ("track", audioId).set ("startBeat", 16));
    REQUIRE (asked.ok);
    CHECK (prop (asked.value, "state").toString() == "waitingForUser");
    CHECK (host.lastImport.trackId == audioId);
    CHECK_THAT (host.lastImport.startSeconds, WithinAbs (m.beatsToSeconds (16.0), 1.0e-9));
    const auto status = callTool (host, AccessLevel::readOnly, "get_request_status", {});
    CHECK (prop (prop (status.value, "requests")[0], "kind").toString() == "importAudio");
    CHECK (m.undo.getUndoDescriptions().isEmpty());
}

TEST_CASE ("Integrated loudness follows BS.1770", "[agent][analysis]")
{
    // A 997 Hz sine at -20 dBFS in both channels reads -20 LUFS.
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        INFO (rate);
        const auto tone = sine (rate, 10.0, 997.0, 0.1f);
        CHECK_THAT (integratedLoudness (tone, rate), WithinAbs (-20.0, 0.1));
    }

    // One channel only: 3 dB lower.
    auto left = sine (48000.0, 10.0, 997.0, 0.1f);
    left.clear (1, 0, left.getNumSamples());
    CHECK_THAT (integratedLoudness (left, 48000.0), WithinAbs (-23.01, 0.1));

    // The relative gate ignores a long quiet tail.
    auto gated = sine (48000.0, 20.0, 997.0, 0.1f);
    gated.applyGain (gated.getNumSamples() / 2, gated.getNumSamples() / 2, 0.001f);   // -60 dB second half
    CHECK_THAT (integratedLoudness (gated, 48000.0), WithinAbs (-20.0, 0.2));

    juce::AudioBuffer<float> silence (2, 48000 * 5);
    silence.clear();
    CHECK_FALSE (std::isfinite (integratedLoudness (silence, 48000.0)));
}

TEST_CASE ("Mix analysis reports peaks, clipping and spectrum", "[agent][analysis]")
{
    const auto tone = sine (48000.0, 5.0, 1000.0, 0.5f);
    const auto clean = analyseMix (tone, 48000.0);
    CHECK_THAT (clean.samplePeakDb, WithinAbs (-6.02, 0.05));
    CHECK (clean.truePeakDb >= clean.samplePeakDb - 0.01);
    CHECK (clean.samplesOverFullScale == 0);
    REQUIRE (clean.octaveBands.size() == 10);
    const auto loudest = std::max_element (clean.octaveBands.begin(), clean.octaveBands.end(),
        [] (const auto& a, const auto& b) { return a.levelDb < b.levelDb; });
    CHECK (loudest->centreHz == 1000.0);
    CHECK_THAT (loudest->levelDb, WithinAbs (-9.03, 0.5));   // a 0.5-amplitude sine is -9 dB mean square
    CHECK_THAT (clean.spectralCentroidHz, WithinAbs (1000.0, 50.0));
    CHECK (clean.midShare > 0.95);

    auto hot = sine (48000.0, 2.0, 100.0, 1.25f);
    const auto clipped = analyseMix (hot, 48000.0);
    CHECK (clipped.samplesOverFullScale > 0);
    CHECK (clipped.overFullScaleRegions > 10);
    CHECK_FALSE (clipped.overFullScaleAtSeconds.empty());
    CHECK (clipped.lowShare > 0.9);

    // A peak that flickers across full scale is one region, not one per sample.
    juce::AudioBuffer<float> flicker (2, 48000);
    flicker.clear();
    for (int i = 24000; i < 24040; ++i)
        for (int ch = 0; ch < 2; ++ch)
            flicker.setSample (ch, i, (i % 2) == 0 ? 1.02f : 0.98f);
    const auto flickered = analyseMix (flicker, 48000.0);
    CHECK (flickered.samplesOverFullScale == 40);
    CHECK (flickered.overFullScaleRegions == 1);
    REQUIRE (flickered.overFullScaleAtSeconds.size() == 1);
    CHECK_THAT (flickered.overFullScaleAtSeconds[0], WithinAbs (0.5, 0.001));

    const auto json = analysisToJson (clipped, 30.0, 2.0, 48000.0);
    CHECK ((double) prop (json, "startSeconds") == 30.0);
    CHECK ((double) prop (prop (json, "overFullScale"), "firstRegionsAtSeconds")[0] >= 30.0);
    CHECK (prop (json, "notes").getArray()->size() >= 1);
    // Valid JSON even for silence (no infinities).
    juce::AudioBuffer<float> silence (2, 48000);
    silence.clear();
    const auto quiet = analysisToJson (analyseMix (silence, 48000.0), 0.0, 1.0, 48000.0);
    CHECK (prop (quiet, "integratedLufs").isVoid());
    CHECK (prop (quiet, "maxShortTermLufs").isVoid());   // silence has no loudness...
    CHECK (prop (quiet, "spectrum").isVoid());           // ...and no spectral shape
    CHECK (juce::JSON::parse (toJsonLine (quiet)).isObject());

    // Under 3 s there is no short-term window, and the result says why.
    const auto brief = analysisToJson (analyseMix (sine (48000.0, 2.0, 997.0, 0.1f), 48000.0), 0.0, 2.0, 48000.0);
    CHECK (prop (brief, "maxShortTermLufs").isVoid());
    CHECK_FALSE (prop (brief, "integratedLufs").isVoid());
    CHECK (prop (brief, "notes").getArray()->size() >= 1);
}

TEST_CASE ("analyze_mix renders through the host and refuses while playing", "[agent][tools][analysis]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto keys = m.addMidiTrack ("Keys");
    m.addClip (keys, m.addMidiSource(), 0.0, 8.0, "Clip");
    m.undo.clearUndoHistory();

    double requestedStart = -1.0, requestedLength = -1.0;
    host.render = [&] (double start, double length)
    {
        requestedStart = start;
        requestedLength = length;
        RenderResult r;
        r.audio = sine (48000.0, length, 997.0, 0.1f);
        r.sampleRate = 48000.0;
        return r;
    };

    auto outcome = callTool (host, AccessLevel::readOnly, "analyze_mix", args (R"({"startSeconds":2})"));
    REQUIRE (outcome.ok);
    CHECK_THAT (requestedStart, WithinAbs (2.0, 1.0e-9));
    CHECK_THAT (requestedLength, WithinAbs (6.0, 1.0e-6));   // to the end of the last clip
    CHECK_THAT ((double) prop (outcome.value, "integratedLufs"), WithinAbs (-20.0, 0.15));

    host.transportState.playing = true;
    const auto calls = host.renderCalls;
    outcome = callTool (host, AccessLevel::readOnly, "analyze_mix", {});
    CHECK_FALSE (outcome.ok);
    CHECK (host.renderCalls == calls);
    host.transportState.playing = false;

    CHECK_FALSE (callTool (host, AccessLevel::readOnly, "analyze_mix", args (R"({"lengthSeconds":601})")).ok);
    CHECK_FALSE (callTool (host, AccessLevel::readOnly, "analyze_mix", args (R"({"startSeconds":100})")).ok);

    host.render = [] (double, double) { RenderResult r; r.error = "cancelled"; return r; };
    outcome = callTool (host, AccessLevel::readOnly, "analyze_mix", {});
    CHECK_FALSE (outcome.ok);
    CHECK (outcome.error == "cancelled");
}

TEST_CASE ("analyze_mix measures tracks one at a time without touching solo", "[agent][tools][analysis]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    auto keys = m.addMidiTrack ("Keys");
    auto bass = m.addMidiTrack ("Bass");
    m.addClip (keys, m.addMidiSource(), 0.0, 4.0, "Clip");
    const auto folderId = m.addFolderTrack ("Group")[ids::id].toString();
    m.undo.clearUndoHistory();
    host.render = [] (double, double length)
    {
        RenderResult r;
        r.audio = sine (48000.0, length, 997.0, 0.1f);
        r.sampleRate = 48000.0;
        return r;
    };
    const auto before = m.state.createCopy();

    const auto perTrack = callTool (host, AccessLevel::readOnly, "analyze_mix",
                                    args ("{\"tracks\":[\"Keys\",\"" + bass[ids::id].toString() + "\"]}"));
    REQUIRE (perTrack.ok);
    CHECK (host.soloRenders == juce::StringArray { keys[ids::id].toString(), bass[ids::id].toString() });
    const auto* results = prop (perTrack.value, "tracks").getArray();
    REQUIRE (results->size() == 2);
    CHECK (prop ((*results)[0], "trackName").toString() == "Keys");
    CHECK_THAT ((double) prop ((*results)[1], "integratedLufs"), WithinAbs (-20.0, 0.15));
    CHECK_FALSE (perTrack.value.getDynamicObject()->hasProperty ("mix"));

    host.soloRenders.clear();
    const auto withMix = callTool (host, AccessLevel::readOnly, "analyze_mix",
                                   args (R"({"tracks":["Keys"],"includeMix":true})"));
    REQUIRE (withMix.ok);
    CHECK (host.soloRenders == juce::StringArray { "", keys[ids::id].toString() });
    CHECK (prop (withMix.value, "mix").isObject());

    CHECK_THAT (callTool (host, AccessLevel::readOnly, "analyze_mix",
                          args ("{\"tracks\":[\"" + folderId + "\"]}")).error.toStdString(),
                ContainsSubstring ("no sound of its own"));
    CHECK (m.state.isEquivalentTo (before));   // solo and mute were never touched
    CHECK_FALSE (m.undo.canUndo());
}

// ── The helper's MCP session ─────────────────────────────────────────────────

TEST_CASE ("The MCP session negotiates, lists tools and forwards calls", "[agent][mcp]")
{
    AppConnection::CallResult next;
    juce::String lastTool, clientName;
    juce::var lastArguments;
    McpSession session ([&] (const juce::String& tool, const juce::var& arguments)
                        {
                            lastTool = tool;
                            lastArguments = arguments;
                            return next;
                        },
                        [&] (const juce::String& name) { clientName = name; });

    auto reply = session.handleLine (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"test-client","version":"1"}}})");
    CHECK (prop (prop (reply, "result"), "protocolVersion").toString() == "2025-06-18");
    CHECK (prop (prop (prop (reply, "result"), "capabilities"), "tools").isObject());
    CHECK (clientName == "test-client");

    reply = session.handleLine (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"1999-01-01"}})");
    CHECK (prop (prop (reply, "result"), "protocolVersion").toString()
           == McpSession::supportedProtocolVersions()[0]);

    CHECK (session.handleLine (R"({"jsonrpc":"2.0","method":"notifications/initialized"})").isVoid());
    CHECK (prop (session.handleLine (R"({"jsonrpc":"2.0","id":"p","method":"ping"})"), "id").toString() == "p");

    reply = session.handleLine (R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})");
    const auto* tools = prop (prop (reply, "result"), "tools").getArray();
    REQUIRE (tools != nullptr);
    CHECK (tools->size() == (int) toolCatalog().size());
    for (const auto& tool : *tools)
        CHECK (prop (prop (tool, "inputSchema"), "type").toString() == "object");

    reply = session.handleLine (R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"rm_rf"}})");
    CHECK ((int) prop (prop (reply, "error"), "code") == rpc::invalidParams);

    next = {};   // app not reachable
    next.error = "not running";
    reply = session.handleLine (R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"get_project_summary","arguments":{}}})");
    CHECK ((bool) prop (prop (reply, "result"), "isError"));
    CHECK_THAT (prop (prop (prop (reply, "result"), "content")[0], "text").toString().toStdString(),
                ContainsSubstring ("Agent access"));

    next.reachable = true;
    next.ok = true;
    next.value = args (R"({"answer":42})");
    reply = session.handleLine (R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"set_track_mix","arguments":{"track":"x","mute":true}}})");
    const auto result = prop (reply, "result");
    CHECK_FALSE ((bool) prop (result, "isError"));
    CHECK (lastTool == "set_track_mix");
    CHECK ((bool) prop (lastArguments, "mute"));
    CHECK (juce::JSON::parse (prop (prop (result, "content")[0], "text").toString()).getProperty ("answer", 0) == juce::var (42));
    CHECK ((int) prop (prop (result, "structuredContent"), "answer") == 42);

    next.ok = false;
    next.error = "Track is frozen";
    reply = session.handleLine (R"({"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"add_midi_clip","arguments":{}}})");
    CHECK ((bool) prop (prop (reply, "result"), "isError"));

    CHECK ((int) prop (prop (session.handleLine (R"({"jsonrpc":"2.0","id":7,"method":"resources/list"})"), "error"), "code")
           == rpc::methodNotFound);
    CHECK ((int) prop (prop (session.handleLine ("{not json"), "error"), "code") == rpc::parseError);

    const auto batch = session.handleLine (R"([{"jsonrpc":"2.0","id":8,"method":"ping"},{"jsonrpc":"2.0","method":"notifications/cancelled"}])");
    REQUIRE (batch.getArray() != nullptr);
    CHECK (batch.getArray()->size() == 1);
}

TEST_CASE ("Older MCP clients get text results only", "[agent][mcp]")
{
    McpSession session ([] (const juce::String&, const juce::var&)
                        {
                            AppConnection::CallResult r;
                            r.reachable = r.ok = true;
                            r.value = args (R"({"a":1})");
                            return r;
                        });
    session.handleLine (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05"}})");
    const auto reply = session.handleLine (R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"get_project_summary"}})");
    CHECK_FALSE (prop (reply, "result").getDynamicObject()->hasProperty ("structuredContent"));
}

// ── Transport: the local socket end to end ──────────────────────────────────

#if AGENT_TESTS_POSIX
namespace
{
    struct SocketFixture
    {
        juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("dsat-" + juce::Uuid().toString().substring (0, 8));
        juce::File socketFile = folder.getChildFile ("agent.sock");
        ~SocketFixture() { folder.deleteRecursively(); }
    };
}

TEST_CASE ("The helper reaches the app over the private socket", "[agent][socket]")
{
    SocketFixture fixture;
    FakeHost host;
    std::atomic<int> changes { 0 };
    AgentServer server ([&] (const AgentServer::ClientInfo&, const juce::String& method, const juce::var& params)
                        {
                            if (method != "callTool")
                                return AgentServer::Reply { {}, rpc::methodNotFound, "no" };
                            const auto outcome = callTool (host, AccessLevel::readWrite,
                                                           params.getProperty ("name", {}).toString(),
                                                           params.getProperty ("arguments", {}));
                            return AgentServer::Reply { Json().set ("ok", outcome.ok)
                                                              .set (outcome.ok ? "value" : "error",
                                                                    outcome.ok ? outcome.value : juce::var (outcome.error)),
                                                        0, {} };
                        },
                        [&] { ++changes; },
                        AgentServer::Dispatch::connectionThread);
    server.setAccessLevel (AccessLevel::readWrite);

    // Off (no server): the helper is refused with an explanation.
    {
        AppConnection app (fixture.socketFile);
        const auto call = app.callTool ("get_project_summary", {});
        CHECK_FALSE (call.reachable);
        CHECK (call.error.isNotEmpty());
    }

    REQUIRE (server.start (fixture.socketFile).wasOk());
    REQUIRE (server.isRunning());

    // The folder is private to this user and the socket owner-only.
    struct stat folderInfo {}, socketInfo {};
    REQUIRE (::stat (fixture.folder.getFullPathName().toRawUTF8(), &folderInfo) == 0);
    CHECK ((folderInfo.st_mode & 0777) == 0700);
    REQUIRE (::stat (fixture.socketFile.getFullPathName().toRawUTF8(), &socketInfo) == 0);
    CHECK ((socketInfo.st_mode & 077) == 0);

    // A second listener on the same path is refused while the first lives.
    AgentServer second ([] (const auto&, const auto&, const auto&) { return AgentServer::Reply {}; }, {},
                        AgentServer::Dispatch::connectionThread);
    CHECK (second.start (fixture.socketFile).failed());

    AppConnection app (fixture.socketFile);
    app.setClientName ("Test\x01 client");
    REQUIRE (app.connect().wasOk());
    CHECK (prop (app.getHello(), "access").toString() == "edit");
    CHECK ((int) prop (app.getHello(), "protocol") == protocolVersion);
    const auto clients = server.getClients();
    REQUIRE (clients.size() == 1);
    CHECK (clients[0].name == "Test client");   // control characters stripped

    auto call = app.callTool ("create_midi_track", args (R"({"name":"Over the wire"})"));
    REQUIRE (call.ok);
    CHECK (host.project.getTrackById (prop (call.value, "trackId").toString()).isValid());

    call = app.callTool ("set_track_mix", args (R"({"track":"Over the wire","gainDb":99})"));
    CHECK (call.reachable);
    CHECK_FALSE (call.ok);
    CHECK (call.error.isNotEmpty());

    // Requests before hello are refused.
    {
        LocalSocket raw;
        REQUIRE (LocalSocket::connectTo (fixture.socketFile, raw).wasOk());
        REQUIRE (raw.writeLine (toJsonLine (makeRpcRequest (1, "callTool", Json().set ("name", "get_project_summary"))), 1000));
        juce::String line;
        REQUIRE (raw.readLine (line, 5000, maxResponseBytes) == LocalSocket::ReadStatus::line);
        CHECK ((int) prop (prop (juce::JSON::parse (line), "error"), "code") == rpc::notReady);

        // A wrong protocol version is refused too.
        REQUIRE (raw.writeLine (toJsonLine (makeRpcRequest (2, "hello", Json().set ("protocol", 99))), 1000));
        REQUIRE (raw.readLine (line, 5000, maxResponseBytes) == LocalSocket::ReadStatus::line);
        CHECK (prop (juce::JSON::parse (line), "error").isObject());
    }

    // Deeply nested JSON is refused before the (recursive) parser sees it.
    {
        CHECK_FALSE (jsonNestingExceeds (R"({"a":[{"b":"[[[[[[[["}]})", 3));
        CHECK (jsonNestingExceeds ("[[[[", 3));
        // JUCE also reads single-quoted strings; they must not hide nesting.
        CHECK (jsonNestingExceeds (R"({"a":['"',[[[[[)", 3));
        CHECK (jsonNestingExceeds (R"(['x']]]]]][[[[)", 3));

        LocalSocket raw;
        REQUIRE (LocalSocket::connectTo (fixture.socketFile, raw).wasOk());
        REQUIRE (raw.writeLine (juce::String::repeatedString ("[", 200000), 5000));
        juce::String line;
        REQUIRE (raw.readLine (line, 5000, maxResponseBytes) == LocalSocket::ReadStatus::line);
        CHECK ((int) prop (prop (juce::JSON::parse (line), "error"), "code") == rpc::invalidRequest);
    }

    // An oversized request closes the connection rather than being buffered.
    {
        LocalSocket raw;
        REQUIRE (LocalSocket::connectTo (fixture.socketFile, raw).wasOk());
        raw.writeLine (juce::String::repeatedString ("x", maxRequestBytes + 4096), 5000);
        juce::String line;
        auto status = raw.readLine (line, 5000, maxResponseBytes);
        if (status == LocalSocket::ReadStatus::line)   // the refusal, then the close
            status = raw.readLine (line, 5000, maxResponseBytes);
        // Unread bytes may turn the close into a reset; either way it is gone.
        INFO ("status " << (int) status << " line " << line.substring (0, 200));
        CHECK ((status == LocalSocket::ReadStatus::closed || status == LocalSocket::ReadStatus::error));
    }

    // The helper refuses an oversized request itself, keeps its connection,
    // and does not resend it.
    {
        const auto huge = juce::String::repeatedString ("x", maxRequestBytes);
        call = app.callTool ("create_midi_track", Json().set ("name", huge));
        CHECK_FALSE (call.ok);
        CHECK_THAT (call.error.toStdString(), ContainsSubstring ("larger"));
        CHECK (app.isConnected());
        CHECK (app.callTool ("get_project_summary", {}).ok);
    }

    // Turning access off closes the socket: calls now fail without retrying forever.
    server.stop();
    CHECK_FALSE (fixture.socketFile.exists());
    call = app.callTool ("get_project_summary", {});
    CHECK_FALSE (call.reachable);
    CHECK (changes.load() >= 1);

    // And on again: the helper reconnects by itself.
    REQUIRE (server.start (fixture.socketFile).wasOk());
    call = app.callTool ("get_project_summary", {});
    CHECK (call.ok);
}

TEST_CASE ("The client refuses a socket folder other users could reach", "[agent][socket]")
{
    SocketFixture fixture;
    REQUIRE (fixture.folder.createDirectory());
    ::chmod (fixture.folder.getFullPathName().toRawUTF8(), 0755);
    CHECK (checkPrivateDirectory (fixture.folder).failed());

    LocalSocket socket;
    const auto result = LocalSocket::connectTo (fixture.socketFile, socket);
    CHECK (result.failed());
    CHECK_THAT (result.getErrorMessage().toStdString(), ContainsSubstring ("other users"));

    // The server never changes the mode of an arbitrary existing folder (an
    // override could point into $HOME); it refuses instead...
    CHECK (ensurePrivateDirectory (fixture.folder).failed());
    struct stat info {};
    REQUIRE (::stat (fixture.folder.getFullPathName().toRawUTF8(), &info) == 0);
    CHECK ((info.st_mode & 0777) == 0755);

    // ...but tightens its own default-named folder, e.g. one an older build left open.
    const auto own = fixture.folder.getChildFile ("dishsoap-test");
    REQUIRE (own.createDirectory());
    ::chmod (own.getFullPathName().toRawUTF8(), 0755);
    ::chmod (fixture.folder.getFullPathName().toRawUTF8(), 0700);
    CHECK (ensurePrivateDirectory (own).wasOk());
    CHECK (checkPrivateDirectory (own).wasOk());
}

TEST_CASE ("A client that hangs up mid-request stops the work and is dropped", "[agent][socket]")
{
    // An agent's analysis can take minutes. If the agent goes away, the app
    // must not keep rendering for nobody, nor list it as connected.
    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::MessageManager::getInstance();   // before any thread posts to it
    SocketFixture fixture;
    std::atomic<bool> sawAbandoned { false };
    double handlerSeconds = 0.0;
    AgentServer server ([&] (const AgentServer::ClientInfo&, const juce::String&, const juce::var&)
                        {
                            // Long work that checks the request's flag, as the
                            // analysis render does.
                            const auto abandoned = currentRequestAbandoned();
                            REQUIRE (abandoned != nullptr);
                            const auto started = juce::Time::getMillisecondCounterHiRes();
                            while (! abandoned->load()
                                   && juce::Time::getMillisecondCounterHiRes() - started < 10000.0)
                                juce::Thread::sleep (5);
                            sawAbandoned = abandoned->load();
                            handlerSeconds = (juce::Time::getMillisecondCounterHiRes() - started) / 1000.0;
                            return AgentServer::Reply { Json(), 0, {} };
                        },
                        [] {}, AgentServer::Dispatch::messageThread);
    REQUIRE (server.start (fixture.socketFile).wasOk());
    CHECK (currentRequestAbandoned() == nullptr);   // only inside a handler

    LocalSocket raw;
    REQUIRE (LocalSocket::connectTo (fixture.socketFile, raw).wasOk());
    juce::String line;
    REQUIRE (raw.writeLine (toJsonLine (makeRpcRequest (1, "hello",
        Json().set ("protocol", protocolVersion).set ("client", "leaver"))), 1000));
    REQUIRE (raw.readLine (line, 5000, maxResponseBytes) == LocalSocket::ReadStatus::line);
    const auto until = [] (const std::function<bool()>& done, int ms)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        while (! done() && juce::Time::getMillisecondCounter() < end)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        return done();
    };
    REQUIRE (until ([&] { return server.getClients().size() == 1; }, 2000));

    REQUIRE (raw.writeLine (toJsonLine (makeRpcRequest (2, "callTool",
        Json().set ("name", "analyze_mix"))), 1000));
    CHECK_FALSE (raw.peerHasHungUp());
    std::thread leaver ([&] { juce::Thread::sleep (200); raw.close(); });
    juce::MessageManager::getInstance()->runDispatchLoopUntil (300);   // runs the handler
    leaver.join();

    CHECK (sawAbandoned.load());
    CHECK (handlerSeconds < 2.0);
    CHECK (until ([&] { return server.getClients().empty(); }, 3000));
    server.stop();
}

TEST_CASE ("A terminating signal removes the socket file", "[agent][socket]")
{
    // SIGTERM skips destructors; without the handler the file would stay
    // behind until the next start replaced it.
    SocketFixture fixture;
    const pid_t child = ::fork();
    REQUIRE (child >= 0);
    if (child == 0)
    {
        // As in the app: no test-framework handler in the way.
        ::signal (SIGTERM, SIG_DFL);
        LocalServerSocket server;
        if (server.listen (fixture.socketFile).failed())
            ::_exit (2);
        ::raise (SIGTERM);
        ::_exit (3);   // not reached
    }
    int status = 0;
    REQUIRE (::waitpid (child, &status, 0) == child);
    CHECK (WIFSIGNALED (status));
    CHECK (WTERMSIG (status) == SIGTERM);
    CHECK (fixture.folder.isDirectory());
    CHECK_FALSE (fixture.socketFile.exists());
}

TEST_CASE ("The default socket lives in a per-user folder", "[agent][socket]")
{
    const auto file = defaultSocketFile();
    CHECK (file.getFileName() == "agent.sock");
    CHECK (file.getParentDirectory().getFileName().startsWith ("dishsoap-"));
}
#endif

TEST_CASE ("set_automation validates laneId targets and handles missing parameter bridge",
           "[agent][tools][automation]")
{
    FakeHost host;
    auto& m = host.project;
    const auto track = m.tracks().getChild (0);
    const auto trackId = track[ids::id].toString();
    const auto plugin = addTestPlugin (m, track, "Fake Synth");
    const auto pluginId = plugin[ids::id].toString();

    auto setAuto = [&] (const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, "set_automation", args (json));
    };

    // Master rejects track-only laneIds.
    CHECK_FALSE (setAuto (R"({"track":"master","laneId":"pan","points":[{"beat":0,"value":0}]})").ok);
    CHECK_FALSE (setAuto (R"({"track":"master","laneId":"mute","points":[{"beat":0,"value":1}]})").ok);
    CHECK_FALSE (setAuto (R"({"track":"master","laneId":"gainDb","points":[{"beat":0,"value":0}]})").ok);
    CHECK_FALSE (setAuto (R"({"track":"master","laneId":"send_missing","points":[{"beat":0,"value":-6}]})").ok);

    // Tracks reject nonexistent send / plugin laneIds.
    CHECK_FALSE (setAuto ("{\"track\":\"" + trackId + "\",\"laneId\":\"send_missing\",\"points\":[{\"beat\":0,\"value\":-6}]}").ok);
    CHECK_FALSE (setAuto ("{\"track\":\"" + trackId + "\",\"laneId\":\"pl_missing_0\",\"points\":[{\"beat\":0,\"value\":0.5}]}").ok);

    // displayValue without a parameter bridge fails cleanly instead of dereferencing null.
    host.parameters.reset();
    const auto noBridge = setAuto ("{\"track\":\"" + trackId + "\",\"laneId\":\"pl_" + pluginId
                                   + "_0\",\"points\":[{\"beat\":0,\"displayValue\":\"50 %\"}]}");
    CHECK_FALSE (noBridge.ok);
}

TEST_CASE ("edit_midi_notes quantization keeps notes strictly inside the clip window",
           "[agent][tools][clips]")
{
    FakeHost host;
    auto& m = host.project;
    m.undo.beginNewTransaction();
    m.addMidiTrack ("Lead");
    m.undo.clearUndoHistory();
    auto call = [&] (const char* tool, const juce::String& json)
    {
        return callTool (host, AccessLevel::readWrite, tool, args (json));
    };

    const auto clip = call ("add_midi_clip", R"({"track":"Lead","startBeat":0,"lengthBeats":4,
        "notes":[{"pitch":60,"startBeat":3.92,"lengthBeats":0.08,"velocity":100}]})");
    REQUIRE (clip.ok);
    const auto clipId = prop (clip.value, "clipId").toString();

    const auto quantized = call ("edit_midi_notes",
        "{\"clipId\":\"" + clipId + "\",\"quantizeBeats\":0.25}");
    REQUIRE (quantized.ok);

    const auto details = callTool (host, AccessLevel::readOnly, "get_track_details",
                                   args (R"({"track":"Lead"})"));
    REQUIRE (details.ok);
    const auto notes = prop (prop (details.value, "clips")[0], "notes");
    REQUIRE (notes.getArray() != nullptr);
    REQUIRE (notes.getArray()->size() == 1);
    CHECK_THAT ((double) prop (notes[0], "startBeat"), WithinAbs (3.75, 1.0e-6));
}

TEST_CASE ("list_installed_plugins and add_plugin expose bundled descriptions, tips, programs and drum noteMap",
           "[agent][tools][plugins]")
{
    FakeHost host;
    host.installed = {
        { "Electric Garden",     "Dish Soap", "VST3", "Instrument|Synth", "1.0", "VST3-EG",   true, false, false },
        { "Dish Soap DrumSynth", "Dish Soap", "VST3", "Instrument|Drum",  "1.0", "VST3-DS",   true, false, false },
        { "Dish Soap Guitar",    "Dish Soap", "VST3", "Instrument|Synth", "1.0", "VST3-GTR",  true, false, false },
        { "Third Party Synth",   "Acme",      "VST3", "Instrument|Synth", "1.0", "VST3-ACME", true, false, false },
    };

    // Querying by capability word ("piano") finds Electric Garden via its bundled description!
    const auto pianoSearch = callTool (host, AccessLevel::readOnly, "list_installed_plugins",
                                       args (R"({"query":"piano"})"));
    REQUIRE (pianoSearch.ok);
    REQUIRE ((int) prop (pianoSearch.value, "matched") == 1);
    const auto egEntry = prop (pianoSearch.value, "plugins")[0];
    CHECK (prop (egEntry, "name").toString() == "Electric Garden");
    CHECK (prop (egEntry, "description").toString().containsIgnoreCase ("electric piano"));
    CHECK (prop (egEntry, "tip").toString().isNotEmpty());

    // DrumSynth is flagged with hasNoteMap in list_installed_plugins.
    const auto drumSearch = callTool (host, AccessLevel::readOnly, "list_installed_plugins",
                                      args (R"({"query":"808"})"));
    REQUIRE (drumSearch.ok);
    REQUIRE ((int) prop (drumSearch.value, "matched") == 1);
    CHECK ((bool) prop (prop (drumSearch.value, "plugins")[0], "hasNoteMap"));

    // add_plugin returns inline description, tip, factory programs, and noteMap for drums.
    auto& m = host.project;
    m.undo.beginNewTransaction();
    m.addMidiTrack ("Drums");
    m.undo.clearUndoHistory();
    const auto added = callTool (host, AccessLevel::readWrite, "add_plugin",
                                 args (R"({"track":"Drums","plugin":"Dish Soap DrumSynth"})"));
    REQUIRE (added.ok);
    CHECK (prop (added.value, "description").toString().containsIgnoreCase ("808/909"));
    CHECK (prop (added.value, "tip").toString().isNotEmpty());
    CHECK ((int) prop (prop (added.value, "programs"), "count") == 3);
    CHECK (prop (prop (added.value, "noteMap"), "36").toString() == "Kick");
    CHECK (prop (prop (added.value, "noteMap"), "38").toString() == "Snare");
}

TEST_CASE ("analyseMix reports stereo correlation, width, L/R balance, low-end correlation and crest factor",
           "[agent][analysis][stereo]")
{
    constexpr double sr = 48000.0;
    constexpr int len = 48000;

    // 1. Out-of-phase 100 Hz bass tone -> negative correlation, negative lowEndCorrelation, width ~ 1, warning note.
    juce::AudioBuffer<float> anti (2, len);
    for (int i = 0; i < len; ++i)
    {
        const float s = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 100.0f * (float) i / (float) sr);
        anti.setSample (0, i, s);
        anti.setSample (1, i, -s);
    }
    const auto antiRes = analyseMix (anti, sr);
    CHECK (antiRes.stereoValid);
    CHECK (antiRes.stereoCorrelation < -0.95);
    CHECK (antiRes.lowEndCorrelation < -0.95);
    CHECK (antiRes.stereoWidth > 0.95);
    const auto antiJson = analysisToJson (antiRes, 0.0, 1.0, sr);
    CHECK ((double) prop (prop (antiJson, "stereo"), "correlation") < -0.9);
    bool hasPhaseWarning = false;
    if (const auto* notes = prop (antiJson, "notes").getArray())
        for (const auto& n : *notes)
            if (n.toString().containsIgnoreCase ("phase correlation"))
                hasPhaseWarning = true;
    CHECK (hasPhaseWarning);

    // 2. Left-heavy stereo signal (+6 dB louder left -> balanceDb ~ -6 dB).
    juce::AudioBuffer<float> leftHeavy (2, len);
    for (int i = 0; i < len; ++i)
    {
        const float s = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / (float) sr);
        leftHeavy.setSample (0, i, s);
        leftHeavy.setSample (1, i, s * 0.5f);
    }
    const auto balRes = analyseMix (leftHeavy, sr);
    CHECK (balRes.stereoValid);
    CHECK_THAT (balRes.balanceDb, WithinAbs (-6.02, 0.2));
    CHECK_THAT (antiRes.crestFactorDb, WithinAbs (3.01, 0.15));
    CHECK_THAT (balRes.crestFactorDb, WithinAbs (5.05, 0.15));
}
