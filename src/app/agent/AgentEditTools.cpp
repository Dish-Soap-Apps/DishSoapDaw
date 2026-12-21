#include "AgentToolSupport.h"
#include "BundledPluginGuide.h"

#include <algorithm>
#include <cmath>
#include <limits>

// Tools that change the project: tracks, clips and notes, the mix, and
// plug-ins. Every handler runs inside one EditStep, so each call is one undo
// step ("Agent: ...") or, when it changed nothing, none at all; results carry
// `changed` so the agent knows which.
namespace dishsoap::agent::tools
{
    using juce::ValueTree;

    namespace
    {
        constexpr double beatEpsilon = 1.0e-6;

        bool same (double a, double b, double tolerance = 1.0e-6)
        {
            return std::abs (a - b) <= tolerance;
        }

        void refuseFrozen (const ValueTree& track)
        {
            if (ProjectModel::isTrackFrozen (track))
                fail ("Track '" + track[ids::name].toString() + "' is frozen; it must be unfrozen first.");
        }

        juce::String article (const juce::String& word)
        {
            return juce::String ("aeiou").containsChar (word[0]) ? "an " : "a ";
        }

        // Notes to add, validated before anything changes. `window` is the
        // clip length the notes must start inside.
        std::vector<NoteView> readNotes (const Args& args, const char* key, double window)
        {
            std::vector<NoteView> notes;
            const auto list = args.array (key, 4096);
            for (int i = 0; i < list.size(); ++i)
            {
                const auto label = juce::String (key) + "[" + juce::String (i) + "]";
                const Args note (list.getReference (i),
                                 { "pitch", "startBeat", "lengthBeats", "velocity" }, label + ".");
                NoteView n {};
                n.pitch = note.integer ("pitch", 0, 127);
                n.startBeat = note.number ("startBeat", 0.0, 1.0e6);
                n.lengthBeats = note.number ("lengthBeats", 0.0, 4096.0);
                n.velocity = note.integer ("velocity", 1, 127, 100);
                if (n.lengthBeats <= 0.0)
                    fail (label + ".lengthBeats must be greater than 0.");
                if (n.startBeat >= window)
                    fail (label + " starts at beat " + juce::String (n.startBeat)
                          + ", outside the clip (length " + juce::String (window) + " beats).");
                notes.push_back (n);
            }
            return notes;
        }

        // Plug-in parameters live in the plug-in, not the project tree, so
        // they need their own undoable action.
        class PluginParameterAction : public juce::UndoableAction
        {
        public:
            PluginParameterAction (std::weak_ptr<PluginParameterAccess> a, juce::String plugin,
                                   int parameterIndex, float before, float after)
                : access (std::move (a)), pluginId (std::move (plugin)),
                  index (parameterIndex), oldValue (before), newValue (after) {}

            bool perform() override
            {
                const bool applied = apply (newValue);
                const bool keep = applied || performedOnce;   // a later redo of a gone plug-in is harmless
                performedOnce = performedOnce || applied;
                return keep;
            }
            bool undo() override { apply (oldValue); return true; }

        private:
            bool apply (float value)
            {
                if (auto target = access.lock())
                    return target->setParameter (pluginId, index, value);
                return false;
            }

            std::weak_ptr<PluginParameterAccess> access;
            juce::String pluginId;
            int index;
            float oldValue, newValue;
            bool performedOnce = false;
        };

        // A program change can move every parameter, so undo restores the
        // whole plug-in state captured before it.
        class PluginProgramAction : public juce::UndoableAction
        {
        public:
            PluginProgramAction (std::weak_ptr<PluginParameterAccess> a, juce::String plugin,
                                 juce::MemoryBlock stateBefore, int programIndex)
                : access (std::move (a)), pluginId (std::move (plugin)),
                  before (std::move (stateBefore)), program (programIndex) {}

            bool perform() override
            {
                auto target = access.lock();
                if (target == nullptr)
                    return performedOnce;
                if (! performedOnce)
                {
                    if (! target->setProgram (pluginId, program))
                        return false;
                    performedOnce = true;
                    if (auto now = target->getState (pluginId))
                        after = std::move (*now);
                    return true;
                }
                if (after.getSize() > 0)
                    target->setState (pluginId, after);
                else
                    target->setProgram (pluginId, program);
                return true;
            }

            bool undo() override
            {
                if (auto target = access.lock())
                    target->setState (pluginId, before);
                return true;
            }

        private:
            std::weak_ptr<PluginParameterAccess> access;
            juce::String pluginId;
            juce::MemoryBlock before, after;
            int program;
            bool performedOnce = false;
        };

        juce::String pluginDisplayName (const ValueTree& node,
                                        const std::optional<ProjectModel::NativeModule>& native)
        {
            return native ? nativeModuleName (*native) : node[ids::name].toString();
        }

        // The live parameter list of a plug-in, or a clear refusal.
        std::vector<ParameterInfo> liveParameters (Context& c, const juce::String& pluginId,
                                                   const juce::String& pluginName)
        {
            auto parameters = c.parameters != nullptr ? c.parameters->getParameters (pluginId)
                                                      : std::nullopt;
            if (! parameters)
                fail ("'" + pluginName + "' is not loaded (missing, failed to load, or switched "
                      "off), so its parameters cannot be read or changed.");
            return std::move (*parameters);
        }

        int findParameterIndex (const Args& args, const std::vector<ParameterInfo>& parameters,
                                const juce::String& pluginName)
        {
            if (args.has ("parameterIndex"))
            {
                const int index = args.integer ("parameterIndex", 0, std::numeric_limits<int>::max());
                if (std::none_of (parameters.begin(), parameters.end(),
                                  [index] (const ParameterInfo& p) { return p.index == index; }))
                    fail ("'" + pluginName + "' has no parameter " + juce::String (index)
                          + "; get_track_details lists them.");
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
                    fail ("'" + pluginName + "' has no parameter named '" + wanted
                          + "'. get_track_details lists them.");
                if (matches.size() > 1)
                {
                    juce::StringArray indices;
                    for (int i : matches) indices.add (juce::String (i));
                    fail ("Several parameters of '" + pluginName + "' are named '" + wanted
                          + "' (indices " + indices.joinIntoString (", ") + "); use parameterIndex.");
                }
                return matches.getFirst();
            }
            fail ("Give parameterIndex or parameterName.");
        }
    }

