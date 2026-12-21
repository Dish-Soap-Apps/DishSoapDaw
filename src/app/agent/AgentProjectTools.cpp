#include "AgentToolSupport.h"
#include "AgentGuide.h"
#include "BundledPluginGuide.h"

#include <algorithm>
#include <cmath>
#include <iterator>

// Project-level tools: plug-in knowledge, the timeline (tempo, meter, key,
// markers), undo history, and the save/export requests that the user
// confirms in the app.
namespace dishsoap::agent::tools
{
    using juce::ValueTree;

    namespace
    {
        constexpr const char* agentStepPrefix = "Agent: ";

        void addGuide (Json& json, const juce::String& manufacturer, const juce::String& product)
        {
            if (manufacturer != "Dish Soap")
                return;
            const auto* guide = findBundledPluginGuide (product);
            if (guide == nullptr)
                return;
            json.set ("description", juce::String (guide->summary));
            if (guide->tip != nullptr)
                json.set ("tip", juce::String (guide->tip));
            // The full entry from the agent guide: how it sounds, what it is
            // good for, how to play it, key parameters and programs.
            if (const auto entry = pluginGuideEntry (product); entry.isNotEmpty())
                json.set ("guide", entry);
            if (guide->noteMap != nullptr)
            {
                // "36=Kick;38=Snare" -> { "36": "Kick", "38": "Snare" }
                auto map = Json();
                for (const auto& entry : juce::StringArray::fromTokens (guide->noteMap, ";", {}))
                {
                    const auto equals = entry.indexOfChar ('=');
                    if (equals > 0)
                        map.set (entry.substring (0, equals).trim(), entry.substring (equals + 1).trim());
                }
                json.set ("noteMap", map);
            }
            if (guide->outputParameter != nullptr)
            {
                auto output = Json().set ("name", juce::String (guide->outputParameter));
                if (guide->outputUnit != nullptr)
                    output.set ("unit", juce::String (guide->outputUnit));
                json.set ("outputParameter", output);
            }
        }

        // The guide describes the plug-in as built with this app. A copy
        // that lacks a parameter the guide relies on is an older build (a
        // stale install or scan), and the guide's advice would not work.
        void checkGuideAgainst (Json& json, const juce::String& manufacturer, const juce::String& product,
                                const std::vector<ParameterInfo>& parameters)
        {
            if (manufacturer != "Dish Soap")
                return;
            const auto* guide = findBundledPluginGuide (product);
            if (guide == nullptr)
                return;
            juce::StringArray missing;
            for (const auto& name : guideParameterNames (*guide))
                if (std::none_of (parameters.begin(), parameters.end(),
                                  [&] (const ParameterInfo& p) { return p.name == name; }))
                    missing.add ("'" + name + "'");
            if (! missing.isEmpty())
                json.set ("warning", "This copy of " + product + " has no " + missing.joinIntoString (" or ")
                                     + " parameter, which the description relies on: it is probably an "
                                       "older build than this Dish Soap. Ask the user to rescan plug-ins.");
        }

        juce::var describePrograms (const ProgramInfo& programs, int maxPrograms)
        {
            juce::Array<juce::var> list;
            for (int i = 0; i < programs.names.size() && list.size() < maxPrograms; ++i)
                list.add (Json().set ("index", i).set ("name", programs.names[i]));
            auto json = Json().set ("count", programs.names.size()).set ("list", list);
            if (programs.current >= 0)
                json.set ("current", programs.current);
            if (programs.names.size() > maxPrograms)
                json.set ("truncated", true);
            return json;
        }

        juce::var describeParameters (const std::vector<ParameterInfo>& all, const juce::String& query,
                                      int maxParameters, Json& owner)
        {
            int proxies = 0;
            const auto visible = visibleParameters (all, query, proxies);
            juce::Array<juce::var> list;
            for (const auto& p : visible)
            {
                if (list.size() >= maxParameters) break;
                list.add (describeParameter (p, true));
            }
            owner.set ("parameterCount", (int) visible.size());
            if (proxies > 0)
                owner.set ("hiddenMidiCcParameters", proxies);
            if ((int) visible.size() > maxParameters)
                owner.set ("parametersTruncated", true);
            return list;
        }
    }

