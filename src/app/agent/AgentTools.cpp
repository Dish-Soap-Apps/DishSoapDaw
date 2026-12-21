#include "AgentTools.h"
#include "AgentAnalysis.h"
#include "AgentToolCatalog.h"
#include "AgentToolSupport.h"
#include "BundledPluginGuide.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dishsoap::agent::tools
{
    using juce::ValueTree;

    void fail (const juce::String& message) { throw ToolError (message); }

    // ── Args ───────────────────────────────────────────────────────────────
    Args::Args (const juce::var& value, std::initializer_list<const char*> allowed,
                juce::String prefix)
        : path (std::move (prefix))
    {
        if (value.isVoid() || value.isUndefined())
            return;
        object = value.getDynamicObject();
        if (object == nullptr)
            fail ((path.isEmpty() ? juce::String ("Arguments") : path.dropLastCharacters (1))
                  + " must be a JSON object.");
        for (const auto& property : object->getProperties())
        {
            const auto key = property.name.toString();
            if (std::none_of (allowed.begin(), allowed.end(),
                              [&key] (const char* name) { return key == name; }))
            {
                juce::StringArray names;
                for (auto* name : allowed) names.add (name);
                fail ("Unknown argument '" + path + key + "'. Allowed: "
                      + (names.isEmpty() ? juce::String ("none") : names.joinIntoString (", ")) + ".");
            }
        }
    }

    bool Args::has (const char* key) const
    {
        return object != nullptr && object->hasProperty (key)
            && ! object->getProperty (key).isVoid();
    }

    juce::var Args::raw (const char* key) const
    {
        return object != nullptr ? object->getProperty (key) : juce::var();
    }

    juce::String Args::string (const char* key, std::optional<juce::String> fallback) const
    {
        if (! has (key))
        {
            if (fallback) return *fallback;
            fail ("Missing required argument '" + path + key + "'.");
        }
        const auto v = raw (key);
        if (! v.isString())
            fail ("'" + path + key + "' must be a string.");
        return v.toString();
    }

    double Args::number (const char* key, double minimum, double maximum,
                         std::optional<double> fallback) const
    {
        if (! has (key))
        {
            if (fallback) return *fallback;
            fail ("Missing required argument '" + path + key + "'.");
        }
        return checkedNumber (raw (key), path + key, minimum, maximum);
    }

    int Args::integer (const char* key, int minimum, int maximum, std::optional<int> fallback) const
    {
        if (! has (key))
        {
            if (fallback) return *fallback;
            fail ("Missing required argument '" + path + key + "'.");
        }
        return checkedInteger (raw (key), path + key, minimum, maximum);
    }

    bool Args::boolean (const char* key, std::optional<bool> fallback) const
    {
        if (! has (key))
        {
            if (fallback) return *fallback;
            fail ("Missing required argument '" + path + key + "'.");
        }
        const auto v = raw (key);
        if (! v.isBool())
            fail ("'" + path + key + "' must be true or false.");
        return (bool) v;
    }

    juce::String Args::choice (const char* key, std::initializer_list<const char*> choices,
                               std::optional<juce::String> fallback) const
    {
        const auto value = string (key, fallback);
        juce::StringArray allowed;
        for (auto* c : choices)
        {
            if (value == c) return value;
            allowed.add (juce::String ("\"") + c + "\"");
        }
        fail ("'" + path + key + "' must be one of " + allowed.joinIntoString (", ") + ".");
    }

    juce::Array<juce::var> Args::array (const char* key, int maxItems) const
    {
        if (! has (key))
            return {};
        const auto* list = raw (key).getArray();
        if (list == nullptr)
            fail ("'" + path + key + "' must be an array.");
        if (list->size() > maxItems)
            fail ("'" + path + key + "' may hold at most " + juce::String (maxItems) + " items.");
        return *list;
    }

    double Args::checkedNumber (const juce::var& v, const juce::String& key,
                                double minimum, double maximum)
    {
        if (! (v.isInt() || v.isInt64() || v.isDouble()))
            fail ("'" + key + "' must be a number.");
        const double x = (double) v;
        if (! std::isfinite (x) || x < minimum || x > maximum)
            fail ("'" + key + "' must be between " + juce::String (minimum)
                  + " and " + juce::String (maximum) + ".");
        return x;
    }

    int Args::checkedInteger (const juce::var& v, const juce::String& key, int minimum, int maximum)
    {
        const double x = checkedNumber (v, key, minimum, maximum);
        if (x - std::floor (x) > 0.0)
            fail ("'" + key + "' must be a whole number.");
        return (int) x;
    }

    // ── EditStep ───────────────────────────────────────────────────────────
    EditStep::EditStep (Context& c, const juce::String& action)
        : model (c.model)
    {
        scope.emplace (model, "Agent: " + action);
    }

    EditStep::~EditStep()
    {
        // Undo only what this step recorded (nothing at all leaves the
        // previous step alone), and put back the redo history it displaced.
        if (! keep && model.undo.getNumActionsInCurrentTransaction() > 0)
            model.undo.undoCurrentTransactionOnly();
        scope.reset();
    }

    bool EditStep::finish (bool changed)
    {
        keep = changed;
        return changed;
    }

    // ── Lookups ────────────────────────────────────────────────────────────
    ValueTree resolveTrack (ProjectModel& model, const juce::String& reference)
    {
        const auto wanted = reference.trim();
        if (wanted.isEmpty())
            fail ("'track' must not be empty.");
        if (auto byId = model.getTrackById (wanted); byId.isValid())
            return byId;

        juce::Array<ValueTree> matches;
        for (auto track : model.tracks())
            if (track[ids::name].toString().trim().equalsIgnoreCase (wanted))
                matches.add (track);
        if (matches.size() == 1)
            return matches.getFirst();
        if (matches.isEmpty())
            fail ("No track has the id or name '" + wanted
                  + "'. Call get_project_summary for track ids.");
        juce::StringArray candidates;
        for (const auto& track : matches)
            candidates.add (track[ids::id].toString());
        fail ("Several tracks are named '" + wanted + "'; pass one of these ids instead: "
              + candidates.joinIntoString (", ") + ".");
    }

    ValueTree resolveTrackOrMaster (ProjectModel& model, const juce::String& reference, bool& isMaster)
    {
        const auto wanted = reference.trim();
        isMaster = wanted.equalsIgnoreCase ("master") && ! model.getTrackById (wanted).isValid();
        return isMaster ? model.master() : resolveTrack (model, wanted);
    }

    int trackIndex (ProjectModel& model, const ValueTree& track)
    {
        return model.tracks().indexOf (track);
    }

    ValueTree resolveClip (ProjectModel& model, const juce::String& clipId, ValueTree& track)
    {
        const auto wanted = clipId.trim();
        if (wanted.isEmpty())
            fail ("'clipId' must not be empty.");
        for (auto t : model.tracks())
            for (auto clip : t.getChildWithName (ids::Clips))
                if (clip[ids::id].toString() == wanted)
                {
                    track = t;
                    return clip;
                }
        fail ("No clip on the timeline has the id '" + wanted
              + "'. Clip ids are listed by get_track_details.");
    }

    juce::String nativeModuleId (ProjectModel::NativeModule module)
    {
        return module == ProjectModel::NativeModule::eq ? "master:eq"
             : module == ProjectModel::NativeModule::compressor ? "master:compressor"
                                                                : "master:limiter";
    }

    juce::String nativeModuleName (ProjectModel::NativeModule module)
    {
        return module == ProjectModel::NativeModule::eq ? "Master EQ"
             : module == ProjectModel::NativeModule::compressor ? "Master compressor"
                                                                : "Master limiter";
    }

    ValueTree resolvePlugin (ProjectModel& model, const juce::String& pluginId,
                             std::optional<ProjectModel::NativeModule>& nativeModule)
    {
        const auto wanted = pluginId.trim();
        nativeModule.reset();
        for (auto module : { ProjectModel::NativeModule::eq, ProjectModel::NativeModule::compressor,
                             ProjectModel::NativeModule::limiter })
            if (wanted == nativeModuleId (module))
            {
                auto node = ProjectModel::getNativeModule (model.master(), module);
                if (! node.isValid())
                    fail ("This project's master strip has no " + nativeModuleName (module) + ".");
                nativeModule = module;
                return node;
            }
        auto node = model.getPluginNodeById (wanted);
        if (! node.isValid())
            fail ("No plug-in has the id '" + wanted
                  + "'. Plug-in ids are listed by get_project_summary and get_track_details.");
        return node;
    }

    PluginIdentity identityOf (const ValueTree& pluginNode)
    {
        PluginIdentity identity;
        if (auto xml = juce::parseXML (pluginNode[ids::desc].toString()))
        {
            identity.plugin       = xml->getStringAttribute ("name");
            identity.manufacturer = xml->getStringAttribute ("manufacturer");
            identity.format       = xml->getStringAttribute ("format");
            identity.category     = xml->getStringAttribute ("category");
            identity.instrument   = xml->getBoolAttribute ("isInstrument");
        }
        return identity;
    }

    InstalledPlugin findInstalledPlugin (AgentHost& host, const juce::String& reference)
    {
        const auto wanted = reference.trim();
        const auto installed = host.installedPlugins();
        for (const auto& p : installed)
            if (p.identifier == wanted)
                return p;

        std::vector<InstalledPlugin> enabled, disabled;
        for (const auto& p : installed)
            if (p.name.trim().equalsIgnoreCase (wanted))
                (p.disabled ? disabled : enabled).push_back (p);
        if (enabled.size() == 1)
            return enabled.front();
        if (enabled.size() > 1)
        {
            juce::StringArray identifiers;
            for (const auto& p : enabled)
                identifiers.add (p.identifier);
            fail ("Several installed plug-ins are named '" + wanted
                  + "'; pass one of these identifiers instead: "
                  + identifiers.joinIntoString (", ") + ".");
        }
        if (! disabled.empty())
            return disabled.front();
        fail ("No installed plug-in has the identifier or name '" + wanted
              + "'. Call list_installed_plugins.");
    }

    juce::String positionText (ProjectModel& model, double quarter)
    {
        const auto bb = model.timeSignatureMap().toBarBeatAtQuarter (quarter);
        return juce::String (bb.bar) + "." + juce::String (bb.beat) + "."
             + juce::String (bb.tick).paddedLeft ('0', 3);
    }

    double projectEndSeconds (ProjectModel& model)
    {
        double end = 0.0;
        for (const auto track : model.tracks())
            for (const auto clip : track.getChildWithName (ids::Clips))
                end = std::max (end, model.clipStartSeconds (clip) + model.clipLengthSeconds (clip));
        return end;
    }

    juce::String pitchClassName (int pitchClass)
    {
        static const char* names[] { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        return names[((pitchClass % 12) + 12) % 12];
    }

    int parsePitchClass (const juce::String& text)
    {
        const auto t = text.trim();
        if (t.isEmpty() || t.length() > 2)
            return -1;
        static const int naturals[] { 9, 11, 0, 2, 4, 5, 7 };   // A..G
        const auto letter = juce::CharacterFunctions::toUpperCase (t[0]);
        if (letter < 'A' || letter > 'G')
            return -1;
        int pc = naturals[letter - 'A'];
        if (t.length() == 2)
        {
            if (t[1] == '#') ++pc;
            else if (t[1] == 'b') --pc;
            else return -1;
        }
        return (pc + 12) % 12;
    }

    double beatOfBar (ProjectModel& model, int bar)
    {
        const auto meters = model.timeSignatureMap();
        double quarter = 0.0;
        for (int b = 1; b < bar; ++b)
            quarter += meters.quartersPerBarAt (quarter);
        return quarter;
    }

    // ── Descriptions ───────────────────────────────────────────────────────
    juce::var describeParameter (const ParameterInfo& p, bool withRange)
    {
        auto json = Json()
            .set ("index", p.index)
            .set ("name", p.name)
            .set ("value", rounded (p.value, 4))
            .set ("text", p.text);
        if (p.label.isNotEmpty()) json.set ("unit", p.label);
        if (p.discrete || p.numSteps > 0) json.set ("steps", p.numSteps);
        if (withRange)
        {
            if (p.minText.isNotEmpty()) json.set ("minText", p.minText);
            if (p.maxText.isNotEmpty()) json.set ("maxText", p.maxText);
            if (p.defaultText.isNotEmpty()) json.set ("defaultText", p.defaultText);
            json.set ("defaultValue", rounded (p.defaultValue, 4));
            if (! p.valueStrings.isEmpty())
            {
                juce::Array<juce::var> choices;
                for (const auto& s : p.valueStrings) choices.add (s);
                json.set ("choices", choices);
            }
        }
        return json;
    }

    bool isMidiCcProxy (const ParameterInfo& p)
    {
        if (! p.name.startsWith ("MIDI CC "))
            return false;
        const auto rest = p.name.substring (8);
        const auto bar = rest.indexOfChar ('|');
        return bar > 0 && rest.substring (0, bar).containsOnly ("0123456789")
            && rest.substring (bar + 1).containsOnly ("0123456789")
            && rest.substring (bar + 1).isNotEmpty();
    }

    std::vector<ParameterInfo> visibleParameters (const std::vector<ParameterInfo>& all,
                                                  const juce::String& query, int& hiddenProxies)
    {
        hiddenProxies = 0;
        std::vector<ParameterInfo> visible;
        for (const auto& p : all)
        {
            if (isMidiCcProxy (p)) { ++hiddenProxies; continue; }
            if (query.isEmpty() || p.name.containsIgnoreCase (query))
                visible.push_back (p);
        }
        return visible;
    }

    namespace
    {
        void addParameterList (Context& c, Json& json, const juce::String& id, int maxParameters,
                               const juce::String& query)
        {
            const auto parameters = c.parameters != nullptr ? c.parameters->getParameters (id)
                                                            : std::nullopt;
            json.set ("loaded", parameters.has_value());
            if (! parameters)
                return;
            int proxies = 0;
            const auto controls = visibleParameters (*parameters, {}, proxies);
            const auto matching = query.isEmpty() ? controls
                                                  : visibleParameters (*parameters, query, proxies);
            json.set ("parameterCount", (int) controls.size());
            if (proxies > 0)
                json.set ("hiddenMidiCcParameters", proxies);
            if (query.isNotEmpty())
                json.set ("matchingParameters", (int) matching.size());
            juce::Array<juce::var> list;
            for (const auto& p : matching)
            {
                if (list.size() >= maxParameters) break;
                list.add (describeParameter (p));
            }
            json.set ("parameters", list);
            if ((int) matching.size() > maxParameters)
                json.set ("parametersTruncated", true);
        }

        juce::var describePlugin (Context& c, const ValueTree& node, int maxParameters,
                                  const juce::String& query)
        {
            const auto identity = identityOf (node);
            const auto id = node[ids::id].toString();
            auto json = Json()
                .set ("id", id)
                .set ("name", node[ids::name].toString())
                .set ("slot", node[ids::slot].toString())
                .set ("enabled", (bool) node.getProperty (ids::enabled, true))
                .set ("plugin", identity.plugin)
                .set ("manufacturer", identity.manufacturer)
                .set ("format", identity.format);
            if (const auto sidechain = ProjectModel::getPluginSidechain (node); sidechain.isNotEmpty())
                json.set ("sidechainTrackId", sidechain);
            addParameterList (c, json, id, maxParameters, query);
            return json;
        }
    }

    juce::var describePlugins (Context& c, const ValueTree& owner, int maxParameters,
                               const juce::String& query)
    {
        // In signal order, the order the engine runs them in: MIDI effects,
        // then the instrument, then audio effects (the chain stores them in
        // the order they were added, so an arpeggiator added after its synth
        // was listed after it).
        juce::Array<juce::var> list;
        for (const juce::String slot : { pluginslot::midifx, pluginslot::instrument, pluginslot::audiofx })
            for (const auto node : ProjectModel::getPlugins (owner))
                if (node.hasType (ids::Plugin) && node[ids::slot].toString() == slot)
                    list.add (describePlugin (c, node, maxParameters, query));
        for (const auto node : ProjectModel::getPlugins (owner))   // anything without a known slot
            if (node.hasType (ids::Plugin)
                && ! juce::StringArray { pluginslot::midifx, pluginslot::instrument, pluginslot::audiofx }
                         .contains (node[ids::slot].toString()))
                list.add (describePlugin (c, node, maxParameters, query));
        return list;
    }

    juce::var describeNativeStrip (Context& c, int maxParameters, const juce::String& query)
    {
        juce::Array<juce::var> modules;
        const auto master = c.model.master();
        for (auto module : { ProjectModel::NativeModule::eq, ProjectModel::NativeModule::compressor,
                             ProjectModel::NativeModule::limiter })
        {
            if (! ProjectModel::getNativeModule (master, module).isValid())
                continue;
            const auto id = nativeModuleId (module);
            auto json = Json()
                .set ("id", id)
                .set ("name", nativeModuleName (module))
                .set ("enabled", ProjectModel::getNativeModuleEnabled (master, module));
            if (maxParameters > 0)
                addParameterList (c, json, id, maxParameters, query);
            modules.add (json);
        }
        return modules;
    }

    std::vector<NoteView> clipNotes (const ValueTree& clip, const ValueTree& source)
    {
        const double offset = (double) clip.getProperty (ids::contentOffset, 0.0);
        const double loop = (double) clip.getProperty (ids::loopLength, 0.0);
        const double window = loop > 0.0 ? loop : (double) clip.getProperty (ids::length, 0.0);
        std::vector<NoteView> notes;
        for (const auto note : ProjectModel::getNotes (source))
        {
            if (! note.hasType (ids::Note)) continue;
            const double start = (double) note.getProperty (ids::start, 0.0) - offset;
            if (start < -1.0e-9 || start >= window - 1.0e-9) continue;
            notes.push_back ({ (int) note.getProperty (ids::note, 60),
                               std::max (0.0, start),
                               (double) note.getProperty (ids::length, 0.0),
                               juce::jlimit (1, 127, (int) std::lround (
                                   127.0 * (double) note.getProperty (ids::velocity, 0.8))) });
        }
        std::sort (notes.begin(), notes.end(), [] (const NoteView& a, const NoteView& b)
                   {
                       if (a.startBeat < b.startBeat) return true;
                       if (b.startBeat < a.startBeat) return false;
                       return a.pitch < b.pitch;
                   });
        return notes;
    }

    juce::var describeClip (Context& c, const ValueTree& clip, bool includeNotes, int maxNotes)
    {
        auto& m = c.model;
        const auto source = m.getSourceById (clip[ids::contentRef].toString());
        const auto type = source[ids::type].toString();
        const double startBeat = (double) clip.getProperty (ids::start, 0.0);
        auto json = Json()
            .set ("id", clip[ids::id].toString())
            .set ("name", clip[ids::name].toString())
            .set ("type", type)
            .set ("startBeat", rounded (startBeat, 6))
            .set ("lengthBeats", rounded ((double) clip.getProperty (ids::length, 0.0), 6))
            .set ("position", positionText (m, startBeat))
            .set ("startSeconds", rounded (m.clipStartSeconds (clip), 4))
            .set ("lengthSeconds", rounded (m.clipLengthSeconds (clip), 4))
            .set ("muted", ProjectModel::getClipMuted (clip))
            .set ("gainDb", rounded (ProjectModel::getClipGainDb (clip), 1));
        if (const double loop = (double) clip.getProperty (ids::loopLength, 0.0); loop > 0.0)
            json.set ("loopLengthBeats", rounded (loop, 6));

        // Clips that share their content with another clip change together.
        int sharing = 0;
        const auto ref = clip[ids::contentRef].toString();
        for (const auto track : m.tracks())
            for (const auto other : track.getChildWithName (ids::Clips))
                if (other != clip && other[ids::contentRef].toString() == ref)
                    ++sharing;
        if (sharing > 0)
        {
            json.set ("linkedClips", sharing);
            json.set ("linkGroup", ref);   // the same on every clip that shares these notes or audio
        }

        if (type == "audio")
        {
            json.set ("file", juce::File (source[ids::file].toString()).getFileName());
            json.set ("followTempo", ProjectModel::getClipFollowTempo (clip));
        }
        else if (type == "midi")
        {
            const auto notes = clipNotes (clip, source);
            json.set ("noteCount", (int) notes.size());
            if (includeNotes)
            {
                juce::Array<juce::var> list;
                for (const auto& n : notes)
                {
                    if (list.size() >= maxNotes) break;
                    list.add (Json()
                        .set ("pitch", n.pitch)
                        .set ("startBeat", rounded (n.startBeat, 6))
                        .set ("lengthBeats", rounded (n.lengthBeats, 6))
                        .set ("velocity", n.velocity));
                }
                json.set ("notes", list);
                if ((int) notes.size() > maxNotes)
                    json.set ("notesTruncated", true);
            }
        }
        return json;
    }

    juce::Array<ValueTree> clipsInTimelineOrder (ProjectModel&, const ValueTree& track)
    {
        juce::Array<ValueTree> clips;
        for (auto clip : track.getChildWithName (ids::Clips))
            clips.add (clip);
        std::stable_sort (clips.begin(), clips.end(), [] (const ValueTree& a, const ValueTree& b)
                          {
                              return (double) a.getProperty (ids::start, 0.0)
                                   < (double) b.getProperty (ids::start, 0.0);
                          });
        return clips;
    }

    juce::var describeTimeline (ProjectModel& m)
    {
        juce::Array<juce::var> tempo;
        for (const auto& p : m.tempoMap().points)
            tempo.add (Json()
                .set ("beat", rounded (p.quarter, 4))
                .set ("bpm", rounded (p.bpm, 3))
                .set ("rampToNext", p.linearToNext));

        const auto meters = m.timeSignatureMap();
        juce::Array<juce::var> signatures;
        for (const auto& p : meters.points)
            signatures.add (Json()
                .set ("beat", rounded (p.quarter, 4))
                .set ("bar", meters.toBarBeatAtQuarter (p.quarter).bar)
                .set ("numerator", p.signature.num)
                .set ("denominator", p.signature.den));

        juce::Array<juce::var> keys;
        for (const auto& p : m.keySignatureMap().points)
        {
            const int mode = p.signature.mode;
            keys.add (Json()
                .set ("beat", rounded (p.quarter, 4))
                .set ("root", pitchClassName (p.signature.root))
                .set ("mode", mode == 0 ? juce::String ("none") : mode == 1 ? juce::String ("major")
                            : mode == 2 ? juce::String ("minor") : "mode " + juce::String (mode)));
        }

        // Not m.markers(): that creates the node on demand, and a read
        // must never mark the project as changed.
        juce::Array<juce::var> markers;
        for (const auto marker : m.state.getChildWithName (ids::Markers))
        {
            if (! marker.hasType (ids::Marker)) continue;
            const double beat = (double) marker.getProperty (ids::time, 0.0);
            auto json = Json()
                .set ("id", marker[ids::id].toString())
                .set ("name", marker[ids::name].toString())
                .set ("startBeat", rounded (beat, 4))
                .set ("position", positionText (m, beat))
                .set ("startSeconds", rounded (m.markerTimeSeconds (marker), 3));
            if (ProjectModel::isSection (marker))
                json.set ("lengthBeats", rounded ((double) marker.getProperty (ids::length, 0.0), 4));
            markers.add (json);
        }

        return Json()
            .set ("tempo", tempo)
            .set ("timeSignatures", signatures)
            .set ("keySignatures", keys)
            .set ("markers", markers);
    }

    juce::var describeTransport (Context& c)
    {
        auto& m = c.model;
        const auto t = c.host.transport();
        const double quarter = m.secondsToBeats (t.playheadSeconds);
        auto json = Json()
            .set ("playing", t.playing)
            .set ("recording", t.recording)
            .set ("playheadSeconds", rounded (t.playheadSeconds, 3))
            .set ("playheadBeat", rounded (quarter, 3))
            .set ("position", positionText (m, quarter))
            .set ("bpmAtPlayhead", rounded (m.getBpmAtSeconds (t.playheadSeconds), 2))
            .set ("loop", Json()
                .set ("on", t.loopOn)
                .set ("startSeconds", rounded (t.loopStartSeconds, 3))
                .set ("endSeconds", rounded (t.loopEndSeconds, 3))
                .set ("startBeat", rounded (m.secondsToBeats (t.loopStartSeconds), 3))
                .set ("endBeat", rounded (m.secondsToBeats (t.loopEndSeconds), 3)))
            .set ("metronome", t.metronome)
            .set ("sampleRate", t.sampleRate);
        if (t.busy.isNotEmpty())
            json.set ("busy", t.busy);
        return json;
    }

    // ── Read tools ─────────────────────────────────────────────────────────
    namespace
    {
        juce::var describeRouting (ProjectModel& m, const ValueTree& track)
        {
            const auto output = ProjectModel::getTrackOutput (track);
            auto json = Json().set ("output", output.isEmpty() ? juce::String ("master") : output);
            if (output.isNotEmpty())
                json.set ("outputName", m.getTrackById (output)[ids::name].toString());

            juce::Array<juce::var> sends;
            for (const auto send : ProjectModel::getSends (track))
            {
                const auto dest = send[ids::dest].toString();
                sends.add (Json()
                    .set ("destTrackId", dest)
                    .set ("destName", m.getTrackById (dest)[ids::name].toString())
                    .set ("levelDb", rounded ((double) send.getProperty (ids::level, -6.0), 1))
                    .set ("on", (bool) send.getProperty (ids::on, true))
                    .set ("preFader", send[ids::prePost].toString() == "pre")
                    .set ("pan", rounded ((double) send.getProperty (ids::pan, 0.0), 2)));
            }
            json.set ("sends", sends);
            return json;
        }

        // Lanes by what they control; get_automation lists their points.
        juce::var describeLanes (Context& c, const ValueTree& owner)
        {
            juce::Array<juce::var> lanes;
            for (const auto lane : owner.getChildWithName (ids::Automation))
                if (lane.hasType (ids::Lane))
                    lanes.add (describeLane (c, owner, lane, false));
            return lanes;
        }

        struct TrackDetail
        {
            bool full = false;
            bool includeClips = true;
            int maxClips = 64;
            int maxParameters = 16;
            bool includeNotes = false;
            int maxNotes = 0;
            juce::String parameterQuery;
        };

        juce::var describeTrack (Context& c, const ValueTree& track, const TrackDetail& detail)
        {
            auto& m = c.model;
            const auto kind = track[ids::kind].toString();
            auto json = Json()
                .set ("id", track[ids::id].toString())
                .set ("index", trackIndex (m, track))
                .set ("name", track[ids::name].toString())
                .set ("kind", kind)
                .set ("gainDb", rounded (ProjectModel::getTrackGainDb (track), 1))
                .set ("pan", rounded (ProjectModel::getTrackPan (track), 2))
                .set ("mute", ProjectModel::getTrackMute (track))
                .set ("solo", ProjectModel::getTrackSolo (track))
                .set ("routing", describeRouting (m, track));
            if (ProjectModel::isTrackFrozen (track)) json.set ("frozen", true);
            if (ProjectModel::getTrackArmed (track)) json.set ("armed", true);
            if (const auto folder = ProjectModel::getTrackFolder (track); folder.isNotEmpty())
                json.set ("folderTrackId", folder);
            if (const auto vca = ProjectModel::getTrackVca (track); vca.isNotEmpty())
                json.set ("vcaTrackId", vca);
            if (const auto pluginRef = ProjectModel::getTrackPluginRef (track); pluginRef.isNotEmpty())
                json.set ("instrumentOutput", Json()
                    .set ("pluginId", pluginRef)
                    .set ("bus", ProjectModel::getTrackPluginBus (track)));

            if (detail.full)
            {
                json.set ("soloSafe", ProjectModel::getTrackSoloSafe (track));
                json.set ("automationMode", ProjectModel::autoModeName (ProjectModel::getTrackAutoMode (track)));
                const auto panMode = ProjectModel::getTrackPanMode (track);
                json.set ("panMode", panMode == ProjectModel::TrackPanMode::stereo ? "stereo"
                                   : panMode == ProjectModel::TrackPanMode::dual ? "dual" : "balance");
                json.set ("inputStage", Json()
                    .set ("trimDb", rounded (ProjectModel::getTrackTrimDb (track), 1))
                    .set ("polarityInverted", ProjectModel::getTrackPolarity (track))
                    .set ("highPassHz", rounded (ProjectModel::getTrackHighPassHz (track), 0)));
                if (kind == "midi")
                {
                    const auto mode = ProjectModel::getEditorMode (track);
                    json.set ("editorMode", mode);
                    // The drum lanes this track shows: which note plays which sound.
                    if (mode == "drum")
                    {
                        juce::Array<juce::var> pads;
                        for (const auto pad : ProjectModel::getDrumMap (track))
                            pads.add (Json()
                                .set ("note", (int) pad.getProperty (ids::note, 36))
                                .set ("name", pad[ids::name].toString()));
                        json.set ("drumPads", pads);
                    }
                }
                json.set ("automationLanes", describeLanes (c, track));
            }

            const auto clips = clipsInTimelineOrder (m, track);
            json.set ("clipCount", clips.size());
            if (detail.includeClips)
            {
                juce::Array<juce::var> clipList;
                for (const auto& clip : clips)
                {
                    if (clipList.size() >= detail.maxClips) break;
                    clipList.add (describeClip (c, clip, detail.includeNotes, detail.maxNotes));
                }
                json.set ("clips", clipList);
                if (clips.size() > detail.maxClips)
                    json.set ("clipsTruncated", true);
            }

            json.set ("plugins", describePlugins (c, track, detail.maxParameters, detail.parameterQuery));
            return json;
        }

        juce::var describeMaster (Context& c, int maxParameters, const juce::String& query, bool full)
        {
            auto& m = c.model;
            const auto master = m.master();
            auto json = Json()
                .set ("id", "master")
                .set ("name", "Master")
                .set ("kind", "master")
                .set ("gainDb", rounded (m.getMasterGainDb(), 1))
                .set ("faderAfterInserts", true)
                .set ("nativeStrip", describeNativeStrip (c, full ? maxParameters : 0, query))
                .set ("plugins", describePlugins (c, master, maxParameters, query));
            if (full)
            {
                json.set ("automationMode", ProjectModel::autoModeName (m.getMasterAutoMode()));
                json.set ("automationLanes", describeLanes (c, master));
            }
            return json;
        }

        juce::var getProjectSummary (Context& c, const juce::var& arguments)
        {
            const Args args (arguments, { "maxParametersPerPlugin", "maxClipsPerTrack" });
            TrackDetail detail;
            detail.maxParameters = args.integer ("maxParametersPerPlugin", 0, 256, 16);
            detail.maxClips = args.integer ("maxClipsPerTrack", 0, 1000, 64);

            auto& m = c.model;
            juce::Array<juce::var> tracks;
            for (const auto track : m.tracks())
                tracks.add (describeTrack (c, track, detail));

            const auto metadata = m.getProjectMetadata();
            const double end = projectEndSeconds (m);
            auto project = Json()
                .set ("name", c.host.projectName())
                .set ("unsavedChanges", c.host.hasUnsavedChanges())
                .set ("trackCount", m.tracks().getNumChildren())
                .set ("endSeconds", rounded (end, 3))
                .set ("endBeat", rounded (m.secondsToBeats (end), 3));
            if (metadata.title.isNotEmpty())  project.set ("title", metadata.title);
            if (metadata.artist.isNotEmpty()) project.set ("artist", metadata.artist);

            return Json()
                .set ("project", project)
                .set ("transport", describeTransport (c))
                .set ("timeline", describeTimeline (m))
                .set ("master", describeMaster (c, detail.maxParameters, {}, false))
                .set ("tracks", tracks);
        }

        juce::var getTrackDetails (Context& c, const juce::var& arguments)
        {
            const Args args (arguments, { "track", "includeClips", "includeNotes", "maxNotesPerClip",
                                          "maxParametersPerPlugin", "parameterQuery" });
            bool isMaster = false;
            const auto track = resolveTrackOrMaster (c.model, args.string ("track"), isMaster);
            TrackDetail detail;
            detail.full = true;
            detail.includeClips = args.boolean ("includeClips", true);
            detail.maxClips = 100000;
            detail.maxParameters = args.integer ("maxParametersPerPlugin", 0, 10000, 256);
            detail.parameterQuery = args.string ("parameterQuery", juce::String()).trim();
            detail.includeNotes = args.boolean ("includeNotes", true);
            detail.maxNotes = args.integer ("maxNotesPerClip", 0, 4096, 512);
            if (isMaster)
                return describeMaster (c, detail.maxParameters, detail.parameterQuery, true);
            return describeTrack (c, track, detail);
        }

        juce::var listInstalledPlugins (Context& c, const juce::var& arguments)
        {
            const Args args (arguments, { "query", "kind", "includeDisabled", "limit" });
            const auto query = args.string ("query", juce::String()).trim();
            const auto kind = args.choice ("kind", { "any", "instrument", "effect" }, juce::String ("any"));
            const bool includeDisabled = args.boolean ("includeDisabled", false);
            const int limit = args.integer ("limit", 1, 1000, 100);

            juce::Array<juce::var> list;
            int matched = 0;
            for (const auto& p : c.host.installedPlugins())
            {
                if (p.disabled && ! includeDisabled) continue;
                if (kind == "instrument" && ! p.instrument) continue;
                if (kind == "effect" && p.instrument) continue;
                const auto* guide = p.manufacturer == "Dish Soap" ? findBundledPluginGuide (p.name) : nullptr;
                if (query.isNotEmpty() && ! p.name.containsIgnoreCase (query)
                    && ! p.manufacturer.containsIgnoreCase (query)
                    && ! p.category.containsIgnoreCase (query)
                    && (guide == nullptr
                        || (! juce::String (guide->summary).containsIgnoreCase (query)
                            && (guide->tip == nullptr || ! juce::String (guide->tip).containsIgnoreCase (query)))))
                    continue;
                ++matched;
                if (list.size() >= limit) continue;
                auto json = Json()
                    .set ("name", p.name)
                    .set ("manufacturer", p.manufacturer)
                    .set ("format", p.format)
                    .set ("category", p.category)
                    .set ("instrument", p.instrument)
                    .set ("midiEffect", p.midiEffect)
                    .set ("version", p.version)
                    .set ("identifier", p.identifier);
                if (guide != nullptr)
                {
                    json.set ("description", juce::String (guide->summary));
                    if (guide->tip != nullptr)
                        json.set ("tip", juce::String (guide->tip));
                    if (guide->noteMap != nullptr)
                        json.set ("hasNoteMap", true);
                }
                if (p.disabled) json.set ("disabled", true);
                list.add (json);
            }
            return Json()
                .set ("matched", matched)
                .set ("returned", list.size())
                .set ("plugins", list);
        }

        juce::var analyzeMix (Context& c, const juce::var& arguments)
        {
            constexpr double maxLength = 600.0;
            constexpr int maxTracks = 16;
            const Args args (arguments, { "startSeconds", "lengthSeconds", "tracks", "includeMix" });
            const double start = args.number ("startSeconds", 0.0, 24.0 * 3600.0, 0.0);
            double length = 0.0;
            bool shortened = false;
            if (args.has ("lengthSeconds"))
            {
                length = args.number ("lengthSeconds", 0.0, maxLength);
                if (length <= 0.0)
                    fail ("'lengthSeconds' must be greater than 0.");
            }
            else
            {
                length = projectEndSeconds (c.model) - start;
                if (length <= 0.0)
                    fail ("There are no clips after startSeconds; pass lengthSeconds to analyse anyway.");
                shortened = length > maxLength;
                length = std::min (length, maxLength);
            }

            // Tracks to measure on their own, each rendered as a stem would be.
            juce::Array<ValueTree> tracks;
            for (const auto& reference : args.array ("tracks", maxTracks))
            {
                if (! reference.isString())
                    fail ("'tracks' must list track ids or names.");
                const auto track = resolveTrack (c.model, reference.toString());
                const auto kind = track[ids::kind].toString();
                if (kind == "folder" || kind == "vca")
                    fail ("Track '" + track[ids::name].toString() + "' is a " + kind
                          + " track and makes no sound of its own.");
                tracks.addIfNotAlreadyThere (track);
            }
            const bool includeMix = args.boolean ("includeMix", tracks.isEmpty());
            if (! includeMix && tracks.isEmpty())
                fail ("Nothing to analyse: give 'tracks' or leave includeMix on.");

            // A render or export in progress says so itself; only then is a
            // running engine the user's own playback.
            const auto transport = c.host.transport();
            if (transport.recording)
                fail ("Dish Soap is recording. Analysis is available once recording stops.");
            if (const auto reason = c.host.editBlockReason(); reason.isNotEmpty())
                fail (reason);
            if (transport.playing)
                fail ("Dish Soap is playing. Ask the user to stop playback, then try again.");

            auto measure = [&] (const juce::String& soloTrackId)
            {
                auto render = c.host.renderForAnalysis (start, length, soloTrackId);
                if (render.error.isNotEmpty())
                    fail (render.error);
                if (render.audio.getNumSamples() == 0 || render.sampleRate <= 0.0)
                    fail ("The render produced no audio.");
                auto result = analysisToJson (analyseMix (render.audio, render.sampleRate),
                                              start, length, render.sampleRate);
                if (shortened)
                    if (auto* object = result.getDynamicObject())
                        if (auto* notes = object->getProperty ("notes").getArray())
                            notes->add ("Only the first 600 seconds were analysed; call again with a later startSeconds for the rest.");
                return result;
            };

            juce::var mix;
            if (includeMix)
                mix = measure ({});
            juce::Array<juce::var> perTrack;
            for (const auto& track : tracks)
            {
                auto result = measure (track[ids::id].toString());
                if (auto* object = result.getDynamicObject())
                {
                    object->setProperty ("trackId", track[ids::id].toString());
                    object->setProperty ("trackName", track[ids::name].toString());
                    // A bus or return is fed by other tracks; alone it hears nothing.
                    const auto kind = track[ids::kind].toString();
                    if (kind == "bus" || kind == "return")
                        if (auto* notes = object->getProperty ("notes").getArray())
                            notes->add ("A " + kind + " track rendered alone does not include the tracks "
                                        "or sends that feed it, so it is usually silent here. Measure the "
                                        "tracks that feed it, or the full mix with it muted and unmuted.");
                }
                perTrack.add (result);
            }

            c.host.noteAgentAction ("Agent analysed " + juce::String (length, 1) + " s of the "
                                    + (tracks.isEmpty() ? juce::String ("mix")
                                                        : juce::String (tracks.size()) + " track(s)"));
            if (tracks.isEmpty())
                return mix;
            auto result = Json().set ("tracks", perTrack)
                                .set ("note", "Each track is rendered alone through its own routing, "
                                              "buses and the master, as in a stem export; solo and "
                                              "mute settings are not changed.");
            if (includeMix)
                result.set ("mix", mix);
            return result;
        }

        struct HandlerEntry { const char* name; Handler handler; };
        constexpr HandlerEntry handlers[] {
            { "get_guide",               getGuide },
            { "get_project_summary",     getProjectSummary },
            { "get_track_details",       getTrackDetails },
            { "list_installed_plugins",  listInstalledPlugins },
            { "get_plugin_info",         getPluginInfo },
            { "analyze_mix",             analyzeMix },
            { "get_undo_history",        getUndoHistory },
            { "get_request_status",      getRequestStatus },
            { "create_midi_track",       createMidiTrack },
            { "delete_track",            deleteTrack },
            { "add_midi_clip",           addMidiClip },
            { "duplicate_clip",          duplicateClip },
            { "move_clip",               moveClip },
            { "delete_clip",             deleteClip },
            { "edit_midi_notes",         editMidiNotes },
            { "set_track_mix",           setTrackMix },
            { "add_plugin",              addPlugin },
            { "remove_plugin",           removePlugin },
            { "set_plugin_enabled",      setPluginEnabled },
            { "set_plugin_parameter",    setPluginParameter },
            { "set_plugin_program",      setPluginProgram },
            { "set_tempo",               setTempo },
            { "set_time_signature",      setTimeSignature },
            { "set_key_signature",       setKeySignature },
            { "add_marker",              addMarker },
            { "delete_timeline_item",    deleteTimelineItem },
            { "undo",                    undoAgentSteps },
            { "redo",                    redoAgentSteps },
            { "request_save",            requestSave },
            { "request_export",          requestExport },
            { "create_track",            createTrack },
            { "rename_track",            renameTrack },
            { "set_track_output",        setTrackOutput },
            { "set_send",                setSend },
            { "remove_send",             removeSend },
            { "set_clip",                setClip },
            { "get_automation",          getAutomation },
            { "set_automation",          setAutomation },
            { "clear_automation",        clearAutomation },
            { "set_transport",           setTransport },
            { "request_import_audio",    requestImportAudio },
        };
    }

    Handler findHandler (const juce::String& toolName)
    {
        for (const auto& entry : handlers)
            if (toolName == entry.name)
                return entry.handler;
        return nullptr;
    }
}

namespace dishsoap::agent
{
    ToolOutcome callTool (AgentHost& host, AccessLevel access,
                          const juce::String& toolName, const juce::var& arguments)
    {
        const auto* spec = findTool (toolName);
        if (spec == nullptr)
            return { false, {}, "Unknown tool '" + toolName + "'." };
        if (access == AccessLevel::off)
            return { false, {}, "Agent access is turned off in Dish Soap." };
        if (spec->edits && access != AccessLevel::readWrite)
            return { false, {}, "Dish Soap allows agents to read this project but not to change it. "
                                "The user can allow edits in Settings > General > Agent access "
                                "(\"Read and edit\")." };

        try
        {
            if (spec->edits)
                if (const auto reason = host.editBlockReason(); reason.isNotEmpty())
                    tools::fail (reason);

            const auto handler = tools::findHandler (spec->name);
            if (handler == nullptr)
                tools::fail (juce::String ("'") + spec->name + "' has no handler.");
            tools::Context c { host, host.model(), host.pluginParameters() };
            return { true, handler (c, arguments), {} };
        }
        catch (const tools::ToolError& e)
        {
            return { false, {}, juce::String::fromUTF8 (e.what()) };
        }
        catch (const std::exception& e)
        {
            return { false, {}, "Internal error: " + juce::String::fromUTF8 (e.what()) };
        }
    }
}
