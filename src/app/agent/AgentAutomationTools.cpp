#include "AgentToolSupport.h"

#include <algorithm>
#include <cmath>
#include <limits>

// Automation lanes (read, write, clear) and transport control. Lanes are
// addressed the way an agent thinks about them - "the gain of Lead", "the
// send to Reverb", "Cutoff on Filter Lab" - and stored the way the app does
// (a Lane per paramRef under the track's Automation node, points in beats).
namespace dishsoap::agent::tools
{
    using juce::ValueTree;

    namespace
    {
        constexpr double beatEpsilon = 1.0e-6;

        // What a lane controls, worked out from its paramRef.
        struct LaneTarget
        {
            ValueTree owner;            // a Track, or the Master node
            bool master = false;
            juce::String paramRef;
            juce::String control;       // gain | pan | mute | send | plugin | panLeft | panRight | trim | other
            juce::String label;         // "Gain", "Send to Reverb", "Filter Lab: Cutoff"
            juce::String unit;          // "dB", "pan", "on/off", "normalised"
            double minValue = 0.0, maxValue = 1.0;
            bool editable = true;       // trim and dual-pan lanes are read-only here
            juce::String pluginId;      // plugin lanes ("master:eq" for the native strip)
            int parameterIndex = -1;
            juce::String parameterName;
            juce::String destId;        // send lanes
        };

        juce::String ownerName (const ValueTree& owner)
        {
            return owner.hasType (ids::Master) ? juce::String ("Master") : owner[ids::name].toString();
        }

        juce::String ownerId (const ValueTree& owner)
        {
            return owner.hasType (ids::Master) ? juce::String ("master") : owner[ids::id].toString();
        }

        std::optional<ParameterInfo> liveParameter (Context& c, const juce::String& pluginId, int index)
        {
            if (c.parameters == nullptr)
                return std::nullopt;
            if (const auto list = c.parameters->getParameters (pluginId))
                for (const auto& p : *list)
                    if (p.index == index)
                        return p;
            return std::nullopt;
        }