    // ── Guide ──────────────────────────────────────────────────────────────
    juce::var getGuide (Context&, const juce::var& arguments)
    {
        const Args args (arguments, { "topic" });
        const auto& sections = guideSections();
        auto topics = [&]
        {
            juce::Array<juce::var> list;
            for (const auto& section : sections)
                list.add (section.title);
            return list;
        };
        const auto topic = args.string ("topic", juce::String()).trim();
        if (topic.isEmpty())
        {
            const auto* start = findGuideSection (sections, "Start here");
            const auto* newcomers = findGuideSection (sections, "Helping someone who is new to this");
            juce::String text;
            for (const auto* section : { start, newcomers })
                if (section != nullptr)
                    text << section->text << "\n\n";
            return Json()
                .set ("text", text.trimEnd())
                .set ("topics", topics())
                .set ("next", "Call get_guide with one of these topics. Recipes cover common requests; "
                              "a plug-in's name gives what it sounds like and how to use it.");
        }
        if (const auto* section = findGuideSection (sections, topic))
            return Json().set ("topic", section->title).set ("text", section->text);
        fail ("No guide section matches '" + topic + "'. Topics: "
              + juce::StringArray ([&] { juce::StringArray names;
                                         for (const auto& s : sections) names.add (s.title);
                                         return names; }()).joinIntoString (", ") + ".");
    }