    // ── Tracks ─────────────────────────────────────────────────────────────
    juce::var createMidiTrack (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "name" });
        auto& m = c.model;
        auto name = args.string ("name", juce::String()).trim().substring (0, 128);
        if (name.isEmpty())
            name = "MIDI " + juce::String (m.tracks().getNumChildren() + 1);

        EditStep step (c, "Create MIDI track");
        const auto track = m.addMidiTrack (name);
        if (! track.isValid())
            fail ("The track could not be created.");
        step.finish (true);

        c.host.noteAgentAction ("Agent created MIDI track \"" + name + "\"");
        return Json()
            .set ("changed", true)
            .set ("trackId", track[ids::id].toString())
            .set ("name", name)
            .set ("index", trackIndex (m, track));
    }

    juce::var deleteTrack (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track" });
        auto& m = c.model;
        auto track = resolveTrack (m, args.string ("track"));
        if (m.tracks().getNumChildren() <= 1)
            fail ("'" + track[ids::name].toString() + "' is the only track; a project keeps at least one.");

        const auto name = track[ids::name].toString();
        const auto id = track[ids::id].toString();
        const int clips = track.getChildWithName (ids::Clips).getNumChildren();
        // Undo brings the plug-ins back as they sound now, not as last saved.
        for (const auto plugin : ProjectModel::getPlugins (track))
            c.host.preservePluginState (plugin[ids::id].toString());

        EditStep step (c, "Delete track \"" + name + "\"");
        m.removeTrack (track);
        if (m.getTrackById (id).isValid())
            fail ("Track '" + name + "' could not be deleted.");
        step.finish (true);

        c.host.noteAgentAction ("Agent deleted track \"" + name + "\" (Undo restores it)");
        return Json()
            .set ("changed", true)
            .set ("deletedTrackId", id)
            .set ("name", name)
            .set ("clipsRemoved", clips);
    }

    juce::var createTrack (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "kind", "name" });
        auto& m = c.model;
        const auto kind = args.choice ("kind", { "midi", "audio", "bus", "return" });
        auto name = args.string ("name", juce::String()).trim().substring (0, 128);
        if (name.isEmpty())
        {
            // "Return 2" is the second return, not the ninth track.
            int sameKind = 0;
            for (const auto track : m.tracks())
                if (track[ids::kind].toString() == kind)
                    ++sameKind;
            const juce::String label = kind == "midi" ? "MIDI" : kind == "audio" ? "Audio"
                                     : kind == "bus" ? "Bus" : "Return";
            name = label + " " + juce::String (sameKind + 1);
        }

        EditStep step (c, "Create " + kind + " track");
        const auto track = kind == "midi"  ? m.addMidiTrack (name)
                         : kind == "audio" ? m.addAudioTrack (name)
                         : kind == "bus"   ? m.addBusTrack (name)
                                           : m.addReturnTrack (name);
        if (! track.isValid())
            fail ("The track could not be created.");
        step.finish (true);

        c.host.noteAgentAction ("Agent created " + kind + " track \"" + name + "\"");
        return Json()
            .set ("changed", true)
            .set ("trackId", track[ids::id].toString())
            .set ("name", name)
            .set ("kind", kind)
            .set ("index", trackIndex (m, track));
    }

    juce::var renameTrack (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "name" });
        auto& m = c.model;
        auto track = resolveTrack (m, args.string ("track"));
        const auto name = args.string ("name").trim().substring (0, 128);
        if (name.isEmpty())
            fail ("'name' must not be empty.");
        const auto before = track[ids::name].toString();

        EditStep step (c, "Rename track \"" + before + "\"");
        if (before != name)
            m.setTrackName (track, name);
        const bool changed = step.finish (before != name);

        if (changed)
            c.host.noteAgentAction ("Agent renamed \"" + before + "\" to \"" + name + "\"");
        return Json()
            .set ("changed", changed)
            .set ("trackId", track[ids::id].toString())
            .set ("previousName", before)
            .set ("name", name);
    }

    // ── Routing ────────────────────────────────────────────────────────────
    namespace
    {
        // Whether audio leaving `from` (through its output or any send) can
        // reach the track with id `targetId`; routing there would loop.
        bool routesInto (ProjectModel& m, const ValueTree& from, const juce::String& targetId)
        {
            juce::StringArray seen;
            juce::Array<ValueTree> pending { from };
            while (! pending.isEmpty())
            {
                const auto node = pending.removeAndReturn (pending.size() - 1);
                const auto id = node[ids::id].toString();
                if (id == targetId)
                    return true;
                if (seen.contains (id) || seen.size() > 4096)
                    continue;
                seen.add (id);
                if (const auto output = ProjectModel::getTrackOutput (node); output.isNotEmpty())
                    if (const auto next = m.getTrackById (output); next.isValid())
                        pending.add (next);
                for (const auto send : ProjectModel::getSends (node))
                    if (const auto next = m.getTrackById (send[ids::dest].toString()); next.isValid())
                        pending.add (next);
            }
            return false;
        }

        // A source track that can route audio somewhere.
        ValueTree routableTrack (ProjectModel& m, const Args& args)
        {
            auto track = resolveTrack (m, args.string ("track"));
            const auto kind = track[ids::kind].toString();
            if (kind == "folder" || kind == "vca")
                fail ("'" + track[ids::name].toString() + "' is a " + kind + " track and carries no audio.");
            return track;
        }

        // A bus or return that `track` may feed without making a loop.
        ValueTree routingDestination (ProjectModel& m, const ValueTree& track, const juce::String& reference,
                                      const char* what)
        {
            auto dest = resolveTrack (m, reference);
            const auto kind = dest[ids::kind].toString();
            if (dest == track)
                fail ("A track cannot " + juce::String (what) + " itself.");
            if (kind != "bus" && kind != "return")
                fail ("'" + dest[ids::name].toString() + "' is " + article (kind) + kind
                      + " track; tracks can " + what + " a bus or return track only "
                      "(create_track makes one).");
            if (routesInto (m, dest, track[ids::id].toString()))
                fail ("'" + dest[ids::name].toString() + "' already feeds '" + track[ids::name].toString()
                      + "', so this would make a feedback loop.");
            return dest;
        }
    }

    juce::var setTrackOutput (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "output" });
        auto& m = c.model;
        auto track = routableTrack (m, args);
        refuseFrozen (track);
        const auto wanted = args.string ("output").trim();
        juce::String destId;
        juce::String destName = "Master";
        if (! wanted.equalsIgnoreCase ("master") || m.getTrackById (wanted).isValid())
        {
            const auto dest = routingDestination (m, track, wanted, "output to");
            destId = dest[ids::id].toString();
            destName = dest[ids::name].toString();
        }
        const auto before = ProjectModel::getTrackOutput (track);

        EditStep step (c, "Route \"" + track[ids::name].toString() + "\" to " + destName);
        if (before != destId)
            m.setTrackOutput (track, destId);
        const bool changed = step.finish (before != destId);

        if (changed)
            c.host.noteAgentAction ("Agent routed \"" + track[ids::name].toString() + "\" to " + destName);
        return Json()
            .set ("changed", changed)
            .set ("trackId", track[ids::id].toString())
            .set ("output", destId.isEmpty() ? juce::String ("master") : destId)
            .set ("outputName", destName);
    }

    juce::var setSend (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "dest", "levelDb", "preFader", "on", "pan" });
        auto& m = c.model;
        auto track = routableTrack (m, args);
        refuseFrozen (track);
        const auto dest = routingDestination (m, track, args.string ("dest"), "send to");
        const auto destId = dest[ids::id].toString();
        std::optional<double> level, pan;
        std::optional<bool> pre, on;
        if (args.has ("levelDb"))  level = args.number ("levelDb", -60.0, 6.0);
        if (args.has ("pan"))      pan = args.number ("pan", -1.0, 1.0);
        if (args.has ("preFader")) pre = args.boolean ("preFader");
        if (args.has ("on"))       on = args.boolean ("on");

        auto send = ProjectModel::getSends (track).getChildWithProperty (ids::dest, destId);
        const bool existed = send.isValid();
        const auto before = existed ? send.createCopy() : ValueTree();

        EditStep step (c, juce::String (existed ? "Set" : "Add") + " send from \"" + track[ids::name].toString()
                          + "\" to \"" + dest[ids::name].toString() + "\"");
        if (! existed)
            send = m.addSend (track, destId);
        if (! send.isValid())
            fail ("The send could not be created.");
        if (level && ! same ((double) send.getProperty (ids::level, -6.0), *level, 0.005))
            m.setSendLevelDb (send, (float) *level);
        if (pan && ! same ((double) send.getProperty (ids::pan, 0.0), *pan, 0.0005))
            m.setSendPan (send, (float) *pan);
        if (pre && (send[ids::prePost].toString() == "pre") != *pre)
            m.setSendPreFader (send, *pre);
        if (on && (bool) send.getProperty (ids::on, true) != *on)
            m.setSendOn (send, *on);
        const bool changed = step.finish (! existed || ! before.isEquivalentTo (send));

        if (changed)
            c.host.noteAgentAction ("Agent " + juce::String (existed ? "changed" : "added") + " the send from \""
                                    + track[ids::name].toString() + "\" to \"" + dest[ids::name].toString() + "\"");
        return Json()
            .set ("changed", changed)
            .set ("created", ! existed)
            .set ("trackId", track[ids::id].toString())
            .set ("send", Json()
                .set ("destTrackId", destId)
                .set ("destName", dest[ids::name].toString())
                .set ("levelDb", rounded ((double) send.getProperty (ids::level, -6.0), 1))
                .set ("on", (bool) send.getProperty (ids::on, true))
                .set ("preFader", send[ids::prePost].toString() == "pre")
                .set ("pan", rounded ((double) send.getProperty (ids::pan, 0.0), 2)));
    }

    juce::var removeSend (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "dest" });
        auto& m = c.model;
        auto track = resolveTrack (m, args.string ("track"));
        refuseFrozen (track);
        const auto dest = resolveTrack (m, args.string ("dest"));
        auto send = ProjectModel::getSends (track).getChildWithProperty (ids::dest, dest[ids::id].toString());
        if (! send.isValid())
            fail ("'" + track[ids::name].toString() + "' has no send to '" + dest[ids::name].toString() + "'.");

        EditStep step (c, "Remove send from \"" + track[ids::name].toString() + "\" to \""
                          + dest[ids::name].toString() + "\"");
        m.removeSend (send);
        step.finish (true);

        c.host.noteAgentAction ("Agent removed the send from \"" + track[ids::name].toString() + "\" to \""
                                + dest[ids::name].toString() + "\" (Undo restores it)");
        return Json()
            .set ("changed", true)
            .set ("trackId", track[ids::id].toString())
            .set ("removedSendTo", dest[ids::id].toString());
    }

    // ── Clip properties ────────────────────────────────────────────────────
    juce::var setClip (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "clipId", "name", "gainDb", "muted", "lengthBeats" });
        auto& m = c.model;
        ValueTree track;
        auto clip = resolveClip (m, args.string ("clipId"), track);
        refuseFrozen (track);
        std::optional<juce::String> name;
        std::optional<double> gain, length;
        std::optional<bool> muted;
        if (args.has ("name"))
        {
            name = args.string ("name").trim().substring (0, 128);
            if (name->isEmpty())
                fail ("'name' must not be empty.");
        }
        if (args.has ("gainDb"))      gain = args.number ("gainDb", -24.0, 12.0);
        if (args.has ("muted"))       muted = args.boolean ("muted");
        if (args.has ("lengthBeats"))
        {
            length = args.number ("lengthBeats", 0.0, 4096.0);
            if (*length <= 0.0)
                fail ("'lengthBeats' must be greater than 0.");
            if (m.getSourceById (clip[ids::contentRef].toString())[ids::type].toString() != "midi")
                fail ("Only MIDI clips can be resized here; trim audio clips in Dish Soap.");
        }
        if (! name && ! gain && ! muted && ! length)
            fail ("Give at least one of name, gainDb, muted or lengthBeats.");

        const auto before = clip.createCopy();
        EditStep step (c, "Change clip \"" + clip[ids::name].toString() + "\"");
        if (name && clip[ids::name].toString() != *name)
            m.setClipName (clip, *name);
        if (gain && ! same (ProjectModel::getClipGainDb (clip), *gain, 0.005))
            m.setClipGainDb (clip, (float) *gain);
        if (muted && ProjectModel::getClipMuted (clip) != *muted)
            m.setClipMuted (clip, *muted);
        if (length && ! same ((double) clip.getProperty (ids::length, 0.0), *length, beatEpsilon))
            clip.setProperty (ids::length, *length, &m.undo);
        const bool changed = step.finish (! before.isEquivalentTo (clip));

        if (changed)
            c.host.noteAgentAction ("Agent changed clip \"" + clip[ids::name].toString() + "\"");
        auto source = m.getSourceById (clip[ids::contentRef].toString());
        auto result = Json()
            .set ("changed", changed)
            .set ("clip", describeClip (c, clip, false, 0));
        if (length && source[ids::type].toString() == "midi")
        {
            // Notes past a shortened end stay in the clip, unheard, and come
            // back if it is lengthened again.
            int hidden = 0;
            for (const auto note : ProjectModel::getNotes (source))
                if (note.hasType (ids::Note)
                    && (double) note.getProperty (ids::start, 0.0)
                           - (double) clip.getProperty (ids::contentOffset, 0.0) >= *length - 1.0e-9)
                    ++hidden;
            if (hidden > 0)
                result.set ("notesPastEnd", hidden);
        }
        return result;
    }

    // ── Clips ──────────────────────────────────────────────────────────────
    juce::var addMidiClip (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "startBeat", "lengthBeats", "name", "notes" });
        auto& m = c.model;
        const auto track = resolveTrack (m, args.string ("track"));
        const auto kind = track[ids::kind].toString();
        if (kind != "midi")
            fail ("Track '" + track[ids::name].toString() + "' is " + article (kind)
                  + kind + " track; MIDI clips need a MIDI track.");
        refuseFrozen (track);

        const double startBeat = args.number ("startBeat", 0.0, 1.0e6);
        const double lengthBeats = args.number ("lengthBeats", 0.0, 4096.0);
        if (lengthBeats <= 0.0)
            fail ("'lengthBeats' must be greater than 0.");
        auto name = args.string ("name", juce::String ("MIDI clip")).trim().substring (0, 128);
        if (name.isEmpty()) name = "MIDI clip";
        const auto notes = readNotes (args, "notes", lengthBeats);

        EditStep step (c, "Add MIDI clip");
        const auto sourceId = m.addMidiSource();
        auto clip = m.addClip (track, sourceId, m.beatsToSeconds (startBeat),
                               m.beatSpanToSeconds (startBeat, lengthBeats), name);
        // Store the requested beats exactly (the seconds round trip is not).
        clip.setProperty (ids::start, startBeat, &m.undo);
        clip.setProperty (ids::length, lengthBeats, &m.undo);
        auto source = m.getSourceById (sourceId);
        for (const auto& n : notes)
            if (! m.addNoteBeats (source, n.pitch, n.startBeat, n.lengthBeats,
                                  (float) n.velocity / 127.0f).isValid())
                fail ("A note could not be added.");
        step.finish (true);

        c.host.noteAgentAction ("Agent added a MIDI clip with " + juce::String ((int) notes.size())
                                + " notes to \"" + track[ids::name].toString() + "\"");
        return Json()
            .set ("changed", true)
            .set ("clipId", clip[ids::id].toString())
            .set ("trackId", track[ids::id].toString())
            .set ("startBeat", rounded (startBeat, 6))
            .set ("lengthBeats", rounded (lengthBeats, 6))
            .set ("position", positionText (m, startBeat))
            .set ("startSeconds", rounded (m.clipStartSeconds (clip), 4))
            .set ("noteCount", (int) notes.size());
    }

    namespace
    {
        // A clip may only land on a track that plays its kind of content.
        ValueTree destinationTrack (ProjectModel& m, const Args& args, const ValueTree& clip,
                                    const ValueTree& current)
        {
            if (! args.has ("track"))
                return current;
            auto dest = resolveTrack (m, args.string ("track"));
            const auto contentKind = m.getSourceById (clip[ids::contentRef].toString())[ids::type].toString();
            const auto trackKind = dest[ids::kind].toString();
            if (contentKind != trackKind)
                fail ("A" + juce::String (contentKind == "audio" ? "n " : " ") + contentKind
                      + " clip cannot go on '" + dest[ids::name].toString() + "', which is "
                      + article (trackKind) + trackKind + " track.");
            refuseFrozen (dest);
            return dest;
        }
    }

    juce::var duplicateClip (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "clipId", "count", "startBeat", "track", "linked" });
        auto& m = c.model;
        ValueTree track;
        const auto original = resolveClip (m, args.string ("clipId"), track);
        refuseFrozen (track);
        const int count = args.integer ("count", 1, 256, 1);
        const bool linked = args.boolean ("linked", false);
        const auto dest = destinationTrack (m, args, original, track);
        const double length = (double) original.getProperty (ids::length, 0.0);
        if (length <= 0.0)
            fail ("The clip has no length to repeat.");
        // Back to back after the original unless told where the first copy goes.
        const double firstStart = args.number ("startBeat", 0.0, 1.0e6,
                                               (double) original.getProperty (ids::start, 0.0) + length);

        EditStep step (c, count == 1 ? juce::String ("Duplicate clip")
                                     : "Repeat clip " + juce::String (count) + " times");
        juce::Array<juce::var> created;
        for (int i = 0; i < count; ++i)
        {
            auto copy = linked ? m.duplicateClipClone (original) : m.duplicateClipCopy (original);
            if (! copy.isValid())
                fail ("The clip could not be duplicated.");
            copy.setProperty (ids::start, firstStart + i * length, &m.undo);
            if (dest != track && ! m.moveClipToTrack (copy, dest))
                fail ("The copy could not be placed on '" + dest[ids::name].toString() + "'.");
            created.add (Json()
                .set ("clipId", copy[ids::id].toString())
                .set ("startBeat", rounded (firstStart + i * length, 6))
                .set ("position", positionText (m, firstStart + i * length)));
        }
        step.finish (true);

        c.host.noteAgentAction ("Agent duplicated \"" + original[ids::name].toString() + "\" "
                                + (count == 1 ? juce::String ("once") : juce::String (count) + " times"));
        return Json()
            .set ("changed", true)
            .set ("trackId", dest[ids::id].toString())
            .set ("linked", linked)
            .set ("clips", created);
    }

    juce::var moveClip (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "clipId", "startBeat", "track" });
        auto& m = c.model;
        ValueTree track;
        auto clip = resolveClip (m, args.string ("clipId"), track);
        refuseFrozen (track);
        if (! args.has ("startBeat") && ! args.has ("track"))
            fail ("Give startBeat, track or both.");
        const auto dest = destinationTrack (m, args, clip, track);
        const double before = (double) clip.getProperty (ids::start, 0.0);
        const double startBeat = args.number ("startBeat", 0.0, 1.0e6, before);

        EditStep step (c, "Move clip \"" + clip[ids::name].toString() + "\"");
        bool changed = false;
        if (! same (before, startBeat, beatEpsilon))
        {
            clip.setProperty (ids::start, startBeat, &m.undo);
            changed = true;
        }
        if (dest != track)
        {
            if (! m.moveClipToTrack (clip, dest))
                fail ("The clip could not be moved to '" + dest[ids::name].toString() + "'.");
            changed = true;
        }
        step.finish (changed);

        if (changed)
            c.host.noteAgentAction ("Agent moved \"" + clip[ids::name].toString() + "\" to "
                                    + positionText (m, startBeat));
        return Json()
            .set ("changed", changed)
            .set ("clipId", clip[ids::id].toString())
            .set ("trackId", dest[ids::id].toString())
            .set ("startBeat", rounded (startBeat, 6))
            .set ("position", positionText (m, startBeat))
            .set ("startSeconds", rounded (m.clipStartSeconds (clip), 4));
    }

    juce::var deleteClip (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "clipId", "clipIds" });
        auto& m = c.model;
        juce::StringArray wanted;
        if (args.has ("clipId"))
            wanted.add (args.string ("clipId"));
        for (const auto& id : args.array ("clipIds", 1024))
        {
            if (! id.isString())
                fail ("'clipIds' must list clip ids.");
            wanted.addIfNotAlreadyThere (id.toString());
        }
        if (wanted.isEmpty())
            fail ("Give clipId or clipIds.");

        // Resolve everything first: an unknown id deletes nothing.
        juce::Array<ValueTree> clips;
        for (const auto& id : wanted)
        {
            ValueTree track;
            clips.add (resolveClip (m, id, track));
            refuseFrozen (track);
        }

        EditStep step (c, clips.size() == 1 ? "Delete clip \"" + clips[0][ids::name].toString() + "\""
                                            : "Delete " + juce::String (clips.size()) + " clips");
        for (auto clip : clips)
            m.removeClip (clip);
        step.finish (true);

        c.host.noteAgentAction ("Agent deleted " + juce::String (clips.size())
                                + (clips.size() == 1 ? " clip" : " clips") + " (Undo restores them)");
        juce::Array<juce::var> ids;
        for (const auto& id : wanted) ids.add (id);
        return Json().set ("changed", true).set ("deletedClipIds", ids);
    }

    juce::var editMidiNotes (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "clipId", "removeAll", "remove", "transpose", "quantizeBeats",
                                      "velocityScale", "add" });
        auto& m = c.model;
        ValueTree track;
        auto clip = resolveClip (m, args.string ("clipId"), track);
        refuseFrozen (track);
        auto source = m.getSourceById (clip[ids::contentRef].toString());
        if (source[ids::type].toString() != "midi")
            fail ("'" + clip[ids::name].toString() + "' is not a MIDI clip.");

        const double offset = (double) clip.getProperty (ids::contentOffset, 0.0);
        const double loop = (double) clip.getProperty (ids::loopLength, 0.0);
        const double window = loop > 0.0 ? loop : (double) clip.getProperty (ids::length, 0.0);

        const bool removeAll = args.boolean ("removeAll", false);
        struct NoteKey { int pitch; double startBeat; };
        std::vector<NoteKey> toRemove;
        const auto removeList = args.array ("remove", 4096);
        for (int i = 0; i < removeList.size(); ++i)
        {
            const Args key (removeList.getReference (i), { "pitch", "startBeat" },
                            "remove[" + juce::String (i) + "].");
            toRemove.push_back ({ key.integer ("pitch", 0, 127), key.number ("startBeat", 0.0, 1.0e6) });
        }
        const int transpose = args.integer ("transpose", -127, 127, 0);
        const double grid = args.number ("quantizeBeats", 0.0, 16.0, 0.0);
        if (args.has ("quantizeBeats") && grid <= 0.0)
            fail ("'quantizeBeats' must be greater than 0 (for example 0.25 for sixteenth notes).");
        const double velocityScale = args.number ("velocityScale", 0.0, 4.0, 1.0);
        const auto toAdd = readNotes (args, "add", window);
        if (! removeAll && toRemove.empty() && transpose == 0 && grid <= 0.0
            && same (velocityScale, 1.0) && toAdd.empty())
            fail ("Nothing to do: give removeAll, remove, transpose, quantizeBeats, velocityScale or add.");

        // The notes this clip shows (one loop pass), as live tree nodes.
        auto inWindow = [&] (const ValueTree& note)
        {
            const double start = (double) note.getProperty (ids::start, 0.0) - offset;
            return note.hasType (ids::Note) && start >= -1.0e-9 && start < window - 1.0e-9;
        };
        juce::Array<ValueTree> visible;
        for (auto note : ProjectModel::getNotes (source))
            if (inWindow (note))
                visible.add (note);

        // Every requested removal must exist, so a typo does not pass silently.
        juce::Array<ValueTree> removing;
        for (size_t i = 0; i < toRemove.size(); ++i)
        {
            bool found = false;
            for (const auto& note : visible)
                if ((int) note.getProperty (ids::note, -1) == toRemove[i].pitch
                    && same ((double) note.getProperty (ids::start, 0.0) - offset, toRemove[i].startBeat, 1.0e-4))
                {
                    removing.addIfNotAlreadyThere (note);
                    found = true;
                }
            if (! found)
                fail ("remove[" + juce::String ((int) i) + "]: the clip has no note " + juce::String (toRemove[i].pitch)
                      + " starting at beat " + juce::String (toRemove[i].startBeat) + ".");
        }
        if (removeAll)
            removing = visible;

        if (transpose != 0)
            for (const auto& note : visible)
                if (! removing.contains (note))
                {
                    const int pitch = (int) note.getProperty (ids::note, 60) + transpose;
                    if (pitch < 0 || pitch > 127)
                        fail ("Transposing by " + juce::String (transpose) + " would move note "
                              + juce::String ((int) note.getProperty (ids::note, 60))
                              + " outside the MIDI range 0-127.");
                }

        int linked = 0;
        for (const auto t : m.tracks())
            for (const auto other : t.getChildWithName (ids::Clips))
                if (other != clip && other[ids::contentRef] == clip[ids::contentRef])
                    ++linked;

        EditStep step (c, "Edit notes in \"" + clip[ids::name].toString() + "\"");
        bool changed = false;
        int modified = 0;   // kept notes that were transposed, quantized or re-velocitied
        for (auto note : removing)
        {
            m.removeNote (note);
            changed = true;
        }
        for (auto note : visible)
        {
            if (removing.contains (note))
                continue;
            bool noteChanged = false;
            const int pitch = (int) note.getProperty (ids::note, 60);
            const double start = (double) note.getProperty (ids::start, 0.0);
            double newStart = start;
            if (grid > 0.0)
            {
                double rel = std::round ((start - offset) / grid) * grid;
                if (rel < 0.0)
                    rel = 0.0;
                if (rel >= window - 1.0e-9)
                {
                    const double lastGrid = std::floor ((window - 1.0e-9) / grid) * grid;
                    rel = lastGrid >= 0.0 ? lastGrid : std::max (0.0, window - 1.0e-6);
                }
                newStart = offset + rel;
            }
            if (transpose != 0 || ! same (newStart, start))
            {
                m.moveNoteBeats (note, pitch + transpose, std::max (0.0, newStart));
                noteChanged = true;
            }
            if (! same (velocityScale, 1.0))
            {
                const float before = (float) (double) note.getProperty (ids::velocity, 0.8);
                const float after = juce::jlimit (1.0f / 127.0f, 1.0f, before * (float) velocityScale);
                if (std::abs (after - before) > 1.0e-6f)
                {
                    m.setNoteVelocity (note, after);
                    noteChanged = true;
                }
            }
            if (noteChanged)
            {
                ++modified;
                changed = true;
            }
        }
        for (const auto& n : toAdd)
        {
            if (! m.addNoteBeats (source, n.pitch, offset + n.startBeat, n.lengthBeats,
                                  (float) n.velocity / 127.0f).isValid())
                fail ("A note could not be added.");
            changed = true;
        }
        step.finish (changed);

        if (changed)
            c.host.noteAgentAction ("Agent edited the notes of \"" + clip[ids::name].toString() + "\"");
        auto result = Json()
            .set ("changed", changed)
            .set ("clipId", clip[ids::id].toString())
            .set ("removed", removing.size())
            .set ("added", (int) toAdd.size())
            .set ("modified", modified)
            .set ("noteCount", (int) clipNotes (clip, source).size());
        if (linked > 0)
            result.set ("linkedClipsAlsoChanged", linked);
        return result;
    }

    // ── Mix ────────────────────────────────────────────────────────────────
    juce::var setTrackMix (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "gainDb", "pan", "mute", "solo", "automationMode" });
        auto& m = c.model;
        bool isMaster = false;
        auto track = resolveTrackOrMaster (m, args.string ("track"), isMaster);
        if (! isMaster && track[ids::kind].toString() == "folder")
            fail ("Folder tracks carry no audio and have no mixer controls.");

        std::optional<double> gain, pan;
        std::optional<bool> mute, solo;
        std::optional<ProjectModel::AutoMode> mode;
        if (args.has ("gainDb")) gain = args.number ("gainDb", -60.0, 6.0);
        if (args.has ("pan"))    pan  = args.number ("pan", -1.0, 1.0);
        if (args.has ("mute"))   mute = args.boolean ("mute");
        if (args.has ("solo"))   solo = args.boolean ("solo");
        if (args.has ("automationMode"))
        {
            using AM = ProjectModel::AutoMode;
            const auto name = args.choice ("automationMode", { "off", "read", "touch", "latch", "write", "trim" });
            mode = name == "off" ? AM::off : name == "touch" ? AM::touch : name == "latch" ? AM::latch
                 : name == "write" ? AM::write : name == "trim" ? AM::trim : AM::read;
        }
        if (! gain && ! pan && ! mute && ! solo && ! mode)
            fail ("Give at least one of gainDb, pan, mute, solo or automationMode.");
        if (isMaster && (pan || mute || solo))
            fail ("The master bus has a fader (gainDb) only; it has no pan, mute or solo.");

        const auto trackName = isMaster ? juce::String ("Master") : track[ids::name].toString();
        EditStep step (c, "Set \"" + trackName + "\" mix");
        bool changed = false;
        if (mode && ProjectModel::getTrackAutoMode (track) != *mode)
        {
            m.setTrackAutoMode (track, *mode);
            changed = true;
        }
        // Only what differs is written: a property set to the value it
        // already has (or its default) is not an edit and must not cost an
        // undo step or mark the project changed.
        if (isMaster)
        {
            if (gain && ! same (m.getMasterGainDb(), *gain, 0.005))
            {
                m.setMasterGainDb ((float) *gain);
                changed = true;
            }
        }
        else
        {
            if (gain && ! same (ProjectModel::getTrackGainDb (track), *gain, 0.005))
            {
                m.setTrackGainDb (track, (float) *gain);
                changed = true;
            }
            if (pan && ! same (ProjectModel::getTrackPan (track), *pan, 0.0005))
            {
                m.setTrackPan (track, (float) *pan);
                changed = true;
            }
            if (mute && ProjectModel::getTrackMute (track) != *mute)
            {
                m.setTrackMute (track, *mute);
                changed = true;
            }
            if (solo && ProjectModel::getTrackSolo (track) != *solo)
            {
                m.setTrackSolo (track, *solo);
                changed = true;
            }
        }
        step.finish (changed);

        if (changed)
            c.host.noteAgentAction ("Agent changed the mix of \"" + trackName + "\"");
        const auto modeName = ProjectModel::autoModeName (ProjectModel::getTrackAutoMode (track));
        if (isMaster)
            return Json()
                .set ("changed", changed)
                .set ("trackId", "master")
                .set ("gainDb", rounded (m.getMasterGainDb(), 2))
                .set ("automationMode", modeName);
        return Json()
            .set ("changed", changed)
            .set ("trackId", track[ids::id].toString())
            .set ("gainDb", rounded (ProjectModel::getTrackGainDb (track), 2))
            .set ("pan", rounded (ProjectModel::getTrackPan (track), 2))
            .set ("mute", ProjectModel::getTrackMute (track))
            .set ("solo", ProjectModel::getTrackSolo (track))
            .set ("automationMode", modeName);
    }

    // ── Plug-ins ───────────────────────────────────────────────────────────
    juce::var addPlugin (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "track", "plugin", "replaceInstrument", "slot" });
        auto& m = c.model;

        // "master" means the master bus; a track really called that is
        // still reachable by its id.
        bool toMaster = false;
        auto owner = resolveTrackOrMaster (m, args.string ("track"), toMaster);
        const auto ownerName = toMaster ? juce::String ("Master") : owner[ids::name].toString();
        const auto kind = toMaster ? juce::String ("master") : owner[ids::kind].toString();

        const auto chosen = findInstalledPlugin (c.host, args.string ("plugin"));
        if (chosen.disabled)
            fail ("'" + chosen.name + "' is disabled in Dish Soap's plug-in manager.");

        // Effects: an explicit choice, or a first guess from the scan that
        // the loaded plug-in confirms or corrects below.
        const auto slotChoice = args.choice ("slot", { "auto", "midiEffect", "audioEffect" },
                                             juce::String ("auto"));
        if (chosen.instrument && slotChoice != "auto")
            fail ("'" + chosen.name + "' is an instrument; 'slot' applies to effects only.");
        const bool autoSlot = slotChoice == "auto";
        juce::String slot = chosen.instrument          ? pluginslot::instrument
                          : slotChoice == "midiEffect"  ? pluginslot::midifx
                          : slotChoice == "audioEffect" ? pluginslot::audiofx
                          : chosen.midiEffect           ? pluginslot::midifx
                                                        : pluginslot::audiofx;
        if (autoSlot && slot == pluginslot::midifx && kind != "midi")
            slot = pluginslot::audiofx;   // only a name-based guess; the loaded plug-in decides
        if (! toMaster)
            refuseFrozen (owner);

        ValueTree replacing;
        if (slot == pluginslot::instrument)
        {
            if (toMaster || ! ProjectModel::canAddInstrument (owner))
                fail ("'" + chosen.name + "' is an instrument; instruments go on MIDI tracks.");
            replacing = ProjectModel::getInstrument (owner);
            if (replacing.isValid() && ! args.boolean ("replaceInstrument", false))
                fail ("Track '" + ownerName + "' already plays '" + replacing[ids::name].toString()
                      + "'. Pass replaceInstrument: true to replace it (one undo step restores it).");
        }
        else if (slot == pluginslot::midifx && kind != "midi")
            fail ("'" + chosen.name + "' is a MIDI effect; MIDI effects go on MIDI tracks.");
        else if (kind == "folder" || kind == "vca")
            fail ("A " + kind + " track carries no audio, so it cannot host effects.");

        const auto description = c.host.pluginDescriptionXml (chosen.identifier);
        if (description.isEmpty())
            fail ("Dish Soap has no stored description for '" + chosen.name + "'; rescan plug-ins.");

        if (replacing.isValid())
            c.host.preservePluginState (replacing[ids::id].toString());

        EditStep step (c, replacing.isValid() ? "Replace instrument with " + chosen.name
                                              : "Add " + chosen.name);
        // Load it now. A plug-in that will not load is rolled back with the
        // step instead of leaving a dead slot behind.
        auto insertAndLoad = [&] (const juce::String& slotTag)
        {
            const auto node = m.addPlugin (owner, description, chosen.name, slotTag);
            if (! node.isValid())
                fail ("'" + chosen.name + "' could not be added to '" + ownerName + "'.");
            c.host.applyModelChanges();
            if (c.parameters == nullptr || ! c.parameters->getParameters (node[ids::id].toString()))
                fail ("'" + chosen.name + "' could not be loaded, so nothing was changed.");
            return node;
        };
        auto node = insertAndLoad (slot);

        // Scans label MIDI effects as plain effects (and the name guess can
        // be wrong the other way), so the loaded plug-in decides, by the same
        // rule as the app's plug-in browser (hosting/PluginRoles.h). An agent
        // is refused where a person is only warned, since a MIDI effect off a
        // MIDI track does nothing. A move happens inside the same undo step.
        if (autoSlot && slot != pluginslot::instrument)
        {
            const auto traits = c.host.loadedPluginTraits (node[ids::id].toString());
            if (slot == pluginslot::audiofx && plugin_roles::isMidiProcessor (traits) && kind != "midi")
                fail ("'" + chosen.name + "' is a MIDI effect; MIDI effects go on MIDI tracks.");
            const auto settled = plugin_roles::settledSlot (slot, traits, kind == "midi");
            if (settled != slot)
            {
                m.removePlugin (node);
                slot = settled;
                node = insertAndLoad (slot);
            }
        }
        const auto pluginId = node[ids::id].toString();
        const auto parameters = c.parameters->getParameters (pluginId);
        step.finish (true);

        c.host.noteAgentAction ("Agent added " + chosen.name + " to " + ownerName);
        int proxies = 0;
        const auto controls = visibleParameters (*parameters, {}, proxies);
        juce::Array<juce::var> listed;
        for (const auto& p : controls)
        {
            if (listed.size() >= 16) break;
            listed.add (describeParameter (p));
        }
        auto result = Json()
            .set ("changed", true)
            .set ("pluginId", pluginId)
            .set ("trackId", toMaster ? juce::String ("master") : owner[ids::id].toString())
            .set ("name", chosen.name)
            .set ("slot", slot)
            .set ("parameterCount", (int) controls.size())
            .set ("parameters", listed);
        if (chosen.manufacturer == "Dish Soap")
        {
            if (const auto* guide = findBundledPluginGuide (chosen.name))
            {
                result.set ("description", juce::String (guide->summary));
                if (guide->tip != nullptr)
                    result.set ("tip", juce::String (guide->tip));
                if (guide->outputParameter != nullptr)
                {
                    auto output = Json().set ("name", juce::String (guide->outputParameter));
                    if (guide->outputUnit != nullptr)
                        output.set ("unit", juce::String (guide->outputUnit));
                    result.set ("outputParameter", output);
                }
                if (guide->noteMap != nullptr)
                {
                    auto map = Json();
                    for (const auto& entry : juce::StringArray::fromTokens (guide->noteMap, ";", {}))
                    {
                        const auto equals = entry.indexOfChar ('=');
                        if (equals > 0)
                            map.set (entry.substring (0, equals).trim(), entry.substring (equals + 1).trim());
                    }
                    result.set ("noteMap", map);
                }
            }
        }
        if (const auto programs = c.parameters->getPrograms (pluginId); programs && ! programs->names.isEmpty())
        {
            juce::Array<juce::var> progList;
            constexpr int maxInlinePrograms = 48;
            for (int i = 0; i < programs->names.size() && i < maxInlinePrograms; ++i)
                progList.add (Json().set ("index", i).set ("name", programs->names[i]));
            auto progJson = Json().set ("count", programs->names.size()).set ("list", progList);
            if (programs->current >= 0)
                progJson.set ("current", programs->current);
            if (programs->names.size() > maxInlinePrograms)
                progJson.set ("truncated", true);
            result.set ("programs", progJson);
        }
        if (replacing.isValid())
            result.set ("replaced", Json()
                .set ("pluginId", replacing[ids::id].toString())
                .set ("name", replacing[ids::name].toString()));
        return result;
    }

    juce::var removePlugin (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "pluginId" });
        auto& m = c.model;
        std::optional<ProjectModel::NativeModule> native;
        auto node = resolvePlugin (m, args.string ("pluginId"), native);
        if (native)
            fail (nativeModuleName (*native) + " is part of the master strip and cannot be removed; "
                  "switch it off with set_plugin_enabled.");
        const auto id = node[ids::id].toString();
        const auto name = node[ids::name].toString();
        auto owner = node.getParent().getParent();   // Plugins -> track or Master
        if (owner.hasType (ids::Track))
            refuseFrozen (owner);
        const auto ownerName = owner.hasType (ids::Master) ? juce::String ("Master")
                                                           : owner[ids::name].toString();

        c.host.preservePluginState (id);   // so Undo brings back how it sounds now
        EditStep step (c, "Remove " + name);
        m.removePlugin (node);
        step.finish (true);

        c.host.noteAgentAction ("Agent removed " + name + " from " + ownerName + " (Undo restores it)");
        return Json()
            .set ("changed", true)
            .set ("removedPluginId", id)
            .set ("name", name)
            .set ("trackId", owner.hasType (ids::Master) ? juce::String ("master")
                                                         : owner[ids::id].toString());
    }

    juce::var setPluginEnabled (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "pluginId", "enabled" });
        auto& m = c.model;
        std::optional<ProjectModel::NativeModule> native;
        auto node = resolvePlugin (m, args.string ("pluginId"), native);
        const bool enabled = args.boolean ("enabled");
        const auto name = pluginDisplayName (node, native);
        if (! native)
            if (auto owner = node.getParent().getParent(); owner.hasType (ids::Track))
                refuseFrozen (owner);

        const bool before = native ? ProjectModel::getNativeModuleEnabled (m.master(), *native)
                                   : (bool) node.getProperty (ids::enabled, true);
        EditStep step (c, (enabled ? "Switch on " : "Bypass ") + name);
        if (before != enabled)
        {
            if (native) m.setNativeModuleEnabled (m.master(), *native, enabled);
            else        m.setPluginEnabled (node, enabled);
        }
        const bool changed = step.finish (before != enabled);

        if (changed)
            c.host.noteAgentAction ("Agent " + juce::String (enabled ? "switched on " : "bypassed ") + name);
        return Json()
            .set ("changed", changed)
            .set ("pluginId", args.string ("pluginId").trim())
            .set ("name", name)
            .set ("enabled", enabled);
    }

    juce::var setPluginParameter (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "pluginId", "parameterIndex", "parameterName", "value",
                                      "displayValue" });
        auto& m = c.model;
        const auto pluginId = args.string ("pluginId").trim();
        std::optional<ProjectModel::NativeModule> native;
        const auto node = resolvePlugin (m, pluginId, native);
        const auto pluginName = pluginDisplayName (node, native);
        const auto parameters = liveParameters (c, pluginId, pluginName);
        const int index = findParameterIndex (args, parameters, pluginName);
        const auto before = *std::find_if (parameters.begin(), parameters.end(),
                                           [index] (const ParameterInfo& p) { return p.index == index; });

        // A normalised value, or what the plug-in would accept typed into its
        // own field ("-1.0 dB", "250", "Saw"); the plug-in does the mapping.
        float value = 0.0f;
        if (args.has ("value") == args.has ("displayValue"))
            fail ("Give exactly one of value (normalised 0 to 1) or displayValue (as the plug-in shows it).");
        if (args.has ("value"))
            value = (float) args.number ("value", 0.0, 1.0);
        else
        {
            const auto raw = args.raw ("displayValue");
            if (! (raw.isString() || raw.isInt() || raw.isInt64() || raw.isDouble()))
                fail ("'displayValue' must be a string or a number, for example \"-1.0 dB\".");
            const auto text = raw.toString().trim();
            if (text.isEmpty())
                fail ("'displayValue' must not be empty.");
            const auto mapped = c.parameters->valueForText (pluginId, index, text);
            if (! mapped || ! std::isfinite (*mapped))
            {
                if (! before.valueStrings.isEmpty())
                    fail ("'" + text + "' is not one of " + before.name + "'s choices on '" + pluginName
                          + "': \"" + before.valueStrings.joinIntoString ("\", \"") + "\".");
                fail ("'" + pluginName + "' could not read '" + text + "' as a value for " + before.name
                      + (before.minText.isNotEmpty() ? " (range " + before.minText + " to " + before.maxText + ")"
                                                     : juce::String()) + ". Use value (0 to 1) instead.");
            }
            value = juce::jlimit (0.0f, 1.0f, *mapped);
        }

        EditStep step (c, "Set " + before.name + " on " + pluginName);
        if (std::abs (value - before.value) > 1.0e-7f
            && ! m.undo.perform (new PluginParameterAction (c.parameters, pluginId, index,
                                                            before.value, value)))
            fail ("'" + pluginName + "' did not accept the parameter change.");

        ParameterInfo after = before;
        if (const auto now = c.parameters->getParameters (pluginId))
            for (const auto& p : *now)
                if (p.index == index) after = p;
        // A stepped parameter can snap back to where it was.
        const bool changed = step.finish (std::abs (after.value - before.value) > 1.0e-7f);

        if (changed)
            c.host.noteAgentAction ("Agent set " + before.name + " on " + pluginName + " to " + after.text);
        auto result = Json()
            .set ("changed", changed)
            .set ("pluginId", pluginId)
            .set ("parameterIndex", index)
            .set ("parameterName", before.name)
            .set ("previousValue", rounded (before.value, 4))
            .set ("previousText", before.text)
            .set ("value", rounded (after.value, 4))
            .set ("text", after.text);
        if (after.label.isNotEmpty()) result.set ("unit", after.label);
        if (before.minText.isNotEmpty()) result.set ("minText", before.minText);
        if (before.maxText.isNotEmpty()) result.set ("maxText", before.maxText);
        // Playback follows an automation lane, not the value set here.
        ValueTree owner;
        if (automationLaneFor (c, pluginId, index, owner).isValid()
            && ProjectModel::getTrackAutoMode (owner) != ProjectModel::AutoMode::off)
        {
            result.set ("automated", true);
            result.set ("note", before.name + " is automated on "
                                + (owner.hasType (ids::Master) ? juce::String ("Master") : owner[ids::name].toString())
                                + ", so playback follows the automation (which may already have moved it back). "
                                  "Change it with set_automation or remove it with clear_automation.");
        }
        return result;
    }

    juce::var setPluginProgram (Context& c, const juce::var& arguments)
    {
        const Args args (arguments, { "pluginId", "program" });
        auto& m = c.model;
        const auto pluginId = args.string ("pluginId").trim();
        std::optional<ProjectModel::NativeModule> native;
        const auto node = resolvePlugin (m, pluginId, native);
        const auto pluginName = pluginDisplayName (node, native);
        liveParameters (c, pluginId, pluginName);   // refuses a plug-in that is not loaded

        const auto programs = c.parameters->getPrograms (pluginId);
        if (! programs || programs->names.isEmpty())
            fail ("'" + pluginName + "' offers no factory programs.");

        int index = -1;
        const auto wanted = args.raw ("program");
        if (wanted.isInt() || wanted.isInt64() || wanted.isDouble())
            index = Args::checkedInteger (wanted, "program", 0, programs->names.size() - 1);
        else if (wanted.isString())
        {
            const auto name = wanted.toString().trim();
            for (int i = 0; i < programs->names.size() && index < 0; ++i)
                if (programs->names[i].trim().equalsIgnoreCase (name))
                    index = i;
            if (index < 0)
                fail ("'" + pluginName + "' has no program named '" + name
                      + "'. get_plugin_info lists them.");
        }
        else
            fail ("'program' must be a program index or name.");

        const auto stateBefore = c.parameters->getState (pluginId);
        if (! stateBefore)
            fail ("'" + pluginName + "' cannot report its state, so the change could not be undone.");

        EditStep step (c, "Load " + programs->names[index] + " on " + pluginName);
        if (! m.undo.perform (new PluginProgramAction (c.parameters, pluginId, *stateBefore, index)))
            fail ("'" + pluginName + "' did not load program " + juce::String (index) + ".");
        const auto now = c.parameters->getState (pluginId);
        const bool changed = step.finish (! now || *now != *stateBefore || programs->current != index);

        if (changed)
            c.host.noteAgentAction ("Agent loaded \"" + programs->names[index] + "\" on " + pluginName);
        return Json()
            .set ("changed", changed)
            .set ("pluginId", pluginId)
            .set ("program", index)
            .set ("name", programs->names[index]);
    }
}