        LaneTarget classify (Context& c, const ValueTree& owner, const juce::String& ref)
        {
            LaneTarget t;
            t.owner = owner;
            t.master = owner.hasType (ids::Master);
            t.paramRef = ref;

            if (ref == ids::gainDb.toString() || ref == ids::masterGainDb.toString())
            {
                t.control = "gain"; t.label = "Gain"; t.unit = "dB";
                t.minValue = -60.0; t.maxValue = 6.0;
            }
            else if (ref == ids::pan.toString())
            {
                t.control = "pan"; t.label = "Pan"; t.unit = "pan (-1 left to 1 right)";
                t.minValue = -1.0; t.maxValue = 1.0;
            }
            else if (ref == ids::panLeft.toString() || ref == ids::panRight.toString())
            {
                t.control = ref; t.label = ref == ids::panLeft.toString() ? "Left pan" : "Right pan";
                t.unit = "pan (-1 left to 1 right)"; t.minValue = -1.0; t.maxValue = 1.0;
                t.editable = false;
            }
            else if (ref == ids::mute.toString())
            {
                t.control = "mute"; t.label = "Mute"; t.unit = "on/off (1 = muted)";
                t.minValue = 0.0; t.maxValue = 1.0;
            }
            else if (ref.startsWith ("send_"))
            {
                t.control = "send";
                t.destId = ref.fromFirstOccurrenceOf ("send_", false, false);
                const auto dest = c.model.getTrackById (t.destId);
                t.label = "Send to " + (dest.isValid() ? dest[ids::name].toString() : juce::String ("a deleted track"));
                t.unit = "dB"; t.minValue = -60.0; t.maxValue = 6.0;
            }
            else if (ProjectModel::isTrimParamRef (ref))
            {
                const auto base = classify (c, owner, ref.fromFirstOccurrenceOf ("trim_", false, false));
                t.control = "trim"; t.label = "Trim of " + base.label; t.unit = base.unit;
                t.minValue = -1.0; t.maxValue = 1.0; t.editable = false;
            }
            else if (ref.startsWith ("pl_"))
            {
                t.control = "plugin";
                t.pluginId = ref.fromFirstOccurrenceOf ("pl_", false, false).upToLastOccurrenceOf ("_", false, false);
                t.parameterIndex = ref.fromLastOccurrenceOf ("_", false, false).getIntValue();
                const auto node = c.model.getPluginNodeById (t.pluginId);
                const auto plugin = node.isValid() ? node[ids::name].toString() : juce::String ("a removed plug-in");
                if (const auto p = liveParameter (c, t.pluginId, t.parameterIndex))
                    t.parameterName = p->name;
                t.label = plugin + ": " + (t.parameterName.isNotEmpty() ? t.parameterName
                                                                        : "parameter " + juce::String (t.parameterIndex));
                t.unit = "normalised (0 to 1)";
            }
            else
            {
                ProjectModel::NativeModule module = ProjectModel::NativeModule::eq;
                juce::String parameterId;
                if (ProjectModel::parseNativeParamRef (ref, module, parameterId))
                {
                    t.control = "plugin";
                    t.pluginId = nativeModuleId (module);
                    if (c.parameters != nullptr)
                        if (const auto list = c.parameters->getParameters (t.pluginId))
                            for (const auto& p : *list)
                                if (c.parameters->parameterId (t.pluginId, p.index) == parameterId)
                                {
                                    t.parameterIndex = p.index;
                                    t.parameterName = p.name;
                                }
                    t.label = nativeModuleName (module) + ": "
                            + (t.parameterName.isNotEmpty() ? t.parameterName : parameterId);
                    t.unit = "normalised (0 to 1)";
                }
                else
                {
                    t.control = "other"; t.label = ref; t.unit = "native";
                    t.editable = false;
                }
            }
            return t;
        }

        int parameterIndexFrom (const Args& args, const std::vector<ParameterInfo>& parameters,
                                const juce::String& pluginName)
        {
            if (args.has ("parameterIndex"))
            {
                const int index = args.integer ("parameterIndex", 0, std::numeric_limits<int>::max());
                if (std::none_of (parameters.begin(), parameters.end(),
                                  [index] (const ParameterInfo& p) { return p.index == index; }))
                    fail ("'" + pluginName + "' has no parameter " + juce::String (index) + ".");
                return index;
            }
            if (args.has ("parameterName"))
            {
                const auto wanted = args.string ("parameterName").trim();
                juce::Array<int> matches;
                for (const auto& p : parameters)
                    if (p.name.trim().equalsIgnoreCase (wanted))
                        matches.add (p.index);
                if (matches.isEmpty())
                    fail ("'" + pluginName + "' has no parameter named '" + wanted + "'.");
                if (matches.size() > 1)
                    fail ("Several parameters of '" + pluginName + "' are named '" + wanted
                          + "'; use parameterIndex.");
                return matches.getFirst();
            }
            fail ("With pluginId, give parameterName or parameterIndex.");
        }