    // ── Plug-in knowledge ──────────────────────────────────────────────────
    juce::var getPluginInfo (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "pluginId", "plugin", "parameterQuery", "maxParameters",
                                      "maxPrograms" });
        if (args.has ("pluginId") == args.has ("plugin"))
            fail ("Give pluginId (a plug-in in the project) or plugin (an installed plug-in's "
                  "identifier or name), not both.");
        const auto query = args.string ("parameterQuery", juce::String()).trim();
        const int maxParameters = args.integer ("maxParameters", 0, 10000, 512);
        const int maxPrograms = args.integer ("maxPrograms", 0, 10000, 256);

        if (args.has ("pluginId"))
        {
            const auto pluginId = args.string ("pluginId").trim();
            std::optional<ProjectModel::NativeModule> native;
            const auto node = resolvePlugin (c.model, pluginId, native);
            auto json = Json().set ("pluginId", pluginId);
            if (native)
            {
                json.set ("name", nativeModuleName (*native))
                    .set ("kind", "masterStrip")
                    .set ("enabled", ProjectModel::getNativeModuleEnabled (c.model.master(), *native));
            }
            else
            {
                const auto identity = identityOf (node);
                const auto slot = node[ids::slot].toString();
                json.set ("name", node[ids::name].toString())
                    .set ("plugin", identity.plugin)
                    .set ("manufacturer", identity.manufacturer)
                    .set ("format", identity.format)
                    .set ("kind", slot == pluginslot::instrument ? "instrument"
                                : slot == pluginslot::midifx ? "midiEffect" : "audioEffect")
                    .set ("enabled", (bool) node.getProperty (ids::enabled, true));
                addGuide (json, identity.manufacturer, identity.plugin);
            }
            const auto parameters = c.parameters != nullptr ? c.parameters->getParameters (pluginId)
                                                            : std::nullopt;
            json.set ("loaded", parameters.has_value());
            if (parameters)
            {
                if (! native)
                {
                    const auto identity = identityOf (node);
                    checkGuideAgainst (json, identity.manufacturer, identity.plugin, *parameters);
                }
                json.set ("parameters", describeParameters (*parameters, query, maxParameters, json));
                if (const auto programs = c.parameters->getPrograms (pluginId); programs && ! programs->names.isEmpty())
                    json.set ("programs", describePrograms (*programs, maxPrograms));
            }
            return json;
        }

        const auto installed = findInstalledPlugin (c.host, args.string ("plugin"));
        auto json = Json()
            .set ("identifier", installed.identifier)
            .set ("name", installed.name)
            .set ("manufacturer", installed.manufacturer)
            .set ("format", installed.format)
            .set ("category", installed.category)
            .set ("kind", installed.instrument ? "instrument"
                        : installed.midiEffect ? "midiEffect" : "audioEffect");
        if (installed.disabled) json.set ("disabled", true);
        addGuide (json, installed.manufacturer, installed.name);

        juce::String whyNot;
        if (const auto probe = c.host.probeInstalledPlugin (installed.identifier, whyNot))
        {
            if (! installed.instrument)
                json.set ("kind", plugin_roles::isMidiProcessor (probe->midi) ? "midiEffect" : "audioEffect");
            checkGuideAgainst (json, installed.manufacturer, installed.name, probe->parameters);
            json.set ("parameters", describeParameters (probe->parameters, query, maxParameters, json));
            if (! probe->programs.names.isEmpty())
                json.set ("programs", describePrograms (probe->programs, maxPrograms));
        }
        else
        {
            json.set ("note", whyNot.isNotEmpty() ? whyNot
                              : juce::String ("Parameters and programs are listed once the plug-in is inserted."));
        }
        return json;
    }

    // ── Timeline ───────────────────────────────────────────────────────────
    namespace
    {
        ValueTree pointAt (const ValueTree& points, double beat)
        {
            for (auto point : points)
                if (std::abs ((double) point.getProperty (ids::time, 0.0) - beat) < 1.0e-6)
                    return point;
            return {};
        }
    }

    juce::var setTempo (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "bpm", "atBeat", "rampToNext" });
        auto& m = c.model;
        const double bpm = args.number ("bpm", 20.0, 300.0);
        const double beat = args.number ("atBeat", 0.0, 1.0e6, 0.0);
        const auto before = m.tempoPoints().createCopy();

        EditStep step (c, "Set tempo to " + juce::String (bpm, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")
                          + " BPM");
        auto point = pointAt (m.tempoPoints(), beat);
        if (point.isValid())
            m.setTempoPoint (point, beat, bpm);
        else
            point = m.addTempoPoint (beat, bpm, false, true);
        if (args.has ("rampToNext") && point.isValid())
            m.setTempoPointRampToNext (point, args.boolean ("rampToNext"));
        const bool changed = step.finish (! before.isEquivalentTo (m.tempoPoints()));

        if (changed)
            c.host.noteAgentAction ("Agent set the tempo at " + positionText (m, beat) + " to "
                                    + juce::String (bpm, 2) + " BPM");
        return Json()
            .set ("changed", changed)
            .set ("tempo", describeTimeline (m).getProperty ("tempo", {}));
    }

    juce::var setTimeSignature (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "numerator", "denominator", "atBar" });
        auto& m = c.model;
        const int numerator = args.integer ("numerator", 1, 32);
        const int denominator = args.integer ("denominator", 1, 32);
        if (! juce::isPowerOfTwo (denominator))
            fail ("'denominator' must be 1, 2, 4, 8, 16 or 32.");
        const int bar = args.integer ("atBar", 1, 100000, 1);
        const double beat = beatOfBar (m, bar);
        const auto before = m.timeSignaturePoints().createCopy();

        EditStep step (c, "Set time signature to " + juce::String (numerator) + "/" + juce::String (denominator));
        if (auto point = pointAt (m.timeSignaturePoints(), beat); point.isValid())
            m.setTimeSignaturePoint (point, beat, numerator, denominator);
        else
            m.addTimeSignaturePoint (beat, numerator, denominator);
        const bool changed = step.finish (! before.isEquivalentTo (m.timeSignaturePoints()));

        if (changed)
            c.host.noteAgentAction ("Agent set the time signature at bar " + juce::String (bar) + " to "
                                    + juce::String (numerator) + "/" + juce::String (denominator));
        return Json()
            .set ("changed", changed)
            .set ("timeSignatures", describeTimeline (m).getProperty ("timeSignatures", {}));
    }

    juce::var setKeySignature (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "root", "mode", "atBeat" });
        auto& m = c.model;
        const auto rootText = args.string ("root");
        const int root = parsePitchClass (rootText);
        if (root < 0)
            fail ("'root' must be a note name such as \"C\", \"F#\" or \"Bb\".");
        const auto modeName = args.choice ("mode", { "major", "minor" });
        const int mode = modeName == "major" ? 1 : 2;
        const double beat = args.number ("atBeat", 0.0, 1.0e6, 0.0);
        const auto before = m.keySignaturePoints().createCopy();

        EditStep step (c, "Set key to " + pitchClassName (root) + " " + modeName);
        // Key changes sit on bar lines; the model moves one to the nearest bar.
        if (auto point = pointAt (m.keySignaturePoints(), beat); point.isValid())
            m.setKeySignaturePoint (point, beat, root, mode);
        else
            m.addKeySignaturePoint (beat, root, mode);
        const bool changed = step.finish (! before.isEquivalentTo (m.keySignaturePoints()));

        if (changed)
            c.host.noteAgentAction ("Agent set the key to " + pitchClassName (root) + " " + modeName);
        return Json()
            .set ("changed", changed)
            .set ("keySignatures", describeTimeline (m).getProperty ("keySignatures", {}));
    }

    juce::var addMarker (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "name", "startBeat", "lengthBeats" });
        auto& m = c.model;
        auto name = args.string ("name").trim().substring (0, 128);
        if (name.isEmpty())
            fail ("'name' must not be empty.");
        const double beat = args.number ("startBeat", 0.0, 1.0e6);
        const double length = args.number ("lengthBeats", 0.0, 1.0e5, 0.0);
        if (args.has ("lengthBeats") && length <= 0.0)
            fail ("'lengthBeats' must be greater than 0 (leave it out for a point marker).");

        EditStep step (c, (length > 0.0 ? "Add section \"" : "Add marker \"") + name + "\"");
        auto marker = length > 0.0
            ? m.addSection (m.beatsToSeconds (beat), m.beatSpanToSeconds (beat, length), name)
            : m.addMarker (m.beatsToSeconds (beat), name);
        if (! marker.isValid())
            fail ("The marker could not be added.");
        // Keep the exact beats asked for (the seconds round trip is not exact).
        if (std::abs ((double) marker.getProperty (ids::time, 0.0) - beat) > 1.0e-9)
            marker.setProperty (ids::time, beat, &m.undo);
        if (length > 0.0 && std::abs ((double) marker.getProperty (ids::length, 0.0) - length) > 1.0e-9)
            marker.setProperty (ids::length, length, &m.undo);
        step.finish (true);

        c.host.noteAgentAction ("Agent added " + juce::String (length > 0.0 ? "section" : "marker")
                                + " \"" + name + "\" at " + positionText (m, beat));
        auto json = Json()
            .set ("changed", true)
            .set ("markerId", marker[ids::id].toString())
            .set ("name", name)
            .set ("startBeat", rounded (beat, 4))
            .set ("position", positionText (m, beat));
        if (length > 0.0)
            json.set ("lengthBeats", rounded (length, 4));
        return json;
    }

    juce::var deleteTimelineItem (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "markerId", "kind", "atBeat" });
        auto& m = c.model;
        if (args.has ("markerId") == args.has ("kind"))
            fail ("Give markerId, or kind with atBeat.");

        if (args.has ("markerId"))
        {
            const auto id = args.string ("markerId").trim();
            ValueTree marker;
            for (auto candidate : m.state.getChildWithName (ids::Markers))
                if (candidate.hasType (ids::Marker) && candidate[ids::id].toString() == id)
                    marker = candidate;
            if (! marker.isValid())
                fail ("No marker or section has the id '" + id + "'. get_project_summary lists them.");
            const auto name = marker[ids::name].toString();
            EditStep step (c, "Delete marker \"" + name + "\"");
            m.removeMarker (marker);
            step.finish (true);
            c.host.noteAgentAction ("Agent deleted marker \"" + name + "\"");
            return Json().set ("changed", true).set ("deletedMarkerId", id).set ("name", name);
        }

        const auto kind = args.choice ("kind", { "tempo", "timeSignature", "key" });
        const double beat = args.number ("atBeat", 0.0, 1.0e6);
        const auto points = kind == "tempo" ? m.tempoPoints()
                          : kind == "timeSignature" ? m.timeSignaturePoints() : m.keySignaturePoints();
        auto point = pointAt (points, beat);
        const juce::String label = kind == "timeSignature" ? "time signature" : kind;
        if (! point.isValid())
            fail ("There is no " + label + " change at beat " + juce::String (beat)
                  + "; get_project_summary lists the timeline.");
        if (points.indexOf (point) == 0)
            fail ("The " + label + " at the start of the song cannot be deleted; change it instead.");

        EditStep step (c, "Delete " + label + " change");
        if (kind == "tempo")              m.removeTempoPoint (point);
        else if (kind == "timeSignature") m.removeTimeSignaturePoint (point);
        else                              m.removeKeySignaturePoint (point);
        step.finish (true);
        c.host.noteAgentAction ("Agent deleted a " + label + " change at " + positionText (m, beat));
        return Json().set ("changed", true).set ("kind", kind).set ("atBeat", rounded (beat, 4));
    }

    // ── Undo history ───────────────────────────────────────────────────────
    namespace
    {
        juce::var describeSteps (const juce::StringArray& labels, int limit)
        {
            juce::Array<juce::var> list;
            for (const auto& label : labels)
            {
                if (list.size() >= limit) break;
                list.add (Json()
                    .set ("label", label.isEmpty() ? juce::String ("(unnamed edit)") : label)
                    .set ("byAgent", label.startsWith (agentStepPrefix)));
            }
            return list;
        }

        // Agents may step back through their own edits only. Anything the user
        // did is theirs to undo with Undo in the app.
        juce::var stepAgentHistory (Context& c, const juce::var& arguments, bool redo)
        {
            const Args args (arguments, { "steps" });
            auto& undo = c.model.undo;
            const int steps = args.integer ("steps", 1, 100, 1);
            juce::Array<juce::var> done;
            juce::String stoppedAt;
            for (int i = 0; i < steps; ++i)
            {
                if (! (redo ? undo.canRedo() : undo.canUndo()))
                    break;
                const auto label = redo ? undo.getRedoDescription() : undo.getUndoDescription();
                if (! label.startsWith (agentStepPrefix))
                {
                    stoppedAt = label.isEmpty() ? juce::String ("an unnamed edit") : "'" + label + "'";
                    break;
                }
                if (! (redo ? undo.redo() : undo.undo()))
                    break;
                done.add (label);
            }
            if (done.isEmpty())
            {
                if (stoppedAt.isNotEmpty())
                    fail ("The next step to " + juce::String (redo ? "redo" : "undo") + ", " + stoppedAt
                          + ", was not made by an agent. Agents can only " + (redo ? "redo" : "undo")
                          + " their own steps; the user can use " + (redo ? "Redo" : "Undo") + " in Dish Soap.");
                fail (juce::String ("There is nothing to ") + (redo ? "redo." : "undo."));
            }
            c.host.applyModelChanges();
            c.host.noteAgentAction ("Agent " + juce::String (redo ? "redid " : "undid ")
                                    + juce::String (done.size()) + (done.size() == 1 ? " step" : " steps"));
            auto json = Json().set ("changed", true).set (redo ? "redone" : "undone", done);
            if (stoppedAt.isNotEmpty())
                json.set ("stoppedBefore", stoppedAt + " (not an agent step)");
            json.set ("nextUndo", undo.canUndo() ? juce::var (undo.getUndoDescription()) : juce::var())
                .set ("nextRedo", undo.canRedo() ? juce::var (undo.getRedoDescription()) : juce::var());
            return json;
        }
    }

    juce::var getUndoHistory (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "limit" });
        const int limit = args.integer ("limit", 1, 200, 20);
        auto& undo = c.model.undo;
        return Json()
            .set ("undo", describeSteps (undo.getUndoDescriptions(), limit))
            .set ("redo", describeSteps (undo.getRedoDescriptions(), limit))
            .set ("note", "Most recent first. Agents can undo and redo only steps marked byAgent.");
    }

    juce::var undoAgentSteps (Context& c, const juce::var& arguments) { return stepAgentHistory (c, arguments, false); }
    juce::var redoAgentSteps (Context& c, const juce::var& arguments) { return stepAgentHistory (c, arguments, true); }

    // ── Save and export, confirmed by the user ─────────────────────────────
    namespace
    {
        juce::var describeRequest (const UserRequest& r)
        {
            auto json = Json()
                .set ("requestId", r.id)
                .set ("kind", r.kind)
                .set ("state", r.state);
            if (r.detail.isNotEmpty()) json.set ("detail", r.detail);
            if (r.file.isNotEmpty())   json.set ("file", r.file);
            if (r.truePeakDb)          json.set ("truePeakDbtp", rounded (*r.truePeakDb, 2));
            if (r.clipId.isNotEmpty()) json.set ("clipId", r.clipId);
            return json;
        }

        juce::var finishRequest (const UserRequest& request)
        {
            if (request.state == "failed")
                fail (request.detail.isNotEmpty() ? request.detail : juce::String ("The request could not be shown."));
            auto json = describeRequest (request);
            if (auto* object = json.getDynamicObject())
                object->setProperty ("next", "Dish Soap is asking the user now. Nothing is written until they "
                                             "confirm. Call get_request_status with this requestId to see the outcome.");
            return json;
        }
    }

    juce::var requestSave (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, {});
        return finishRequest (c.host.requestSave());
    }

    juce::var requestExport (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "range", "format", "normalize", "tail", "sampleRate" });
        ExportRequest options;
        options.range = args.choice ("range", { "song", "loop" }, juce::String ("song"));
        options.format = args.choice ("format", { "wav24", "wav16", "flac", "ogg" }, juce::String ("wav24"));
        options.normalize = args.boolean ("normalize", false);
        options.tail = args.choice ("tail", { "auto", "fixed", "none" }, juce::String ("auto"));
        if (args.has ("sampleRate"))
        {
            options.sampleRate = args.number ("sampleRate", 0.0, 192000.0);
            static constexpr double rates[] { 0.0, 44100.0, 48000.0, 88200.0, 96000.0 };
            if (std::none_of (std::begin (rates), std::end (rates),
                              [&] (double rate) { return std::abs (rate - options.sampleRate) < 0.5; }))
                fail ("'sampleRate' must be 44100, 48000, 88200 or 96000 (or 0 for the device rate).");
        }
        if (options.range == "loop" && ! c.host.transport().loopOn)
            fail ("The loop is off, so there is no loop range to export; use range \"song\".");
        return finishRequest (c.host.requestExport (options));
    }

    juce::var requestImportAudio (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "startBeat" });
        auto& m = c.model;
        const auto track = resolveTrack (m, args.string ("track"));
        const auto kind = track[ids::kind].toString();
        if (kind != "audio")
            fail ("'" + track[ids::name].toString() + "' is a " + kind + " track; audio files go on an "
                  "audio track (create_track with kind \"audio\" makes one).");
        if (ProjectModel::isTrackFrozen (track))
            fail ("Track '" + track[ids::name].toString() + "' is frozen; it must be unfrozen first.");
        ImportAudioRequest request;
        request.trackId = track[ids::id].toString();
        request.startSeconds = args.has ("startBeat") ? m.beatsToSeconds (args.number ("startBeat", 0.0, 1.0e6))
                                                      : c.host.transport().playheadSeconds;
        return finishRequest (c.host.requestImportAudio (request));
    }

    juce::var getRequestStatus (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "requestId" });
        const auto wanted = args.string ("requestId", juce::String()).trim();
        juce::Array<juce::var> list;
        for (const auto& r : c.host.userRequests())
        {
            if (wanted.isNotEmpty() && r.id != wanted)
                continue;
            if (wanted.isNotEmpty())
                return describeRequest (r);
            list.add (describeRequest (r));
        }
        if (wanted.isNotEmpty())
            fail ("No request has the id '" + wanted + "' (only this session's recent requests are kept).");
        return Json().set ("requests", list);
    }
}