        // A lane from the arguments: laneId (as get_automation lists it),
        // control ("gain" | "pan" | "mute" | "send" with sendTo), or a plug-in
        // parameter (pluginId with parameterName or parameterIndex).
        LaneTarget resolveTarget (Context& c, const Args& args)
        {
            auto& m = c.model;
            const int ways = (args.has ("laneId") ? 1 : 0) + (args.has ("control") ? 1 : 0)
                           + (args.has ("pluginId") ? 1 : 0);
            if (ways != 1)
                fail ("Name the lane one way: laneId (from get_automation), control (\"gain\", \"pan\", "
                      "\"mute\" or \"send\" with sendTo), or pluginId with parameterName or parameterIndex.");

            if (args.has ("pluginId"))
            {
                const auto pluginId = args.string ("pluginId").trim();
                std::optional<ProjectModel::NativeModule> native;
                const auto node = resolvePlugin (m, pluginId, native);
                const auto owner = native ? m.master() : node.getParent().getParent();
                const auto pluginName = native ? nativeModuleName (*native) : node[ids::name].toString();
                if (args.has ("track"))
                {
                    bool isMaster = false;
                    const auto named = resolveTrackOrMaster (m, args.string ("track"), isMaster);
                    if (named != owner)
                        fail ("'" + pluginName + "' is on " + ownerName (owner) + ", not on "
                              + (isMaster ? juce::String ("Master") : named[ids::name].toString()) + ".");
                }
                const auto parameters = c.parameters != nullptr ? c.parameters->getParameters (pluginId)
                                                                : std::nullopt;
                if (! parameters)
                    fail ("'" + pluginName + "' is not loaded, so its parameters cannot be automated.");
                const int index = parameterIndexFrom (args, *parameters, pluginName);
                juce::String ref;
                if (native)
                {
                    const auto id = c.parameters->parameterId (pluginId, index);
                    if (id.isEmpty())
                        fail ("This " + pluginName + " parameter cannot be automated.");
                    ref = ProjectModel::nativeParamRef (*native, id);
                }
                else
                    ref = ProjectModel::pluginParameterLaneId (pluginId, index);
                auto target = classify (c, owner, ref);
                for (const auto& p : *parameters)
                    if (p.index == index && ! p.automatable)
                        fail ("'" + p.name + "' on " + pluginName + " cannot be automated.");
                return target;
            }

            bool isMaster = false;
            const auto owner = resolveTrackOrMaster (m, args.string ("track"), isMaster);
            if (! isMaster)
            {
                const auto kind = owner[ids::kind].toString();
                if (kind == "folder")
                    fail ("Folder tracks carry no audio and have no automation.");
            }

            if (args.has ("laneId"))
            {
                const auto ref = args.string ("laneId").trim();
                if (ref.isEmpty())
                    fail ("'laneId' must not be empty.");
                return classify (c, owner, ref);
            }

            const auto control = args.choice ("control", { "gain", "pan", "mute", "send" });
            if (isMaster && control != "gain")
                fail ("The master bus automates its gain only (and its plug-ins, by pluginId).");
            if (control == "send")
            {
                const auto dest = resolveTrack (m, args.string ("sendTo"));
                if (! ProjectModel::getSends (owner).getChildWithProperty (ids::dest, dest[ids::id].toString()).isValid())
                    fail ("'" + owner[ids::name].toString() + "' has no send to '" + dest[ids::name].toString()
                          + "'; add one with set_send first.");
                return classify (c, owner, "send_" + dest[ids::id].toString());
            }
            if (args.has ("sendTo"))
                fail ("'sendTo' only goes with control \"send\".");
            if (control == "gain")
                return classify (c, owner, isMaster ? ids::masterGainDb.toString() : ids::gainDb.toString());
            return classify (c, owner, control == "pan" ? ids::pan.toString() : ids::mute.toString());
        }

        juce::String valueText (Context& c, const LaneTarget& t, double value)
        {
            if (t.control == "plugin" && c.parameters != nullptr && t.parameterIndex >= 0)
                return c.parameters->textForValue (t.pluginId, t.parameterIndex, (float) value);
            if (t.control == "gain" || t.control == "send")
                return juce::String (value, 1) + " dB";
            if (t.control == "mute")
                return value >= 0.5 ? "muted" : "unmuted";
            return {};
        }

        juce::String modeAdvice (const ValueTree& owner)
        {
            if (ProjectModel::getTrackAutoMode (owner) == ProjectModel::AutoMode::off)
                return "Automation is Off on " + ownerName (owner)
                     + ", so these points are ignored until set_track_mix sets automationMode \"read\".";
            return {};
        }
    }

    juce::var describeLane (Context& c, const ValueTree& owner, const ValueTree& lane,
                            bool withPoints, int maxPoints)
    {
        const auto t = classify (c, owner, lane[ids::paramRef].toString());
        auto json = Json()
            .set ("laneId", t.paramRef)
            .set ("control", t.control)
            .set ("label", t.label)
            .set ("unit", t.unit)
            .set ("minValue", t.minValue)
            .set ("maxValue", t.maxValue)
            .set ("pointCount", lane.getNumChildren());
        if (! t.editable)
            json.set ("editable", false);
        if (t.control == "plugin")
        {
            json.set ("pluginId", t.pluginId);
            if (t.parameterIndex >= 0) json.set ("parameterIndex", t.parameterIndex);
            if (t.parameterName.isNotEmpty()) json.set ("parameterName", t.parameterName);
        }
        if (t.control == "send")
        {
            json.set ("sendTo", t.destId);
            json.set ("sendToName", c.model.getTrackById (t.destId)[ids::name].toString());
        }
        if (withPoints)
        {
            auto& m = c.model;
            juce::Array<juce::var> points;
            for (const auto point : lane)
            {
                if (! point.hasType (ids::Point)) continue;
                if (points.size() >= maxPoints) break;
                const double beat = (double) point.getProperty (ids::time, 0.0);
                const double value = (double) point.getProperty (ids::value, 0.0);
                auto p = Json()
                    .set ("beat", rounded (beat, 6))
                    .set ("position", positionText (m, beat))
                    .set ("seconds", rounded (m.pointTimeSeconds (point), 4))
                    .set ("value", rounded (value, 4));
                if (const auto text = valueText (c, t, value); text.isNotEmpty())
                    p.set ("text", text);
                if (const double curve = (double) point.getProperty (ids::curve, 0.0); std::abs (curve) > 1.0e-6)
                    p.set ("curve", rounded (curve, 3));
                points.add (p);
            }
            json.set ("points", points);
            if (lane.getNumChildren() > maxPoints)
                json.set ("pointsTruncated", true);
        }
        return json;
    }

    ValueTree automationLaneFor (Context& c, const juce::String& pluginId, int parameterIndex,
                                 ValueTree& ownerOut)
    {
        auto& m = c.model;
        std::optional<ProjectModel::NativeModule> native;
        juce::String ref;
        if (pluginId.startsWith ("master:"))
        {
            for (auto module : { ProjectModel::NativeModule::eq, ProjectModel::NativeModule::compressor,
                                 ProjectModel::NativeModule::limiter })
                if (pluginId == nativeModuleId (module))
                    native = module;
            if (! native || c.parameters == nullptr)
                return {};
            const auto id = c.parameters->parameterId (pluginId, parameterIndex);
            if (id.isEmpty())
                return {};
            ownerOut = m.master();
            ref = ProjectModel::nativeParamRef (*native, id);
        }
        else
        {
            const auto node = m.getPluginNodeById (pluginId);
            if (! node.isValid())
                return {};
            ownerOut = node.getParent().getParent();
            ref = ProjectModel::pluginParameterLaneId (pluginId, parameterIndex);
        }
        const auto lane = ProjectModel::getLane (ownerOut, ref);
        return lane.isValid() && lane.getNumChildren() > 0 ? lane : ValueTree();
    }

    // ── Reading ────────────────────────────────────────────────────────────
    juce::var getAutomation (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "laneId", "maxPoints" });
        bool isMaster = false;
        const auto owner = resolveTrackOrMaster (c.model, args.string ("track"), isMaster);
        const int maxPoints = args.integer ("maxPoints", 0, 4096, 1024);
        const auto wanted = args.string ("laneId", juce::String()).trim();

        juce::Array<juce::var> lanes;
        for (const auto lane : owner.getChildWithName (ids::Automation))
        {
            if (! lane.hasType (ids::Lane)) continue;
            if (wanted.isNotEmpty() && lane[ids::paramRef].toString() != wanted) continue;
            lanes.add (describeLane (c, owner, lane, true, maxPoints));
        }
        if (wanted.isNotEmpty() && lanes.isEmpty())
            fail (ownerName (owner) + " has no automation lane '" + wanted + "'.");

        auto json = Json()
            .set ("trackId", ownerId (owner))
            .set ("automationMode", ProjectModel::autoModeName (ProjectModel::getTrackAutoMode (owner)))
            .set ("lanes", lanes);
        if (const auto advice = modeAdvice (owner); advice.isNotEmpty() && ! lanes.isEmpty())
            json.set ("note", advice);
        return json;
    }

    // ── Writing ────────────────────────────────────────────────────────────
    juce::var setAutomation (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "laneId", "control", "sendTo", "pluginId", "parameterName",
                                      "parameterIndex", "points", "replace" });
        auto& m = c.model;
        const auto target = resolveTarget (c, args);
        if (! target.editable)
            fail ("The " + target.label + " lane cannot be written by agents; edit it in Dish Soap.");
        if (args.has ("laneId"))
        {
            if (target.master)
            {
                if (target.control == "pan" || target.control == "mute" || target.control == "send"
                    || target.paramRef == ids::gainDb.toString())
                    fail ("The master bus automates its gain only (and its plug-ins).");
            }
            else if (target.paramRef == ids::masterGainDb.toString())
            {
                fail ("'" + target.paramRef + "' is a master-bus lane, not a track lane.");
            }
            if (target.control == "send")
            {
                if (! ProjectModel::getSends (target.owner)
                          .getChildWithProperty (ids::dest, target.destId).isValid())
                    fail ("'" + ownerName (target.owner) + "' has no send matching '" + target.paramRef + "'.");
            }
            else if (target.control == "plugin")
            {
                if (target.paramRef.startsWith ("pl_"))
                {
                    const auto node = c.model.getPluginNodeById (target.pluginId);
                    if (! node.isValid() || node.getParent().getParent() != target.owner)
                        fail ("Plug-in '" + target.pluginId + "' is not on " + ownerName (target.owner) + ".");
                }
                else if (! target.master)
                {
                    fail ("Built-in master plug-in lanes belong on Master, not on " + ownerName (target.owner) + ".");
                }
                if (const auto live = liveParameter (c, target.pluginId, target.parameterIndex))
                    if (! live->automatable)
                        fail ("'" + live->name + "' cannot be automated.");
            }
        }
        if (target.owner.hasType (ids::Track))
            if (ProjectModel::isTrackFrozen (target.owner))
                fail ("Track '" + target.owner[ids::name].toString() + "' is frozen; it must be unfrozen first.");
        const auto replace = args.choice ("replace", { "range", "lane", "none" }, juce::String ("range"));

        struct NewPoint { double beat; double value; double curve; };
        std::vector<NewPoint> points;
        const auto list = args.array ("points", 4096);
        if (list.isEmpty())
            fail ("Give at least one point in 'points'.");
        for (int i = 0; i < list.size(); ++i)
        {
            const auto label = "points[" + juce::String (i) + "]";
            const Args point (list.getReference (i), { "beat", "value", "displayValue", "curve" }, label + ".");
            NewPoint p {};
            p.beat = point.number ("beat", 0.0, 1.0e6);
            p.curve = point.number ("curve", -1.0, 1.0, 0.0);
            if (point.has ("value") == point.has ("displayValue"))
                fail (label + ": give exactly one of value or displayValue.");
            if (point.has ("displayValue"))
            {
                if (target.control != "plugin")
                    fail (label + ": displayValue is for plug-in parameters; give value in " + target.unit + ".");
                if (c.parameters == nullptr || target.parameterIndex < 0)
                    fail (label + ": displayValue requires a loaded plug-in; give a normalised value instead.");
                const auto text = point.raw ("displayValue").toString().trim();
                const auto mapped = c.parameters->valueForText (target.pluginId, target.parameterIndex, text);
                if (! mapped || ! std::isfinite (*mapped))
                    fail (label + ": '" + text + "' is not a value " + target.label + " understands.");
                p.value = juce::jlimit (0.0, 1.0, (double) *mapped);
            }
            else if (target.control == "mute" && point.raw ("value").isBool())
                p.value = (bool) point.raw ("value") ? 1.0 : 0.0;
            else
                p.value = point.number ("value", target.minValue, target.maxValue);
            if (target.control == "mute")
                p.value = p.value >= 0.5 ? 1.0 : 0.0;
            points.push_back (p);
        }
        std::sort (points.begin(), points.end(), [] (const NewPoint& a, const NewPoint& b) { return a.beat < b.beat; });
        for (size_t i = 1; i < points.size(); ++i)
            if (std::abs (points[i].beat - points[i - 1].beat) < beatEpsilon)
                fail ("Two points are at beat " + juce::String (points[i].beat) + "; give one per beat.");

        auto existing = ProjectModel::getLane (target.owner, target.paramRef);
        const auto before = existing.isValid() ? existing.createCopy() : ValueTree();

        EditStep step (c, "Automate " + target.label + " on " + ownerName (target.owner));
        auto lane = m.getOrCreateLane (target.owner, target.paramRef);
        if (! lane.isValid())
            fail ("The automation lane could not be created.");
        const double first = points.front().beat, last = points.back().beat;
        for (int i = lane.getNumChildren(); --i >= 0;)
        {
            const auto point = lane.getChild (i);
            const double beat = (double) point.getProperty (ids::time, 0.0);
            const bool inRange = beat >= first - beatEpsilon && beat <= last + beatEpsilon;
            const bool sameBeat = std::any_of (points.begin(), points.end(),
                                               [beat] (const NewPoint& p) { return std::abs (p.beat - beat) < beatEpsilon; });
            if (replace == "lane" || (replace == "range" && inRange) || sameBeat)
                m.removeAutomationPoint (point);
        }
        for (const auto& p : points)
        {
            auto point = m.addAutomationPoint (lane, m.beatsToSeconds (p.beat), (float) p.value);
            if (! point.isValid())
                fail ("An automation point could not be added.");
            // Keep the exact beat asked for (the seconds round trip is not).
            if (std::abs ((double) point.getProperty (ids::time, 0.0) - p.beat) > 1.0e-9)
                point.setProperty (ids::time, p.beat, &m.undo);
            if (std::abs (p.curve) > 1.0e-6)
                m.setAutomationPointCurve (point, (float) p.curve);
        }
        const bool changed = step.finish (! before.isValid() || ! before.isEquivalentTo (lane));

        if (changed)
            c.host.noteAgentAction ("Agent automated " + target.label + " on " + ownerName (target.owner)
                                    + " (" + juce::String ((int) points.size()) + " points)");
        auto result = Json()
            .set ("changed", changed)
            .set ("trackId", ownerId (target.owner))
            .set ("lane", describeLane (c, target.owner, lane, true));
        if (const auto advice = modeAdvice (target.owner); advice.isNotEmpty())
            result.set ("note", advice);
        return result;
    }

    juce::var clearAutomation (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "laneId", "control", "sendTo", "pluginId", "parameterName",
                                      "parameterIndex", "startBeat", "endBeat" });
        auto& m = c.model;
        const auto target = resolveTarget (c, args);
        if (target.owner.hasType (ids::Track) && ProjectModel::isTrackFrozen (target.owner))
            fail ("Track '" + target.owner[ids::name].toString() + "' is frozen; it must be unfrozen first.");
        const double start = args.number ("startBeat", 0.0, 1.0e6, 0.0);
        const double end = args.number ("endBeat", 0.0, 1.0e6, std::numeric_limits<double>::max());
        if (args.has ("startBeat") && args.has ("endBeat") && end < start)
            fail ("'endBeat' must not be before 'startBeat'.");
        const bool wholeLane = ! args.has ("startBeat") && ! args.has ("endBeat");

        auto lane = ProjectModel::getLane (target.owner, target.paramRef);
        int removed = 0;
        bool laneRemoved = false;
        EditStep step (c, "Clear automation of " + target.label + " on " + ownerName (target.owner));
        if (lane.isValid())
        {
            for (int i = lane.getNumChildren(); --i >= 0;)
            {
                const auto point = lane.getChild (i);
                const double beat = (double) point.getProperty (ids::time, 0.0);
                if (beat >= start - beatEpsilon && beat <= end + beatEpsilon)
                {
                    m.removeAutomationPoint (point);
                    ++removed;
                }
            }
            // An emptied lane goes too, so it stops showing up as automated.
            if (lane.getNumChildren() == 0 && (wholeLane || removed > 0))
            {
                lane.getParent().removeChild (lane, &m.undo);
                laneRemoved = true;
            }
        }
        const bool changed = step.finish (removed > 0 || laneRemoved);

        if (changed)
            c.host.noteAgentAction ("Agent cleared " + juce::String (removed) + " automation point(s) of "
                                    + target.label + " on " + ownerName (target.owner));
        return Json()
            .set ("changed", changed)
            .set ("trackId", ownerId (target.owner))
            .set ("laneId", target.paramRef)
            .set ("removedPoints", removed)
            .set ("laneRemoved", laneRemoved);
    }

    // ── Transport ──────────────────────────────────────────────────────────
    juce::var setTransport (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "action", "positionBeat", "loop", "metronome" });
        auto& m = c.model;
        TransportRequest request;
        if (args.has ("positionBeat"))
            request.positionSeconds = m.beatsToSeconds (args.number ("positionBeat", 0.0, 1.0e6));
        if (args.has ("metronome"))
            request.metronome = args.boolean ("metronome");
        if (args.has ("action"))
            request.play = args.choice ("action", { "play", "stop" }) == "play";
        if (args.has ("loop"))
        {
            const Args loop (args.raw ("loop"), { "on", "startBeat", "endBeat" }, "loop.");
            if (loop.has ("on"))
                request.loopOn = loop.boolean ("on");
            if (loop.has ("startBeat") != loop.has ("endBeat"))
                fail ("Give loop.startBeat and loop.endBeat together.");
            if (loop.has ("startBeat"))
            {
                const double startBeat = loop.number ("startBeat", 0.0, 1.0e6);
                const double endBeat = loop.number ("endBeat", 0.0, 1.0e6);
                if (endBeat <= startBeat)
                    fail ("loop.endBeat must be after loop.startBeat.");
                request.loopStartSeconds = m.beatsToSeconds (startBeat);
                request.loopEndSeconds = m.beatsToSeconds (endBeat);
            }
            if (! request.loopOn && ! request.loopStartSeconds)
                fail ("'loop' needs on, or startBeat with endBeat.");
        }
        if (! request.positionSeconds && ! request.metronome && ! request.play
            && ! request.loopOn && ! request.loopStartSeconds)
            fail ("Nothing to do: give action, positionBeat, loop or metronome.");

        if (const auto problem = c.host.applyTransport (request); problem.isNotEmpty())
            fail (problem);

        juce::StringArray did;
        if (request.positionSeconds) did.add ("moved the playhead");
        if (request.loopOn || request.loopStartSeconds) did.add ("set the loop");
        if (request.metronome) did.add (*request.metronome ? "turned the metronome on" : "turned the metronome off");
        if (request.play) did.add (*request.play ? "started playback" : "stopped playback");
        c.host.noteAgentAction ("Agent " + did.joinIntoString (", "));
        return Json()
            .set ("transport", describeTransport (c))
            .set ("note", "Transport changes are not undo steps.");
    }
}
