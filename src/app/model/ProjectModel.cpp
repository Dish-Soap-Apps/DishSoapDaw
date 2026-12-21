#include "ProjectModel.h"
#include "Routing.h"
#include "Automation.h"
#include "ChordTrack.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace dishsoap
{
    using juce::ValueTree;

    ProjectModel::ProjectModel()
        : state (makeDefaultProject())
    {
        // The starter track is part of the blank document, not a user action,
        // so it bypasses the UndoManager (passing nullptr = not undoable).
        ValueTree track (ids::Track);
        track.setProperty (ids::id,   newId(),  nullptr);
        track.setProperty (ids::name, "Track 1", nullptr);
        track.setProperty (ids::kind, "audio",  nullptr);
        track.appendChild (ValueTree (ids::Clips), nullptr);
        tracks().appendChild (track, nullptr);
    }

    void ProjectModel::beginUndoStep (const juce::String& name)
    {
        if (undoStepDepth == 0)
            undo.beginNewTransaction (name);
    }

    ProjectModel::ScopedUndoStep::ScopedUndoStep (ProjectModel& m, const juce::String& name)
        : model (m)
    {
        if (model.undoStepDepth++ == 0)
            model.undo.beginNewTransaction (name);
    }

    ProjectModel::ScopedUndoStep::~ScopedUndoStep()
    {
        if (--model.undoStepDepth == 0)
            model.undo.beginNewTransaction();   // whatever comes next is a new step
    }

    ValueTree ProjectModel::makeNativeStrip (bool includeLimiter)
    {
        ValueTree strip (ids::NativeStrip);

        ValueTree eq (ids::NativeEq);
        eq.setProperty (ids::enabled, false, nullptr);
        eq.setProperty (ids::nativeHpHz, 20.0f, nullptr);
        eq.setProperty (ids::nativeLpHz, 20000.0f, nullptr);
        eq.setProperty (ids::outputDb, 0.0f, nullptr);
        constexpr float frequencies[] { 80.0f, 250.0f, 1000.0f, 4000.0f, 12000.0f };
        constexpr const char* types[] { "lowShelf", "peak", "peak", "peak", "highShelf" };
        for (int index = 0; index < 5; ++index)
        {
            ValueTree band (ids::NativeEqBand);
            band.setProperty (ids::id, index, nullptr);
            band.setProperty (ids::frequencyHz, frequencies[index], nullptr);
            band.setProperty (ids::gainDb, 0.0f, nullptr);
            band.setProperty (ids::q, 0.707f, nullptr);
            band.setProperty (ids::filterType, types[index], nullptr);
            eq.appendChild (band, nullptr);
        }
        strip.appendChild (eq, nullptr);

        ValueTree compressor (ids::NativeCompressor);
        compressor.setProperty (ids::enabled, false, nullptr);
        compressor.setProperty (ids::thresholdDb, -18.0f, nullptr);
        compressor.setProperty (ids::ratio, 2.0f, nullptr);
        compressor.setProperty (ids::attackMs, 20.0f, nullptr);
        compressor.setProperty (ids::releaseMs, 150.0f, nullptr);
        compressor.setProperty (ids::kneeDb, 8.0f, nullptr);
        compressor.setProperty (ids::makeupDb, 0.0f, nullptr);
        strip.appendChild (compressor, nullptr);

        if (includeLimiter)
        {
            ValueTree limiter (ids::NativeLimiter);
            limiter.setProperty (ids::enabled, false, nullptr);
            limiter.setProperty (ids::inputGainDb, 0.0f, nullptr);
            limiter.setProperty (ids::ceilingDb, -1.0f, nullptr);
            limiter.setProperty (ids::releaseMs, 150.0f, nullptr);
            strip.appendChild (limiter, nullptr);
        }
        return strip;
    }

    bool ProjectModel::supportsNativeStrip (const ValueTree& owner)
    {
        return owner.isValid() && owner.hasType (ids::Master);
    }

    ValueTree ProjectModel::getNativeStrip (const ValueTree& owner)
    {
        return supportsNativeStrip (owner) ? owner.getChildWithName (ids::NativeStrip)
                                           : ValueTree();
    }

    ValueTree ProjectModel::getNativeModule (const ValueTree& owner, NativeModule module)
    {
        const auto strip = getNativeStrip (owner);
        if (! strip.isValid()) return {};
        const auto type = module == NativeModule::eq ? ids::NativeEq
                        : module == NativeModule::compressor ? ids::NativeCompressor
                                                             : ids::NativeLimiter;
        return strip.getChildWithName (type);
    }

    bool ProjectModel::getNativeModuleEnabled (const ValueTree& owner, NativeModule module)
    {
        const auto node = getNativeModule (owner, module);
        return node.isValid() && (bool) node.getProperty (ids::enabled, false);
    }

    void ProjectModel::setNativeModuleEnabled (ValueTree owner, NativeModule module, bool enabled)
    {
        if (auto node = getNativeModule (owner, module); node.isValid())
            node.setProperty (ids::enabled, enabled, &undo);
    }

    juce::String ProjectModel::nativeParamRef (NativeModule module,
                                                const juce::String& parameterId)
    {
        if (parameterId.isEmpty()) return {};
        const auto moduleId = module == NativeModule::eq ? "eq"
                            : module == NativeModule::compressor ? "compressor"
                                                                 : "limiter";
        return "native_" + juce::String (moduleId) + ":" + parameterId;
    }

    bool ProjectModel::parseNativeParamRef (const juce::String& paramRef,
                                             NativeModule& module,
                                             juce::String& parameterId)
    {
        const auto base = isTrimParamRef (paramRef) ? paramRef.substring (5) : paramRef;
        struct Prefix { const char* text; NativeModule module; };
        for (const auto prefix : { Prefix { "native_eq:", NativeModule::eq },
                                   Prefix { "native_compressor:", NativeModule::compressor },
                                   Prefix { "native_limiter:", NativeModule::limiter } })
            if (base.startsWith (prefix.text))
            {
                parameterId = base.substring (juce::String (prefix.text).length());
                module = prefix.module;
                return parameterId.isNotEmpty();
            }
        parameterId.clear();
        return false;
    }

    void ProjectModel::ensureNativeStrip (ValueTree owner, bool includeLimiter,
                                          juce::UndoManager* undoManager)
    {
        if (! supportsNativeStrip (owner))
            return;

        auto strip = owner.getChildWithName (ids::NativeStrip);
        if (! strip.isValid())
        {
            owner.appendChild (makeNativeStrip (includeLimiter), undoManager);
            return;
        }

        // Hand-edited/early-development files may contain a partial strip.
        // Repair only missing fixed modules; never overwrite authored values.
        const auto defaults = makeNativeStrip (includeLimiter);
        for (const auto module : defaults)
            if (! strip.getChildWithName (module.getType()).isValid())
                strip.appendChild (module.createCopy(), undoManager);
        if (! includeLimiter)
            if (auto limiter = strip.getChildWithName (ids::NativeLimiter); limiter.isValid())
                strip.removeChild (limiter, undoManager);
    }

    void ProjectModel::normalizeNativeStrips()
    {
        ensureNativeStrip (master(), true, nullptr);
    }

    ValueTree ProjectModel::makeDefaultProject()
    {
        ValueTree project (ids::Project);
        project.setProperty (ids::name, "Untitled", nullptr);
        project.setProperty (ids::version, currentSchemaVersion, nullptr);
        project.setProperty (ids::bpm, 120.0, nullptr);   // compatibility mirror of point zero
        project.setProperty (ids::timeSigNum, 4, nullptr);
        project.setProperty (ids::timeSigDen, 4, nullptr);
        // Unity, like any console. (Earlier builds started at -12 dB; the getter
        // keeps that as the fallback so an old file without the value opens as saved.)
        project.setProperty (ids::masterGainDb, 0.0f, nullptr);
        project.setProperty (ids::fillMode, false, nullptr);
        project.appendChild (ValueTree (ids::Tracks), nullptr);
        project.appendChild (ValueTree (ids::ClipSources), nullptr);
        project.appendChild (ValueTree (ids::ClipLauncher), nullptr);   // the playable clip grid
        project.appendChild (ValueTree (ids::Markers), nullptr);
        project.appendChild (ValueTree (ids::Chords), nullptr);
        project.appendChild (ValueTree (ids::Grooves), nullptr);
        project.appendChild (ValueTree (ids::MidiMappings), nullptr);

        ValueTree tempo (ids::TempoMap), tempo0 (ids::TempoPoint);
        tempo0.setProperty (ids::time, 0.0, nullptr);
        tempo0.setProperty (ids::bpm, 120.0, nullptr);
        tempo.appendChild (tempo0, nullptr);
        project.appendChild (tempo, nullptr);

        ValueTree meters (ids::TimeSignatures), meter0 (ids::TimeSignature);
        meter0.setProperty (ids::time, 0.0, nullptr);
        meter0.setProperty (ids::num, 4, nullptr);
        meter0.setProperty (ids::den, 4, nullptr);
        meters.appendChild (meter0, nullptr);
        project.appendChild (meters, nullptr);

        ValueTree keys (ids::KeySignatures), key0 (ids::KeySignature);
        key0.setProperty (ids::time, 0.0, nullptr);
        key0.setProperty (ids::root, 0, nullptr);
        key0.setProperty (ids::mode, 0, nullptr);
        keys.appendChild (key0, nullptr);
        project.appendChild (keys, nullptr);

        ValueTree masterNode (ids::Master);
        masterNode.setProperty (ids::name, "Master", nullptr);
        masterNode.appendChild (makeNativeStrip (true), nullptr);
        project.appendChild (masterNode, nullptr);
        return project;
    }

    // ── Edits ───────────────────────────────────────────────────────────────────
    void ProjectModel::setFillMode (bool enabled)
    {
        state.setProperty (ids::fillMode, enabled, &undo);
    }

    ProjectMetadata ProjectModel::getProjectMetadata() const
    {
        return { state[ids::title].toString(), state[ids::artist].toString(),
                 state[ids::isrc].toString() };
    }

    juce::String ProjectModel::normalizeIsrc (juce::String text)
    {
        juce::String normalized;
        for (const auto character : text.toUpperCase())
            if ((character >= 'A' && character <= 'Z')
                || (character >= '0' && character <= '9'))
                normalized += character;
        return normalized;
    }

    bool ProjectModel::isValidIsrc (const juce::String& normalized)
    {
        if (normalized.isEmpty())
            return true;
        if (normalized.length() != 12)
            return false;
        for (const auto character : normalized)
            if (! ((character >= 'A' && character <= 'Z')
                   || (character >= '0' && character <= '9')))
                return false;
        return normalized == normalized.toUpperCase();
    }

    void ProjectModel::setProjectMetadata (const ProjectMetadata& metadata)
    {
        const ProjectMetadata cleaned { metadata.title.trim(), metadata.artist.trim(),
                                        normalizeIsrc (metadata.isrc) };
        if (! isValidIsrc (cleaned.isrc) || cleaned == getProjectMetadata())
            return;

        beginUndoStep ("Edit project metadata");
        auto setOrRemove = [this] (const juce::Identifier& property, const juce::String& value)
        {
            if (value.isEmpty()) state.removeProperty (property, &undo);
            else                 state.setProperty (property, value, &undo);
        };
        setOrRemove (ids::title, cleaned.title);
        setOrRemove (ids::artist, cleaned.artist);
        setOrRemove (ids::isrc, cleaned.isrc);
    }

    ValueTree ProjectModel::addTrack (const juce::String& name, const juce::String& kind)
    {
        ValueTree track (ids::Track);
        track.setProperty (ids::id,   newId(), &undo);
        track.setProperty (ids::name, name,    &undo);
        track.setProperty (ids::kind, kind,    &undo);
        track.appendChild (ValueTree (ids::Clips), &undo);
        tracks().appendChild (track, &undo);
        return track;
    }

    ValueTree ProjectModel::addAudioTrack  (const juce::String& name) { return addTrack (name, "audio");  }
    ValueTree ProjectModel::addBusTrack    (const juce::String& name) { return addTrack (name, "bus");    }
    ValueTree ProjectModel::addReturnTrack (const juce::String& name) { return addTrack (name, "return"); }
    ValueTree ProjectModel::addVcaTrack    (const juce::String& name) { return addTrack (name, "vca");    }
    ValueTree ProjectModel::addFolderTrack (const juce::String& name) { return addTrack (name, "folder"); }

    bool ProjectModel::canSetTrackFolder (const ValueTree& track,
                                           const juce::String& folderTrackId) const
    {
        if (! track.isValid() || track.getParent() != tracks())
            return false;
        if (folderTrackId.isEmpty())
            return true;

        auto folder = getTrackById (folderTrackId);
        if (! folder.isValid() || folder[ids::kind].toString() != "folder")
            return false;

        // Nested folders are useful, but a parent chain must never be able to
        // reach the track being assigned. Bound the walk by the track count so
        // malformed hand-edited projects cannot loop forever.
        for (int remaining = tracks().getNumChildren(); folder.isValid() && remaining-- > 0;)
        {
            if (folder == track)
                return false;
            const auto parentId = getTrackFolder (folder);
            folder = parentId.isEmpty() ? ValueTree() : getTrackById (parentId);
        }
        return ! folder.isValid();
    }

    bool ProjectModel::setTrackFolder (ValueTree track, const juce::String& folderTrackId)
    {
        if (! canSetTrackFolder (track, folderTrackId))
            return false;
        if (folderTrackId.isEmpty()) track.removeProperty (ids::folderRef, &undo);
        else                         track.setProperty (ids::folderRef, folderTrackId, &undo);
        return true;
    }

    void ProjectModel::setTrackAutoMode (ValueTree track, AutoMode mode)
    {
        // Read is the default and is stored as ABSENT, so projects that never
        // touch this look on disk exactly as they did.
        if (mode == AutoMode::read) track.removeProperty (ids::autoMode, &undo);
        else                        track.setProperty (ids::autoMode,
                                                       autoModeName (mode).toLowerCase(), &undo);
    }

    void ProjectModel::setTrackPfl (ValueTree track, bool on)
    {
        if (on) track.setProperty (ids::pfl, true, &undo);
        else    track.removeProperty (ids::pfl, &undo);
    }

    void ProjectModel::setTrackVca (ValueTree track, const juce::String& vcaTrackId)
    {
        // A VCA controlling a VCA is a chain we do not need and would have to
        // guard against cycles for; refuse it rather than half-support it.
        if (track[ids::kind].toString() == "vca")
            return;

        if (vcaTrackId.isEmpty())
        {
            track.removeProperty (ids::vcaRef, &undo);
            return;
        }

        // Only an actual VCA may control level. This also guarantees that a
        // visual-only folder can never become an accidental gain controller in
        // a hand-edited project or through a future caller that bypasses the UI.
        const auto controller = getTrackById (vcaTrackId);
        if (controller.isValid() && controller[ids::kind].toString() == "vca")
            track.setProperty (ids::vcaRef, vcaTrackId, &undo);
    }

    void ProjectModel::moveTrack (int fromIndex, int toIndex)
    {
        auto t = tracks();
        const int n = t.getNumChildren();
        if (fromIndex < 0 || fromIndex >= n || toIndex < 0 || toIndex >= n
            || fromIndex == toIndex)
            return;
        t.moveChild (fromIndex, toIndex, &undo);
    }

    ValueTree ProjectModel::duplicateTrack (const ValueTree& track)
    {
        const int sourceIndex = tracks().indexOf (track);
        if (sourceIndex < 0)
            return {};

        auto copy = track.createCopy();
        copy.setProperty (ids::id, newId(), nullptr);
        copy.setProperty (ids::name, track[ids::name].toString() + " copy", nullptr);

        // A duplicated track is independent content, not a linked-clone gesture.
        // Clone each distinct Source once, then preserve any intentional links
        // between clips/takes inside the duplicated track by reusing that clone.
        std::map<juce::String, juce::String> sourceIds;
        auto cloneSource = [&] (const juce::String& oldId)
        {
            if (const auto found = sourceIds.find (oldId); found != sourceIds.end())
                return found->second;

            auto source = getSourceById (oldId);
            if (! source.isValid())
                return oldId;

            auto sourceCopy = source.createCopy();
            const auto freshId = newId();
            sourceCopy.setProperty (ids::id, freshId, nullptr);
            sources().appendChild (sourceCopy, &undo);
            sourceIds.emplace (oldId, freshId);
            return freshId;
        };

        std::function<void (ValueTree)> rewriteSourceRefs = [&] (ValueTree node)
        {
            if (node.hasProperty (ids::contentRef))
                node.setProperty (ids::contentRef,
                                  cloneSource (node[ids::contentRef].toString()), nullptr);
            for (auto child : node)
                rewriteSourceRefs (child);
        };
        rewriteSourceRefs (copy);

        std::map<juce::String, juce::String> pluginIds;
        std::function<void (ValueTree)> regenerate = [&] (ValueTree node)
        {
            if (node.hasType (ids::Plugin))
            {
                const auto oldId = node[ids::id].toString();
                const auto freshId = newId();
                if (oldId.isNotEmpty()) pluginIds[oldId] = freshId;
                node.setProperty (ids::id, freshId, nullptr);
            }
            else if (node.hasType (ids::Clip) || node.hasType (ids::Modulator))
                node.setProperty (ids::id, newId(), nullptr);
            for (auto child : node)
                regenerate (child);
        };
        regenerate (copy);

        std::function<void (ValueTree)> rewritePluginRefs = [&] (ValueTree node)
        {
            if (node.hasProperty (ids::paramRef))
            {
                auto ref = node[ids::paramRef].toString();
                const bool trim = isTrimParamRef (ref);
                auto base = trim ? ref.substring (5) : ref;
                if (base.startsWith ("pl_"))
                    for (const auto& [oldId, freshId] : pluginIds)
                    {
                        const auto prefix = "pl_" + oldId + "_";
                        if (base.startsWith (prefix))
                        {
                            base = "pl_" + freshId + "_" + base.substring (prefix.length());
                            node.setProperty (ids::paramRef,
                                              trim ? trimParamRef (base) : base, nullptr);
                            break;
                        }
                    }
            }
            for (auto child : node)
                rewritePluginRefs (child);
        };
        rewritePluginRefs (copy);

        tracks().addChild (copy, juce::jmin (sourceIndex + 1, tracks().getNumChildren()), &undo);

        // Launcher cells are the session-side content of the same track. Copy
        // them into the new column and feed them through the same Source map so
        // links shared between an arrangement clip and a cell remain shared only
        // within the duplicated track.
        std::vector<ValueTree> launcherCopies;
        for (const auto slot : clipLauncher())
            if (slot[ids::trackRef].toString() == track[ids::id].toString())
            {
                auto slotCopy = slot.createCopy();
                slotCopy.setProperty (ids::id, newId(), nullptr);
                slotCopy.setProperty (ids::trackRef, copy[ids::id], nullptr);
                if (slotCopy.hasProperty (ids::contentRef))
                    slotCopy.setProperty (
                        ids::contentRef,
                        cloneSource (slotCopy[ids::contentRef].toString()), nullptr);
                launcherCopies.push_back (std::move (slotCopy));
            }
        for (auto& slotCopy : launcherCopies)
            clipLauncher().appendChild (slotCopy, &undo);
        return copy;
    }

    void ProjectModel::removeTrack (ValueTree track)
    {
        auto list = tracks();
        if (! track.isValid() || track.getParent() != list || list.getNumChildren() <= 1)
            return;   // nothing to do, or it is the last track

        const auto goingId = track[ids::id].toString();
        const auto parentFolderId = getTrackFolder (track);
        std::set<juce::String> possibleOrphanSources;
        std::function<void (ValueTree)> collectSourceRefs = [&] (ValueTree node)
        {
            if (node.hasProperty (ids::contentRef))
                possibleOrphanSources.insert (node[ids::contentRef].toString());
            for (auto child : node)
                collectSourceRefs (child);
        };
        collectSourceRefs (track);
        std::vector<juce::String> goingPluginIds;
        for (const auto plugin : getPlugins (track))
            goingPluginIds.push_back (plugin[ids::id].toString());
        std::vector<juce::String> goingMacroIds;
        for (const auto mod : getModulators (track))
            goingMacroIds.push_back (mod[ids::id].toString());

        // Clips first, through removeClip, so orphaned Sources are collected
        // exactly the way a manual delete would collect them.
        if (auto clips = track.getChildWithName (ids::Clips); clips.isValid())
            for (int i = clips.getNumChildren(); --i >= 0;)
                removeClip (clips.getChild (i));

        // Anything ELSE that referenced this track has to be cleaned up in the
        // same transaction, or the project is left pointing at a ghost.
        for (auto other : list)
        {
            if (other == track)
                continue;

            // A track routed INTO this one falls back to master rather than
            // being left feeding nothing (silently inaudible is the worst
            // possible outcome of deleting a different track).
            if (other[ids::output].toString() == goingId)
                other.setProperty (ids::output, juce::String(), &undo);

            if (other[ids::recordSource].toString() == goingId)
                other.removeProperty (ids::recordSource, &undo);

            // Removing a folder promotes its immediate children one level;
            // deleting an organiser must never delete or reroute their audio.
            if (getTrackFolder (other) == goingId)
            {
                if (parentFolderId.isNotEmpty())
                    other.setProperty (ids::folderRef, parentFolderId, &undo);
                else
                    other.removeProperty (ids::folderRef, &undo);
            }

            if (auto sends = other.getChildWithName (ids::Sends); sends.isValid())
                for (int i = sends.getNumChildren(); --i >= 0;)
                    if (sends.getChild (i)[ids::dest].toString() == goingId)
                        sends.removeChild (i, &undo);

            if (auto plugins = getPlugins (other); plugins.isValid())
                for (auto plugin : plugins)
                    if (getPluginSidechain (plugin) == goingId)
                        plugin.removeProperty (ids::sidechain, &undo);

            if (std::find (goingPluginIds.begin(), goingPluginIds.end(),
                           getTrackPluginRef (other)) != goingPluginIds.end())
            {
                other.removeProperty (ids::pluginRef, &undo);
                other.removeProperty (ids::pluginBus, &undo);
            }
        }

        // Launcher slots live in their own list keyed by track id.
        if (auto launcher = state.getChildWithName (ids::ClipLauncher); launcher.isValid())
            for (int i = launcher.getNumChildren(); --i >= 0;)
                if (launcher.getChild (i)[ids::trackRef].toString() == goingId)
                {
                    possibleOrphanSources.insert (
                        launcher.getChild (i)[ids::contentRef].toString());
                    launcher.removeChild (i, &undo);
                }

        if (auto mappings = getMidiMappings (state); mappings.isValid())
            for (int i = mappings.getNumChildren(); --i >= 0;)
            {
                const auto mapping = mappings.getChild (i);
                const auto target = mapping[ids::targetId].toString();
                if (std::find (goingPluginIds.begin(), goingPluginIds.end(), target)
                        != goingPluginIds.end()
                    || std::find (goingMacroIds.begin(), goingMacroIds.end(), target)
                        != goingMacroIds.end())
                    mappings.removeChild (i, &undo);
            }

        list.removeChild (track, &undo);

        // Takes, frozen clips and launcher slots disappear with the track but do
        // not pass through removeClip(). Collect their Sources after every owner
        // is gone so hidden MIDI/audio data cannot linger in saved projects.
        for (const auto& sourceId : possibleOrphanSources)
            if (sourceId.isNotEmpty() && countSourceRefs (sourceId) == 0)
                if (auto source = getSourceById (sourceId); source.isValid())
                    sources().removeChild (source, &undo);
    }

    ValueTree ProjectModel::captureStripState (const ValueTree& track)
    {
        ValueTree strip ("StripPreset");
        if (! track.isValid())
            return strip;

        for (auto prop : { &ids::gainDb, &ids::pan, &ids::panLeft, &ids::panRight,
                           &ids::panMode, &ids::trimDb, &ids::polarity, &ids::hpHz })
            if (track.hasProperty (*prop))
                strip.setProperty (*prop, track.getProperty (*prop), nullptr);

        // The chain is copied deep, with each plugin's state blob as saved -
        // so a preset recalls the plugins SOUNDING as they did, not merely
        // present with default settings.
        if (auto plugs = getPlugins (track); plugs.isValid())
            strip.addChild (plugs.createCopy(), -1, nullptr);
        return strip;
    }

    void ProjectModel::applyStripState (ValueTree track, const ValueTree& strip)
    {
        if (! track.isValid() || ! strip.isValid())
            return;

        beginUndoStep ("Load channel strip");

        // Properties the preset does not mention are RESET to their defaults,
        // not left over from whatever was on the track before - a recalled
        // strip must sound the same wherever you load it.
        track.setProperty (ids::gainDb,   (float)  strip.getProperty (ids::gainDb,   0.0f),  &undo);
        track.setProperty (ids::pan,      (float)  strip.getProperty (ids::pan,      0.0f),  &undo);
        if (strip.hasProperty (ids::panLeft))
            track.setProperty (ids::panLeft, (float) strip[ids::panLeft], &undo);
        else
            track.removeProperty (ids::panLeft, &undo);
        if (strip.hasProperty (ids::panRight))
            track.setProperty (ids::panRight, (float) strip[ids::panRight], &undo);
        else
            track.removeProperty (ids::panRight, &undo);
        const auto panMode = strip.getProperty (ids::panMode).toString();
        if (panMode.isNotEmpty()) track.setProperty (ids::panMode, panMode, &undo);
        else                      track.removeProperty (ids::panMode, &undo);
        track.setProperty (ids::trimDb,   (float)  strip.getProperty (ids::trimDb,   0.0f),  &undo);
        track.setProperty (ids::polarity, (bool)   strip.getProperty (ids::polarity, false), &undo);
        track.setProperty (ids::hpHz,     (float)  strip.getProperty (ids::hpHz,     0.0f),  &undo);

        if (auto existing = getPlugins (track); existing.isValid())
            track.removeChild (existing, &undo);

        if (auto plugs = strip.getChildWithName (ids::Plugins); plugs.isValid())
        {
            // Fresh ids: two tracks carrying the same strip preset must not
            // share plugin node ids, or the host would hand them one instance.
            auto copy = plugs.createCopy();
            for (auto node : copy)
                node.setProperty (ids::id, juce::Uuid().toDashedString(), nullptr);
            track.addChild (copy, -1, &undo);
        }
    }

    void ProjectModel::setTrackName (juce::ValueTree track, const juce::String& name)
    {
        if (track.isValid())
            track.setProperty (ids::name, name, &undo);
    }

    ValueTree ProjectModel::addMidiTrack (const juce::String& name)
    {
        auto track = addTrack (name, "midi");
        track.setProperty (ids::editorMode, "piano", &undo);

        // A friendly default drum map (GM-flavoured) so drum mode is useful
        // the first time it's opened.
        ValueTree map (ids::DrumMap);
        static const std::pair<int, const char*> defaults[] = {
            { 36, "Kick" }, { 38, "Snare" }, { 39, "Clap" }, { 42, "Closed Hat" },
            { 46, "Open Hat" }, { 45, "Low Tom" }, { 50, "High Tom" }, { 49, "Crash" },
        };
        for (auto [noteNum, padName] : defaults)
        {
            ValueTree pad (ids::Pad);
            pad.setProperty (ids::note, noteNum, nullptr);
            pad.setProperty (ids::name, padName, nullptr);
            map.appendChild (pad, nullptr);
        }
        track.appendChild (map, &undo);
        return track;
    }

    void ProjectModel::newFromTemplate (const juce::String& templateId)
    {
        // This is a document boundary, not an edit inside the old project. Keep
        // the root ValueTree object so long-lived UI listeners remain attached,
        // but replace every property/container and discard the old undo graph.
        undo.clearUndoHistory();
        state.copyPropertiesAndChildrenFrom (makeDefaultProject(), nullptr);

        if (templateId == "electronic")
        {
            // All MIDI → audible immediately through the engine's built-in synth.
            setEditorMode (addMidiTrack ("Drums"), "drum");
            addMidiTrack ("Bass");
            addMidiTrack ("Lead");
        }
        else if (templateId == "band")
        {
            addAudioTrack ("Drums");
            addAudioTrack ("Bass");
            addAudioTrack ("Guitar");
            addAudioTrack ("Vocals");
        }
        else if (templateId == "podcast")
        {
            addAudioTrack ("Host");
            addAudioTrack ("Guest");
        }
        else   // "blank" / anything else
        {
            addAudioTrack ("Audio 1");
        }

        // addTrack uses the model UndoManager for ordinary editing. A freshly
        // created document must not be able to Undo back into the previous one.
        undo.clearUndoHistory();
    }

    // ── MIDI content ────────────────────────────────────────────────────────────
    juce::String ProjectModel::addMidiSource()
    {
        ValueTree source (ids::Source);
        const auto sourceId = newId();
        source.setProperty (ids::id,   sourceId, &undo);
        source.setProperty (ids::type, "midi",   &undo);
        source.setProperty (ids::name, "MIDI",   &undo);
        source.appendChild (ValueTree (ids::Notes), &undo);
        source.appendChild (ValueTree (ids::Controllers), &undo);   // CC / pitch-bend / aftertouch
        sources().appendChild (source, &undo);
        return sourceId;
    }

    ValueTree ProjectModel::addSliceTriggerTrack (
        const juce::String& sourceName, double clipStart, double clipLength,
        const std::vector<sliceplan::Segment>& segments,
        const juce::StringArray& padNames, bool withClip)
    {
        if (segments.empty() || clipLength <= 0.0)
            return {};

        auto track = addMidiTrack (sourceName + " Slices");
        setEditorMode (track, "drum");

        // Replace the generic GM map with one labelled pad per generated zone.
        if (auto map = getDrumMap (track); map.isValid())
            while (map.getNumChildren() > 0)
                removePad (map.getChild (0));

        for (size_t i = 0; i < segments.size(); ++i)
            addPad (track, segments[i].midiNote,
                    juce::isPositiveAndBelow ((int) i, padNames.size())
                        ? padNames[(int) i] : "Slice " + juce::String ((int) i + 1));

        if (withClip)
            addSliceTriggerClip (track, sourceName + " Slices", clipStart, clipLength, segments);
        return track;
    }

    ValueTree ProjectModel::addSliceTriggerClip (ValueTree track, const juce::String& clipName,
                                                 double clipStart, double clipLength,
                                                 const std::vector<sliceplan::Segment>& segments)
    {
        if (! track.hasType (ids::Track) || segments.empty() || clipLength <= 0.0)
            return {};

        const auto sourceId = addMidiSource();
        auto source = getSourceById (sourceId);
        const double clipStartQ = secondsToBeats (clipStart);
        for (const auto& segment : segments)
        {
            const double startQ = secondsToBeats (clipStart + segment.startSeconds)
                                - clipStartQ;
            const double endQ = secondsToBeats (clipStart + segment.startSeconds
                                                 + segment.lengthSeconds)
                              - clipStartQ;
            addNoteBeats (source, segment.midiNote, startQ,
                          juce::jmax (1.0e-4, endQ - startQ), 1.0f);
        }
        return addClip (track, sourceId, clipStart, clipLength, clipName);
    }

    void ProjectModel::labelDrumPads (ValueTree track,
                                      const std::vector<std::pair<int, juce::String>>& notesAndNames)
    {
        auto map = getDrumMap (track);
        if (! map.isValid())
            return;
        for (const auto& [note, padName] : notesAndNames)
        {
            ValueTree pad;
            for (auto candidate : map)
                if ((int) candidate[ids::note] == note) { pad = candidate; break; }
            if (pad.isValid())
                setPadName (pad, padName);
            else
                addPad (track, note, padName);
        }
    }

    juce::Array<ValueTree> ProjectModel::sliceAudioClipToNewTracks (
        ValueTree audioClip, const std::vector<sliceplan::Segment>& segments)
    {
        juce::Array<ValueTree> createdTracks;
        auto sourceTrack = trackForClip (audioClip);
        auto source = getSourceById (audioClip.getProperty (ids::contentRef).toString());
        if (! audioClip.hasType (ids::Clip) || ! sourceTrack.isValid()
            || sourceTrack[ids::kind].toString() != "audio"
            || ! source.isValid() || source[ids::type].toString() != "audio"
            || segments.size() < 2)
            return createdTracks;

        beginUndoStep ("Slice clip to new tracks");
        const int sourceTrackIndex = tracks().indexOf (sourceTrack);
        const double clipStart = clipStartSeconds (audioClip);
        const auto baseName = audioClip.getProperty (ids::name, "Audio").toString();
        const double originalFadeIn = clipFadeInSeconds (audioClip);
        const double originalFadeOut = clipFadeOutSeconds (audioClip);

        for (size_t i = 0; i < segments.size(); ++i)
        {
            const auto& part = segments[i];
            if (part.lengthSeconds <= 0.0)
                continue;

            auto track = addAudioTrack (baseName + juce::String::fromUTF8 (" · Slice ")
                                        + juce::String ((int) i + 1).paddedLeft ('0', 2));

            // The new lanes inherit the source lane's static balance/routing,
            // but deliberately not its inserts: cloning live processors for
            // every transient would multiply CPU and change plugin identity.
            for (const auto* property : { &ids::colour, &ids::gainDb, &ids::pan,
                                          &ids::panLeft, &ids::panRight, &ids::panMode,
                                          &ids::trimDb, &ids::polarity, &ids::hpHz,
                                          &ids::trackDelayMs, &ids::folderRef, &ids::vcaRef,
                                          &ids::output })
                if (sourceTrack.hasProperty (*property))
                    track.setProperty (*property, sourceTrack[*property], &undo);
            if (auto sends = sourceTrack.getChildWithName (ids::Sends); sends.isValid())
                track.appendChild (sends.createCopy(), &undo);

            const int current = tracks().indexOf (track);
            const int target = juce::jmin (tracks().getNumChildren() - 1,
                                           sourceTrackIndex + 1 + (int) createdTracks.size());
            moveTrack (current, target);

            auto slice = audioClip.createCopy();
            slice.setProperty (ids::id, newId(), nullptr);
            slice.setProperty (ids::name, baseName + " " + juce::String ((int) i + 1), nullptr);
            slice.removeProperty (ids::loopLength, nullptr);
            const double sliceOffsetQ = secondsToBeats (clipStart + part.startSeconds)
                                      - (double) audioClip.getProperty (ids::start, 0.0);
            shiftClipAutomationPoints (slice, -sliceOffsetQ, nullptr);
            setClipStartSeconds (slice, clipStart + part.startSeconds, nullptr);
            setClipLengthSeconds (slice, part.lengthSeconds, nullptr);
            setClipOffsetSeconds (slice,
                clipSourceOffsetAtOutput (audioClip, part.startSeconds), nullptr);
            setClipFadeInSeconds (slice,
                i == 0 ? juce::jmin (originalFadeIn, part.lengthSeconds) : 0.0, nullptr);
            setClipFadeOutSeconds (slice,
                i + 1 == segments.size()
                    ? juce::jmin (originalFadeOut, part.lengthSeconds) : 0.0, nullptr);
            slice.removeProperty (ids::autoFadeIn, nullptr);
            slice.removeProperty (ids::autoFadeOut, nullptr);
            track.getChildWithName (ids::Clips).appendChild (slice, &undo);
            createdTracks.add (track);
        }

        if (createdTracks.size() >= 2)
            removeClip (audioClip);
        return createdTracks;
    }

    ValueTree ProjectModel::splitNote (ValueTree note, double atSeconds)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return {};

        const double s = noteStartSeconds (note);
        const double l = noteLengthSeconds (note);
        if (atSeconds <= s + 1.0e-6 || atSeconds >= s + l - 1.0e-6)
            return {};   // at/outside an edge: nothing to split

        auto notesList = note.getParent();
        const double oldStartQ = (double) note.getProperty (ids::start, 0.0);
        const double oldLengthQ = (double) note.getProperty (ids::length, 0.0);
        const double leftLengthQ = music::TempoMap (getBpm()).toQuarters (atSeconds - s);

        // Deep-copy first, so channel/probability/ratchet and every expression
        // dimension survive. Then slice the note-local expression time domain.
        auto right = note.createCopy();
        right.setProperty (ids::start, oldStartQ + leftLengthQ, nullptr);
        right.setProperty (ids::length, juce::jmax (1.0e-4, oldLengthQ - leftLengthQ), nullptr);
        for (auto lane : getNoteExpressions (right))
            for (int i = lane.getNumChildren(); --i >= 0;)
            {
                auto point = lane.getChild (i);
                const double offset = (double) point.getProperty (ids::time, 0.0);
                if (offset < leftLengthQ - 1.0e-9)
                    lane.removeChild (i, nullptr);
                else
                    point.setProperty (ids::time, offset - leftLengthQ, nullptr);
            }

        for (auto lane : getNoteExpressions (note))
            for (int i = lane.getNumChildren(); --i >= 0;)
                if ((double) lane.getChild (i).getProperty (ids::time, 0.0)
                    > leftLengthQ + 1.0e-9)
                    lane.removeChild (i, &undo);

        note.setProperty (ids::length, leftLengthQ, &undo);
        notesList.appendChild (right, &undo);
        return right;
    }

    void ProjectModel::glueNotes (const juce::Array<ValueTree>& notesToGlue)
    {
        struct SourcePitchGroup
        {
            ValueTree notesList;
            int pitch = 0;
            int channel = 1;
            std::vector<ValueTree> notes;
        };
        std::vector<SourcePitchGroup> groups;
        for (const auto& n : notesToGlue)
            if (n.isValid() && n.getParent().isValid())
            {
                const auto notesList = n.getParent();
                const int pitch = (int) n[ids::note];
                const int channel = getNoteChannel (n);
                auto group = std::find_if (groups.begin(), groups.end(),
                    [&] (const SourcePitchGroup& candidate)
                    {
                        return candidate.notesList == notesList
                            && candidate.pitch == pitch
                            && candidate.channel == channel;
                    });
                if (group == groups.end())
                {
                    groups.push_back ({ notesList, pitch, channel, {} });
                    group = std::prev (groups.end());
                }
                group->notes.push_back (n);
            }

        for (auto& group : groups)
        {
            auto& ns = group.notes;
            if (ns.size() < 2)
                continue;

            ValueTree keeper;
            double minStart = std::numeric_limits<double>::max();
            double maxEnd   = 0.0;
            for (auto& n : ns)
            {
                const double s = noteStartSeconds (n);
                const double e = s + noteLengthSeconds (n);
                if (s < minStart) { minStart = s; keeper = n; }
                if (e > maxEnd)   maxEnd = e;
            }

            struct ExpressionCopy { juce::String dimension; double offset; float value; float curve; };
            std::vector<ExpressionCopy> expressionCopies;
            const double keeperStartQ = (double) keeper.getProperty (ids::start, 0.0);
            for (auto& n : ns)
            {
                if (n == keeper) continue;
                const double shiftQ = (double) n.getProperty (ids::start, 0.0) - keeperStartQ;
                for (auto lane : getNoteExpressions (n))
                    for (auto point : lane)
                        expressionCopies.push_back ({ lane[ids::paramRef].toString(),
                            shiftQ + (double) point.getProperty (ids::time, 0.0),
                            (float) point.getProperty (ids::value, 0.0f),
                            (float) point.getProperty (ids::curve, 0.0f) });
            }

            for (auto& n : ns)
                if (n != keeper)
                    removeNote (n);
            resizeNote (keeper, maxEnd - minStart);
            for (const auto& copy : expressionCopies)
            {
                auto point = addNoteExpressionPoint (
                    keeper, copy.dimension, copy.offset, copy.value);
                if (copy.curve != 0.0f)
                    point.setProperty (ids::curve, copy.curve, &undo);
            }
        }
    }

    void ProjectModel::clearNotesInRange (ValueTree midiSource,
                                          double startSeconds, double endSeconds)
    {
        if (endSeconds <= startSeconds) return;
        auto list = getNotes (midiSource);
        for (int i = list.getNumChildren(); --i >= 0;)
        {
            auto note = list.getChild (i);
            const double s = noteStartSeconds (note);
            const double e = s + noteLengthSeconds (note);
            if (s >= startSeconds && s < endSeconds)
                removeNote (note);
            else if (s < startSeconds && e > startSeconds)
                resizeNote (note, startSeconds - s);   // truncate at the punch-in
        }
    }

    void ProjectModel::clearLanePointsInRange (ValueTree lane,
                                               double startSeconds, double endSeconds)
    {
        if (! lane.hasType (ids::Lane) || ! lane.isAChildOf (state)
            || endSeconds <= startSeconds)
            return;
        for (int i = lane.getNumChildren(); --i >= 0;)
        {
            auto pt = lane.getChild (i);
            const double t = pointTimeSeconds (pt);
            if (t >= startSeconds && t < endSeconds)
                removeAutomationPoint (pt);
        }
    }

    ValueTree ProjectModel::getNotes (const ValueTree& midiSource)
    {
        return midiSource.getChildWithName (ids::Notes);
    }

    int ProjectModel::getDrumVariationCount (const ValueTree& midiSource)
    {
        if (! midiSource.isValid())
            return 0;
        const auto patterns = midiSource.getChildWithName (ids::DrumPatterns);
        return 1 + (patterns.isValid() ? patterns.getNumChildren() : 0);
    }

    ValueTree ProjectModel::getDrumVariation (const ValueTree& midiSource,
                                               int variationIndex)
    {
        if (! midiSource.isValid())
            return {};
        if (variationIndex <= 0)
            return midiSource;
        const auto patterns = midiSource.getChildWithName (ids::DrumPatterns);
        return patterns.isValid() && juce::isPositiveAndBelow (
                   variationIndex - 1, patterns.getNumChildren())
            ? patterns.getChild (variationIndex - 1) : midiSource;
    }

    ValueTree ProjectModel::addDrumVariation (ValueTree midiSource,
                                               int copyFromVariation)
    {
        if (! midiSource.isValid() || ! midiSource.isAChildOf (state)
            || midiSource[ids::type].toString() != "midi"
            || getDrumVariationCount (midiSource) >= 8)
            return {};

        auto patterns = midiSource.getChildWithName (ids::DrumPatterns);
        if (! patterns.isValid())
        {
            patterns = ValueTree (ids::DrumPatterns);
            midiSource.appendChild (patterns, &undo);
        }

        const auto from = getDrumVariation (midiSource, copyFromVariation);
        ValueTree pattern (ids::DrumPattern);
        pattern.setProperty (ids::name,
                             "Variation " + juce::String::charToString (
                                 (juce::juce_wchar) ('A' + getDrumVariationCount (midiSource))),
                             nullptr);
        if (auto sourceNotes = getNotes (from); sourceNotes.isValid())
            pattern.appendChild (sourceNotes.createCopy(), nullptr);
        else
            pattern.appendChild (ValueTree (ids::Notes), nullptr);
        patterns.appendChild (pattern, &undo);
        return pattern;
    }

    std::vector<int> ProjectModel::getDrumPatternChain (const ValueTree& clip) const
    {
        std::vector<int> result;
        const auto source = getSourceById (clip[ids::contentRef]);
        const int count = juce::jmax (1, getDrumVariationCount (source));
        const auto tokens = juce::StringArray::fromTokens (
            clip.getProperty (ids::patternChain).toString(), ",", {});
        for (const auto& token : tokens)
        {
            if ((int) result.size() >= 64)
                break;
            const auto trimmed = token.trim();
            if (trimmed.isEmpty() || ! trimmed.containsOnly ("0123456789"))
                continue;
            const int value = trimmed.getIntValue();
            if (value >= 0 && value < count)
                result.push_back (value);
        }
        if (result.empty())
            result.push_back (0);
        return result;
    }

    void ProjectModel::setDrumPatternChain (ValueTree clip,
                                             const std::vector<int>& chain)
    {
        if ((! clip.hasType (ids::Clip) && ! clip.hasType (ids::LauncherSlot))
            || ! clip.isAChildOf (state))
            return;

        const auto source = getSourceById (clip[ids::contentRef]);
        const int count = juce::jmax (1, getDrumVariationCount (source));
        juce::StringArray values;
        for (const int value : chain)
        {
            if (values.size() >= 64)
                break;
            if (value >= 0 && value < count)
                values.add (juce::String (value));
        }
        if (values.isEmpty())
            values.add ("0");

        const auto encoded = values.joinIntoString (",");
        if (encoded == "0")
            clip.removeProperty (ids::patternChain, &undo);
        else
            clip.setProperty (ids::patternChain, encoded, &undo);
    }

    int ProjectModel::getDrumPatternEdit (const ValueTree& clip) const
    {
        const auto source = getSourceById (clip[ids::contentRef]);
        return juce::jlimit (0, juce::jmax (0, getDrumVariationCount (source) - 1),
                            (int) clip.getProperty (ids::patternEdit, 0));
    }

    void ProjectModel::setDrumPatternEdit (ValueTree clip, int variationIndex)
    {
        if ((! clip.hasType (ids::Clip) && ! clip.hasType (ids::LauncherSlot))
            || ! clip.isAChildOf (state))
            return;

        const auto source = getSourceById (clip[ids::contentRef]);
        const int selected = juce::jlimit (
            0, juce::jmax (0, getDrumVariationCount (source) - 1), variationIndex);
        if (selected == 0)
            clip.removeProperty (ids::patternEdit, &undo);
        else
            clip.setProperty (ids::patternEdit, selected, &undo);
    }

    void ProjectModel::removeDrumVariation (ValueTree midiSource,
                                             int variationIndex)
    {
        if (! midiSource.isValid() || ! midiSource.isAChildOf (state)
            || midiSource[ids::type].toString() != "midi")
            return;

        auto patterns = midiSource.getChildWithName (ids::DrumPatterns);
        if (! patterns.isValid() || variationIndex <= 0
            || variationIndex > patterns.getNumChildren())
            return;   // variation A is the legacy Source and cannot be removed

        // Every clone that references this Source keeps a valid sequence. A
        // removed entry disappears; later indices shift down with the bank.
        const auto sourceId = midiSource[ids::id].toString();
        std::function<void (ValueTree)> repair = [&] (ValueTree node)
        {
            if ((node.hasType (ids::Clip) || node.hasType (ids::LauncherSlot))
                && node[ids::contentRef].toString() == sourceId)
            {
                auto chain = getDrumPatternChain (node);
                chain.erase (std::remove (chain.begin(), chain.end(), variationIndex),
                             chain.end());
                for (auto& value : chain)
                    if (value > variationIndex)
                        --value;
                setDrumPatternChain (node, chain);

                const int edit = (int) node.getProperty (ids::patternEdit, 0);
                setDrumPatternEdit (node, edit > variationIndex ? edit - 1
                                                               : juce::jmin (edit, variationIndex - 1));
            }
            for (auto child : node)
                repair (child);
        };
        repair (state);

        patterns.removeChild (variationIndex - 1, &undo);
        if (patterns.getNumChildren() == 0)
            midiSource.removeChild (patterns, &undo);
    }

    // ── MIDI controllers (Source > Controllers > Lane{paramRef} > Point) ─────────
    // Lanes are keyed by paramRef ("cc7", "pitchbend", ...). Points reuse the
    // automation Point ops (addAutomationPoint / move / remove / writeAutomationPoint)
    // verbatim - they're lane-agnostic - so only the container + lane get-or-create
    // live here.
    ValueTree ProjectModel::getControllers (const ValueTree& midiSource)
    {
        return midiSource.getChildWithName (ids::Controllers);
    }

    ValueTree ProjectModel::getControllerLane (const ValueTree& midiSource,
                                               const juce::String& paramRef)
    {
        return getControllers (midiSource).getChildWithProperty (ids::paramRef, paramRef);
    }

    ValueTree ProjectModel::getOrCreateControllerLane (ValueTree midiSource,
                                                       const juce::String& paramRef)
    {
        // A ValueTree handle remains valid after its document was replaced, but
        // mutating that detached tree cannot be saved. Reject stale editor
        // handles instead of creating a lane that only appears to work.
        if (! midiSource.isValid()
            || midiSource[ids::type].toString() != "midi"
            || ! midiSource.isAChildOf (state)
            || ! controllerToMidi (paramRef, 0.0f).has_value())
            return {};

        if (auto lane = getControllerLane (midiSource, paramRef); lane.isValid())
            return lane;

        auto controllers = midiSource.getOrCreateChildWithName (ids::Controllers, &undo);
        ValueTree lane (ids::Lane);
        lane.setProperty (ids::paramRef, paramRef, &undo);
        controllers.appendChild (lane, &undo);
        return lane;
    }

    std::vector<ProjectModel::RenderedControllerPoint> ProjectModel::renderControllerLane (
        const ValueTree& lane, double windowStartQuarter, double windowEndQuarter,
        double maxStepQuarter)
    {
        std::vector<RenderedControllerPoint> rendered;
        if (! lane.isValid() || lane.getNumChildren() == 0
            || windowEndQuarter <= windowStartQuarter)
            return rendered;

        std::vector<automation::Point> points;
        points.reserve ((size_t) lane.getNumChildren());
        for (const auto point : lane)
            points.push_back ({ (double) point.getProperty (ids::time, 0.0),
                                juce::jlimit (0.0f, 1.0f,
                                    (float) point.getProperty (ids::value, 0.0f)),
                                juce::jlimit (-1.0f, 1.0f,
                                    (float) point.getProperty (ids::curve, 0.0f)) });
        std::stable_sort (points.begin(), points.end(),
            [] (const automation::Point& a, const automation::Point& b)
            { return a.time < b.time; });

        const double first = juce::jmax (windowStartQuarter, points.front().time);
        if (first >= windowEndQuarter)
            return rendered;

        std::vector<double> sampleTimes { first };
        for (const auto& point : points)
            if (point.time >= first && point.time < windowEndQuarter)
                sampleTimes.push_back (point.time); // keep authored breakpoints exact

        const double step = juce::jmax (1.0 / 1024.0, maxStepQuarter);
        for (double q = std::ceil (first / step) * step;
             q < windowEndQuarter; q += step)
            sampleTimes.push_back (q);
        std::sort (sampleTimes.begin(), sampleTimes.end());
        sampleTimes.erase (std::unique (sampleTimes.begin(), sampleTimes.end(),
            [] (double a, double b) { return std::abs (a - b) < 1.0e-9; }), sampleTimes.end());

        const bool highResolution = controllerBaseParamRef (
            lane.getProperty (ids::paramRef).toString()) == "pitchbend";
        const int levels = highResolution ? 16383 : 127;
        int previous = -1;
        for (const double q : sampleTimes)
        {
            const float value = juce::jlimit (0.0f, 1.0f, automation::evaluate (points, q));
            const int quantised = juce::jlimit (0, levels,
                (int) std::lround ((double) value * (double) levels));
            if (quantised == previous)
                continue;
            rendered.push_back ({ q, (float) quantised / (float) levels });
            previous = quantised;
        }
        return rendered;
    }

    int ProjectModel::thinControllerLane (ValueTree lane, float tolerance)
    {
        return thinAutomationLane (lane, juce::jlimit (0.0f, 1.0f, tolerance));
    }

    int ProjectModel::thinAutomationLane (ValueTree lane, float tolerance)
    {
        if (! lane.hasType (ids::Lane) || ! lane.isAChildOf (state))
            return 0;

        const int count = lane.getNumChildren();
        if (count <= 2)
            return 0;

        std::vector<double> times ((size_t) count);
        std::vector<float> values ((size_t) count);
        std::vector<bool> keep ((size_t) count, false);
        for (int i = 0; i < count; ++i)
        {
            const auto point = lane.getChild (i);
            times[(size_t) i] = (double) point.getProperty (ids::time, 0.0);
            values[(size_t) i] = (float) point.getProperty (ids::value, 0.0f);
            // A non-linear outgoing segment is an authored shape, not recorder
            // noise; make that point a hard boundary for the simplifier.
            keep[(size_t) i] = std::abs ((float) point.getProperty (ids::curve, 0.0f)) > 1.0e-4f;
        }
        keep.front() = keep.back() = true;

        const float allowed = juce::jmax (0.0f, tolerance);
        std::function<void (int, int)> simplify = [&] (int first, int last)
        {
            if (last <= first + 1) return;
            const double dt = times[(size_t) last] - times[(size_t) first];
            float greatest = -1.0f;
            int greatestIndex = -1;
            for (int i = first + 1; i < last; ++i)
            {
                if (keep[(size_t) i])
                {
                    greatestIndex = i;
                    greatest = allowed + 1.0f;
                    break;
                }
                const float fraction = dt > 1.0e-12
                    ? (float) ((times[(size_t) i] - times[(size_t) first]) / dt) : 0.0f;
                const float predicted = values[(size_t) first]
                    + (values[(size_t) last] - values[(size_t) first]) * fraction;
                const float error = std::abs (values[(size_t) i] - predicted);
                if (error > greatest) { greatest = error; greatestIndex = i; }
            }
            if (greatestIndex >= 0 && greatest > allowed)
            {
                keep[(size_t) greatestIndex] = true;
                simplify (first, greatestIndex);
                simplify (greatestIndex, last);
            }
        };
        simplify (0, count - 1);

        int removed = 0;
        for (int i = count; --i >= 0;)
            if (! keep[(size_t) i])
            {
                lane.removeChild (i, &undo);
                ++removed;
            }
        return removed;
    }

    int ProjectModel::controllerChannel (const juce::String& paramRef)
    {
        if (! paramRef.startsWith ("ch"))
            return 1;
        const int separator = paramRef.indexOfChar (':');
        const auto number = separator > 2 ? paramRef.substring (2, separator) : juce::String();
        if (! number.containsOnly ("0123456789"))
            return 1;
        const int channel = number.getIntValue();
        return channel >= 1 && channel <= 16 ? channel : 1;
    }

    juce::String ProjectModel::controllerBaseParamRef (const juce::String& paramRef)
    {
        const int separator = paramRef.indexOfChar (':');
        const auto number = separator > 2 ? paramRef.substring (2, separator) : juce::String();
        const int channel = number.containsOnly ("0123456789") ? number.getIntValue() : 0;
        return channel >= 1 && channel <= 16 ? paramRef.substring (separator + 1) : paramRef;
    }

    juce::String ProjectModel::controllerParamRef (const juce::String& baseParamRef, int channel)
    {
        const auto base = controllerBaseParamRef (baseParamRef);
        const int clamped = juce::jlimit (1, 16, channel);
        return clamped == 1 ? base : "ch" + juce::String (clamped) + ":" + base;
    }

    std::optional<juce::MidiMessage> ProjectModel::controllerToMidi (
        const juce::String& paramRef, float value01)
    {
        if (! std::isfinite (value01))
            return std::nullopt;
        const auto base = controllerBaseParamRef (paramRef);
        const int channel = controllerChannel (paramRef);
        const float v = juce::jlimit (0.0f, 1.0f, value01);
        if (base == "pitchbend")
            return juce::MidiMessage::pitchWheel (channel, (int) std::lround (v * 16383.0));
        if (base == "chanpress")
            return juce::MidiMessage::channelPressureChange (channel, (int) std::lround (v * 127.0));
        if (base.startsWith ("keypress"))
        {
            const auto number = base.substring (8);
            if (number.isEmpty() || ! number.containsOnly ("0123456789"))
                return {};
            return juce::MidiMessage::aftertouchChange (channel,
                                                        juce::jlimit (0, 127, number.getIntValue()),
                                                        (int) std::lround (v * 127.0));
        }
        if (base.startsWith ("cc"))
        {
            const auto number = base.substring (2);
            if (number.isEmpty() || ! number.containsOnly ("0123456789"))
                return {};
            return juce::MidiMessage::controllerEvent (channel,
                                                       juce::jlimit (0, 127, number.getIntValue()),
                                                       (int) std::lround (v * 127.0));
        }
        return std::nullopt;
    }

    bool ProjectModel::midiToController (const juce::MidiMessage& m,
                                         juce::String& paramRef, float& value01)
    {
        if (m.isController())      { paramRef = "cc" + juce::String (m.getControllerNumber());
                                     value01 = (float) m.getControllerValue() / 127.0f;        return true; }
        if (m.isPitchWheel())      { paramRef = "pitchbend";
                                     value01 = (float) m.getPitchWheelValue() / 16383.0f;       return true; }
        if (m.isChannelPressure()) { paramRef = "chanpress";
                                     value01 = (float) m.getChannelPressureValue() / 127.0f;    return true; }
        if (m.isAftertouch())      { paramRef = "keypress" + juce::String (m.getNoteNumber());
                                     value01 = (float) m.getAfterTouchValue() / 127.0f;         return true; }
        return false;
    }

    void ProjectModel::setTrackMpeEnabled (ValueTree track, bool enabled)
    {
        if (enabled) track.setProperty (ids::mpeEnabled, true, &undo);
        else         track.removeProperty (ids::mpeEnabled, &undo);
    }

    void ProjectModel::setTrackMpeZone (ValueTree track, bool upper)
    {
        if (upper) track.setProperty (ids::mpeZone, "upper", &undo);
        else       track.removeProperty (ids::mpeZone, &undo);
    }

    void ProjectModel::setTrackMpeMembers (ValueTree track, int members)
    {
        const int value = juce::jlimit (1, 15, members);
        if (value == 15) track.removeProperty (ids::mpeMembers, &undo);
        else             track.setProperty (ids::mpeMembers, value, &undo);
    }

    void ProjectModel::setTrackMpePitchRange (ValueTree track, int semitones)
    {
        const int value = juce::jlimit (1, 96, semitones);
        if (value == 48) track.removeProperty (ids::mpePitchRange, &undo);
        else             track.setProperty (ids::mpePitchRange, value, &undo);
    }

    music::MpeZone ProjectModel::getTrackMpeZone (const ValueTree& track)
    {
        music::MpeZone z;
        z.enabled = (bool) track.getProperty (ids::mpeEnabled, false);
        z.upper = track.getProperty (ids::mpeZone, "lower").toString() == "upper";
        z.members = juce::jlimit (1, 15, (int) track.getProperty (ids::mpeMembers, 15));
        z.pitchRange = juce::jlimit (1, 96, (int) track.getProperty (ids::mpePitchRange, 48));
        return z;
    }

    ValueTree ProjectModel::getNoteExpressions (const ValueTree& note)
    {
        return note.getChildWithName (ids::NoteExpressions);
    }

    ValueTree ProjectModel::getNoteExpressionLane (const ValueTree& note,
                                                    const juce::String& expression)
    {
        return getNoteExpressions (note).getChildWithProperty (ids::paramRef, expression);
    }

    ValueTree ProjectModel::getOrCreateNoteExpressionLane (ValueTree note,
                                                            const juce::String& expression)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return {};

        if (auto lane = getNoteExpressionLane (note, expression); lane.isValid())
            return lane;
        if (expression != "pitch" && expression != "pressure" && expression != "timbre")
            return {};

        auto expressions = note.getOrCreateChildWithName (ids::NoteExpressions, &undo);
        ValueTree lane (ids::Lane);
        lane.setProperty (ids::paramRef, expression, &undo);
        expressions.appendChild (lane, &undo);
        return lane;
    }

    ValueTree ProjectModel::addNoteExpressionPoint (ValueTree note,
                                                     const juce::String& expression,
                                                     double offsetQuarter, float value01)
    {
        auto lane = getOrCreateNoteExpressionLane (note, expression);
        if (! lane.isValid()) return {};
        ValueTree point (ids::Point);
        const double lengthQ = juce::jmax (0.0, (double) note.getProperty (ids::length, 0.0));
        point.setProperty (ids::time, juce::jlimit (0.0, lengthQ, offsetQuarter), &undo);
        point.setProperty (ids::value, juce::jlimit (0.0f, 1.0f, value01), &undo);
        int at = 0;
        while (at < lane.getNumChildren()
               && (double) lane.getChild (at).getProperty (ids::time, 0.0) <= offsetQuarter)
            ++at;
        lane.addChild (point, at, &undo);
        return point;
    }

    void ProjectModel::moveNoteExpressionPoint (ValueTree point,
                                                 double offsetQuarter, float value01)
    {
        auto lane = point.getParent();
        auto expressions = lane.getParent();
        auto note = expressions.getParent();
        if (! point.hasType (ids::Point) || ! note.hasType (ids::Note)
            || ! note.isAChildOf (state))
            return;
        const double lengthQ = juce::jmax (0.0, (double) note.getProperty (ids::length, 0.0));
        point.setProperty (ids::time, juce::jlimit (0.0, lengthQ, offsetQuarter), &undo);
        point.setProperty (ids::value, juce::jlimit (0.0f, 1.0f, value01), &undo);
        lane.moveChild (lane.indexOf (point), -1, &undo);
        for (int i = lane.getNumChildren() - 1; i > 0; --i)
            if ((double) lane.getChild (i - 1).getProperty (ids::time, 0.0)
                > (double) lane.getChild (i).getProperty (ids::time, 0.0))
                lane.moveChild (i, i - 1, &undo);
    }

    void ProjectModel::removeNoteExpressionPoint (ValueTree point)
    {
        auto lane = point.getParent();
        if (! point.hasType (ids::Point) || ! lane.hasType (ids::Lane)
            || ! lane.isAChildOf (state))
            return;
        lane.removeChild (point, &undo);
        auto expressions = lane.getParent();
        if (lane.getNumChildren() == 0) expressions.removeChild (lane, &undo);
        if (expressions.isValid() && expressions.getNumChildren() == 0)
            expressions.getParent().removeChild (expressions, &undo);
    }

    void ProjectModel::clearNoteExpression (ValueTree note, const juce::String& expression)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return;

        auto lane = getNoteExpressionLane (note, expression);
        if (! lane.isValid()) return;
        auto expressions = lane.getParent();
        expressions.removeChild (lane, &undo);
        if (expressions.getNumChildren() == 0)
            note.removeChild (expressions, &undo);
    }

    juce::MidiMessage ProjectModel::noteExpressionToMidi (const juce::String& expression,
                                                           int channel, float value01)
    {
        const int ch = juce::jlimit (1, 16, channel);
        const float v = juce::jlimit (0.0f, 1.0f, value01);
        if (expression == "pitch")
            return juce::MidiMessage::pitchWheel (ch, (int) std::lround (v * 16383.0f));
        if (expression == "pressure")
            return juce::MidiMessage::channelPressureChange (ch, (int) std::lround (v * 127.0f));
        if (expression == "timbre")
            return juce::MidiMessage::controllerEvent (ch, 74, (int) std::lround (v * 127.0f));
        return {};
    }

    ValueTree ProjectModel::addNote (ValueTree midiSource, int noteNumber,
                                     double startSeconds, double lengthSeconds,
                                     float velocity)
    {
        const music::TempoMap sourceScale (getBpm());
        return addNoteBeats (midiSource, noteNumber,
                             sourceScale.toQuarters (juce::jmax (0.0, startSeconds)),
                             sourceScale.toQuarters (juce::jmax (0.01, lengthSeconds)),
                             velocity);
    }

    ValueTree ProjectModel::addNoteBeats (ValueTree midiSource, int noteNumber,
                                          double startQuarter, double lengthQuarters,
                                          float velocity)
    {
        const bool supportedType = midiSource.isValid()
                                && (midiSource[ids::type].toString() == "midi"
                                    || midiSource.hasType (ids::DrumPattern));
        jassert (! midiSource.isValid() || supportedType);
        const bool editable = supportedType && midiSource.isAChildOf (state);
        if (! editable)
            return {};

        // A partial/older project can contain a valid MIDI Source without its
        // Notes child. Never return a detached note that looked successfully
        // created to the editor: repair the missing container at the write
        // boundary and make the whole operation undoable.
        auto noteList = getNotes (midiSource);
        if (! noteList.isValid())
        {
            noteList = ValueTree (ids::Notes);
            midiSource.appendChild (noteList, &undo);
        }

        ValueTree note (ids::Note);
        note.setProperty (ids::note,     juce::jlimit (0, 127, noteNumber), &undo);
        note.setProperty (ids::start, juce::jmax (0.0, startQuarter), &undo);
        note.setProperty (ids::length, juce::jmax (1.0e-4, lengthQuarters), &undo);
        note.setProperty (ids::velocity, juce::jlimit (0.0f, 1.0f, velocity), &undo);
        noteList.appendChild (note, &undo);
        return note;
    }

    ValueTree ProjectModel::duplicateNote (ValueTree midiSource, const ValueTree& note,
                                           double startSeconds)
    {
        return duplicateNoteBeats (midiSource, note,
            music::TempoMap (getBpm()).toQuarters (juce::jmax (0.0, startSeconds)));
    }

    ValueTree ProjectModel::duplicateNoteBeats (ValueTree midiSource, const ValueTree& note,
                                                double startQuarter)
    {
        const bool editable = midiSource.isValid()
                           && midiSource.isAChildOf (state)
                           && (midiSource[ids::type].toString() == "midi"
                               || midiSource.hasType (ids::DrumPattern));
        if (! editable || ! note.hasType (ids::Note)) return {};
        auto noteList = getNotes (midiSource);
        if (! noteList.isValid())
        {
            noteList = ValueTree (ids::Notes);
            midiSource.appendChild (noteList, &undo);
        }
        auto copy = note.createCopy();
        copy.setProperty (ids::start, juce::jmax (0.0, startQuarter), nullptr);
        noteList.appendChild (copy, &undo);
        return copy;
    }

    void ProjectModel::moveNote (ValueTree note, int noteNumber, double startSeconds)
    {
        moveNoteBeats (note, noteNumber,
            music::TempoMap (getBpm()).toQuarters (juce::jmax (0.0, startSeconds)));
    }

    void ProjectModel::moveNoteBeats (ValueTree note, int noteNumber, double startQuarter)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return;

        note.setProperty (ids::note,  juce::jlimit (0, 127, noteNumber), &undo);
        note.setProperty (ids::start, juce::jmax (0.0, startQuarter), &undo);
    }

    void ProjectModel::resizeNote (ValueTree note, double lengthSeconds)
    {
        resizeNoteBeats (note, music::TempoMap (getBpm()).toQuarters (
            juce::jmax (0.01, lengthSeconds)));
    }

    void ProjectModel::resizeNoteBeats (ValueTree note, double lengthQuarters)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return;

        note.setProperty (ids::length, juce::jmax (1.0e-4, lengthQuarters), &undo);
        const double lengthQ = (double) note.getProperty (ids::length, 0.0);
        for (auto lane : getNoteExpressions (note))
            for (int i = lane.getNumChildren(); --i >= 0;)
                if ((double) lane.getChild (i).getProperty (ids::time, 0.0) > lengthQ)
                    lane.getChild (i).setProperty (ids::time, lengthQ, &undo);
    }

    void ProjectModel::setNoteVelocity (ValueTree note, float velocity)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return;
        note.setProperty (ids::velocity, juce::jlimit (0.0f, 1.0f, velocity), &undo);
    }

    void ProjectModel::setNoteChannel (ValueTree note, int channel)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return;
        note.setProperty (ids::channel, juce::jlimit (1, 16, channel), &undo);
    }

    void ProjectModel::setNoteProbability (ValueTree note, double p)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return;
        note.setProperty (ids::probability, juce::jlimit (0.0, 1.0, p), &undo);
    }

    void ProjectModel::setNoteRatchet (ValueTree note, int count)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return;
        note.setProperty (ids::ratchet, juce::jlimit (1, 8, count), &undo);
    }

    void ProjectModel::setNoteCondition (ValueTree note, music::NoteCondition noteCondition,
                                         int cycle)
    {
        if (! note.hasType (ids::Note) || ! note.isAChildOf (state))
            return;

        juce::String value;
        switch (noteCondition)
        {
            case music::NoteCondition::fill:        value = "fill"; break;
            case music::NoteCondition::notFill:     value = "notFill"; break;
            case music::NoteCondition::oneIn:       value = "oneIn"; break;
            case music::NoteCondition::previous:    value = "previous"; break;
            case music::NoteCondition::notPrevious: value = "notPrevious"; break;
            case music::NoteCondition::always:      break;
        }

        if (value.isEmpty()) note.removeProperty (ids::condition, &undo);
        else                 note.setProperty (ids::condition, value, &undo);

        if (noteCondition == music::NoteCondition::oneIn)
            note.setProperty (ids::conditionCycle, juce::jlimit (2, 8, cycle), &undo);
        else
            note.removeProperty (ids::conditionCycle, &undo);
    }

    void ProjectModel::removeNote (ValueTree note)
    {
        if (note.hasType (ids::Note) && note.isAChildOf (state))
            note.getParent().removeChild (note, &undo);
    }

    void ProjectModel::setEditorMode (ValueTree track, const juce::String& mode)
    {
        jassert (mode == "piano" || mode == "score" || mode == "drum");
        track.setProperty (ids::editorMode,
                           mode == "score" || mode == "drum" ? mode : "piano", &undo);
    }

    juce::String ProjectModel::getEditorMode (const ValueTree& track)
    {
        const auto mode = track.getProperty (ids::editorMode, "piano").toString();
        return mode == "score" || mode == "drum" ? mode : juce::String ("piano");
    }

    ValueTree ProjectModel::getDrumMap (const ValueTree& track)
    {
        return track.getChildWithName (ids::DrumMap);
    }

    ValueTree ProjectModel::addPad (ValueTree track, int noteNumber, const juce::String& padName)
    {
        auto map = getDrumMap (track);
        if (! map.isValid())
            return {};

        ValueTree pad (ids::Pad);
        pad.setProperty (ids::note, juce::jlimit (0, 127, noteNumber), nullptr);
        pad.setProperty (ids::name, padName, nullptr);
        map.appendChild (pad, &undo);
        return pad;
    }

    void ProjectModel::removePad (ValueTree pad)
    {
        // Deliberately leaves the notes alone - see the header comment.
        if (auto map = pad.getParent(); map.isValid())
            map.removeChild (pad, &undo);
    }

    void ProjectModel::movePad (ValueTree drumMap, int fromIndex, int toIndex)
    {
        if (! drumMap.isValid()) return;
        const int n = drumMap.getNumChildren();
        if (fromIndex < 0 || fromIndex >= n || toIndex < 0 || toIndex >= n || fromIndex == toIndex)
            return;
        drumMap.moveChild (fromIndex, toIndex, &undo);
    }

    void ProjectModel::setPadNote (ValueTree pad, int noteNumber)
    {
        pad.setProperty (ids::note, juce::jlimit (0, 127, noteNumber), &undo);
    }

    void ProjectModel::setPadName (ValueTree pad, const juce::String& padName)
    {
        pad.setProperty (ids::name, padName, &undo);
    }

    int ProjectModel::firstFreePadNote (const ValueTree& drumMap)
    {
        for (int n = 36; n <= 127; ++n)
        {
            bool used = false;
            for (auto pad : drumMap)
                if ((int) pad[ids::note] == n) { used = true; break; }
            if (! used) return n;
        }
        return 36;
    }

    void ProjectModel::setPadMuted (ValueTree pad, bool muted)   { pad.setProperty (ids::mute, muted, &undo); }
    void ProjectModel::setPadSoloed (ValueTree pad, bool soloed) { pad.setProperty (ids::solo, soloed, &undo); }

    void ProjectModel::setPadChokeGroup (ValueTree pad, int group)
    {
        pad.setProperty (ids::chokeGroup, juce::jlimit (0, 8, group), &undo);
    }

    int ProjectModel::chokeGroupForNote (const ValueTree& drumMap, int padNote)
    {
        if (! drumMap.isValid()) return 0;
        for (auto pad : drumMap)
            if ((int) pad[ids::note] == padNote)
                return getPadChokeGroup (pad);
        return 0;
    }

    bool ProjectModel::anyPadSoloed (const ValueTree& drumMap)
    {
        for (auto pad : drumMap)
            if (getPadSoloed (pad))
                return true;
        return false;
    }

    bool ProjectModel::isPadAudible (const ValueTree& drumMap, int padNote)
    {
        if (! drumMap.isValid())
            return true;                       // no map = nothing to silence

        const bool soloing = anyPadSoloed (drumMap);
        for (auto pad : drumMap)
            if ((int) pad[ids::note] == padNote)
                return soloing ? getPadSoloed (pad) : ! getPadMuted (pad);

        // A note with no pad in the map still plays - muting is opt-in, and a
        // note we cannot see in the grid should not silently vanish.
        return true;
    }

    juce::ValueTree ProjectModel::tempoPoints() const
    {
        auto map = state.getChildWithName (ids::TempoMap);
        if (! map.isValid())
        {
            map = ValueTree (ids::TempoMap);
            ValueTree point (ids::TempoPoint);
            point.setProperty (ids::time, 0.0, nullptr);
            point.setProperty (ids::bpm, state.getProperty (ids::bpm, 120.0), nullptr);
            map.appendChild (point, nullptr);
            const_cast<ValueTree&> (state).appendChild (map, nullptr);
        }
        return map;
    }

    juce::ValueTree ProjectModel::timeSignaturePoints() const
    {
        auto map = state.getChildWithName (ids::TimeSignatures);
        if (! map.isValid())
        {
            map = ValueTree (ids::TimeSignatures);
            ValueTree point (ids::TimeSignature);
            point.setProperty (ids::time, 0.0, nullptr);
            point.setProperty (ids::num, state.getProperty (ids::timeSigNum, 4), nullptr);
            point.setProperty (ids::den, state.getProperty (ids::timeSigDen, 4), nullptr);
            map.appendChild (point, nullptr);
            const_cast<ValueTree&> (state).appendChild (map, nullptr);
        }
        return map;
    }

    juce::ValueTree ProjectModel::keySignaturePoints() const
    {
        auto map = state.getChildWithName (ids::KeySignatures);
        if (! map.isValid())
        {
            map = ValueTree (ids::KeySignatures);
            ValueTree point (ids::KeySignature);
            point.setProperty (ids::time, 0.0, nullptr);
            point.setProperty (ids::root, 0, nullptr);
            point.setProperty (ids::mode, 0, nullptr);
            map.appendChild (point, nullptr);
            const_cast<ValueTree&> (state).appendChild (map, nullptr);
        }
        return map;
    }

    music::TempoMap ProjectModel::tempoMap() const
    {
        std::vector<music::TempoPoint> points;
        for (const auto point : tempoPoints())
            points.push_back ({ (double) point.getProperty (ids::time, 0.0),
                                (double) point.getProperty (ids::bpm, 120.0),
                                point.getProperty (ids::curve).toString() == "linear" });
        return music::TempoMap (std::move (points));
    }

    music::TimeSignatureMap ProjectModel::timeSignatureMap() const
    {
        std::vector<music::TimeSignaturePoint> points;
        for (const auto point : timeSignaturePoints())
            points.push_back ({ (double) point.getProperty (ids::time, 0.0),
                                { (int) point.getProperty (ids::num, 4),
                                  (int) point.getProperty (ids::den, 4) } });
        return music::TimeSignatureMap (std::move (points));
    }

    music::KeySignatureMap ProjectModel::keySignatureMap() const
    {
        std::vector<music::KeySignaturePoint> points;
        for (const auto point : keySignaturePoints())
            points.push_back ({ (double) point.getProperty (ids::time, 0.0),
                                { (int) point.getProperty (ids::root, 0),
                                  (int) point.getProperty (ids::mode, 0) } });
        return music::KeySignatureMap (std::move (points));
    }

    double ProjectModel::getBpm() const
    {
        return tempoMap().bpmAtQuarter (0.0);
    }

    double ProjectModel::getBpmAtSeconds (double seconds) const
    {
        const auto map = tempoMap();
        return map.bpmAtQuarter (map.toQuarters (seconds));
    }

    music::TimeSig ProjectModel::getTimeSigAtSeconds (double seconds) const
    {
        const auto tempo = tempoMap();
        return timeSignatureMap().atQuarter (tempo.toQuarters (seconds));
    }

    // ── Musical time (beats ↔ seconds) ──────────────────────────────────────────
    // The ONE place the model converts stored quarter-note beats ↔ timeline
    // seconds. Tempo ramps are integrated exactly by music::TempoMap.
    double ProjectModel::beatsToSeconds (double beats)   const { return tempoMap().toSeconds (beats); }
    double ProjectModel::secondsToBeats (double seconds) const { return tempoMap().toQuarters (seconds); }
    double ProjectModel::beatSpanToSeconds (double startBeat, double lengthBeats) const
    {
        return tempoMap().secondsBetween (startBeat, startBeat + lengthBeats);
    }
    double ProjectModel::secondsSpanToBeats (double startSeconds, double lengthSeconds) const
    {
        const auto map = tempoMap();
        return map.toQuarters (startSeconds + lengthSeconds) - map.toQuarters (startSeconds);
    }

    double ProjectModel::clipStartSeconds (const ValueTree& c) const
    {
        return beatsToSeconds ((double) c.getProperty (ids::start, 0.0));
    }
    double ProjectModel::clipLengthSeconds (const ValueTree& c) const
    {
        const double start = (double) c.getProperty (ids::start, 0.0);
        return beatSpanToSeconds (start, (double) c.getProperty (ids::length, 0.0));
    }
    double ProjectModel::clipFadeInSeconds (const ValueTree& c) const
    {
        const double start = (double) c.getProperty (ids::start, 0.0);
        return beatSpanToSeconds (start, (double) c.getProperty (ids::fadeIn, 0.0));
    }
    double ProjectModel::clipFadeOutSeconds (const ValueTree& c) const
    {
        const double start = (double) c.getProperty (ids::start, 0.0);
        const double length = (double) c.getProperty (ids::length, 0.0);
        const double fade = std::min (length, (double) c.getProperty (ids::fadeOut, 0.0));
        return beatSpanToSeconds (start + length - fade, fade);
    }

    // Audio clip contentOffset is a SOURCE-domain position (real seconds into the
    // file), so it never converts; a MIDI clip's offset is musical (beats).
    double ProjectModel::clipOffsetSeconds (const ValueTree& c) const
    {
        const double raw = (double) c.getProperty (ids::contentOffset, 0.0);
        auto src = getSourceById (c[ids::contentRef]);
        const bool midi = src.isValid() && src[ids::type].toString() == "midi";
        return midi ? music::TempoMap (getBpm()).toSeconds (raw) : raw;
    }

    double ProjectModel::songSecondsToMidiSourceSeconds (const ValueTree& clip,
                                                          double songSeconds) const
    {
        const double clipStartQ = (double) clip.getProperty (ids::start, 0.0);
        const double offsetQ = (double) clip.getProperty (ids::contentOffset, 0.0);
        const double sourceQ = offsetQ + secondsToBeats (songSeconds) - clipStartQ;
        return music::TempoMap (getBpm()).toSeconds (sourceQ);
    }

    double ProjectModel::midiSourceSecondsToSongSeconds (const ValueTree& clip,
                                                          double sourceSeconds) const
    {
        const double clipStartQ = (double) clip.getProperty (ids::start, 0.0);
        const double offsetQ = (double) clip.getProperty (ids::contentOffset, 0.0);
        const double sourceQ = music::TempoMap (getBpm()).toQuarters (sourceSeconds);
        return beatsToSeconds (clipStartQ + sourceQ - offsetQ);
    }

    double ProjectModel::midiClipSourceLengthSeconds (const ValueTree& clip) const
    {
        return music::TempoMap (getBpm()).toSeconds (
            (double) clip.getProperty (ids::length, 0.0));
    }

    void ProjectModel::setMidiClipSourceLengthSeconds (ValueTree clip, double sourceSeconds,
                                                        juce::UndoManager* um)
    {
        if ((! clip.hasType (ids::Clip) && ! clip.hasType (ids::LauncherSlot))
            || ! clip.isAChildOf (state))
            return;
        clip.setProperty (ids::length,
                          music::TempoMap (getBpm()).toQuarters (
                              juce::jmax (0.0, sourceSeconds)), um);
    }

    double ProjectModel::midiClipSourceLoopLengthSeconds (const ValueTree& clip) const
    {
        return music::TempoMap (getBpm()).toSeconds (
            (double) clip.getProperty (ids::loopLength, 0.0));
    }

    void ProjectModel::setMidiClipSourceLoopLengthSeconds (ValueTree clip, double sourceSeconds)
    {
        if ((! clip.hasType (ids::Clip) && ! clip.hasType (ids::LauncherSlot))
            || ! clip.isAChildOf (state))
            return;
        if (sourceSeconds <= 0.0)
        {
            clip.removeProperty (ids::loopLength, &undo);
            return;
        }
        const double quarters = music::TempoMap (getBpm()).toQuarters (sourceSeconds);
        clip.setProperty (ids::loopLength, quarters, &undo);
        if ((double) clip.getProperty (ids::length, 0.0) < quarters)
            clip.setProperty (ids::length, quarters, &undo);
    }

    void ProjectModel::setClipStartSeconds (ValueTree c, double s, juce::UndoManager* um)
    {
        c.setProperty (ids::start, secondsToBeats (s), um);
    }
    void ProjectModel::setClipLengthSeconds (ValueTree c, double s, juce::UndoManager* um)
    {
        const double startSec = clipStartSeconds (c);
        c.setProperty (ids::length, secondsSpanToBeats (startSec, s), um);
    }
    void ProjectModel::setClipFadeInSeconds (ValueTree c, double s, juce::UndoManager* um)
    {
        const double startSec = clipStartSeconds (c);
        c.setProperty (ids::fadeIn, secondsSpanToBeats (startSec, s), um);
    }
    void ProjectModel::setClipFadeOutSeconds (ValueTree c, double s, juce::UndoManager* um)
    {
        const double endBeat = (double) c.getProperty (ids::start, 0.0)
                             + (double) c.getProperty (ids::length, 0.0);
        const double endSec = beatsToSeconds (endBeat);
        c.setProperty (ids::fadeOut,
                       endBeat - secondsToBeats (std::max (0.0, endSec - s)), um);
    }

    void ProjectModel::setClipOffsetSeconds (ValueTree c, double s, juce::UndoManager* um)
    {
        auto src = getSourceById (c[ids::contentRef]);
        const bool midi = src.isValid() && src[ids::type].toString() == "midi";
        c.setProperty (ids::contentOffset,
                       midi ? music::TempoMap (getBpm()).toQuarters (s) : s, um);
    }

    // MIDI Sources have their own beat domain and may be placed at several song
    // positions by linked clips. Their editor uses an even musical scale, so its
    // legacy "seconds" facade is based on the song-start tempo only; snapshot
    // building composes raw source beats with each clip's timeline beat.
    double ProjectModel::noteStartSeconds (const ValueTree& n) const
    {
        return music::TempoMap (getBpm()).toSeconds (
            (double) n.getProperty (ids::start, 0.0));
    }
    double ProjectModel::noteLengthSeconds (const ValueTree& n) const
    {
        return music::TempoMap (getBpm()).toSeconds (
            (double) n.getProperty (ids::length, 0.0));
    }
    void ProjectModel::setNoteStartSeconds (ValueTree n, double s, juce::UndoManager* um)
    {
        if (! n.hasType (ids::Note) || ! n.isAChildOf (state))
            return;
        n.setProperty (ids::start, music::TempoMap (getBpm()).toQuarters (s), um);
    }
    void ProjectModel::setNoteLengthSeconds (ValueTree n, double s, juce::UndoManager* um)
    {
        if (! n.hasType (ids::Note) || ! n.isAChildOf (state))
            return;
        n.setProperty (ids::length, music::TempoMap (getBpm()).toQuarters (s), um);
    }

    static bool isControllerPoint (ValueTree point)
    {
        for (auto parent = point.getParent(); parent.isValid(); parent = parent.getParent())
            if (parent.hasType (ids::Controllers))
                return true;
        return false;
    }

    double ProjectModel::pointTimeSeconds (const ValueTree& p) const
    {
        const double raw = (double) p.getProperty (ids::time, 0.0);
        return isControllerPoint (p) ? music::TempoMap (getBpm()).toSeconds (raw)
                                     : beatsToSeconds (raw);
    }
    double ProjectModel::markerTimeSeconds (const ValueTree& m) const { return beatsToSeconds ((double) m.getProperty (ids::time, 0.0)); }
    void ProjectModel::setPointTimeSeconds (ValueTree p, double s, juce::UndoManager* um)
    {
        p.setProperty (ids::time,
                       isControllerPoint (p) ? music::TempoMap (getBpm()).toQuarters (s)
                                             : secondsToBeats (s), um);
    }
    void ProjectModel::setMarkerTimeSeconds (ValueTree m, double s, juce::UndoManager* um) { m.setProperty (ids::time, secondsToBeats (s), um); }

    void ProjectModel::setBpm (double bpm)
    {
        const double value = juce::jlimit (20.0, 300.0, bpm);
        auto points = tempoPoints();
        auto first = points.getNumChildren() > 0 ? points.getChild (0) : ValueTree();
        if (! first.isValid())
        {
            first = ValueTree (ids::TempoPoint);
            first.setProperty (ids::time, 0.0, nullptr);
            points.appendChild (first, &undo);
        }
        first.setProperty (ids::bpm, value, &undo);
        state.setProperty (ids::bpm, value, &undo); // compatibility mirror
    }

    juce::ValueTree ProjectModel::addTempoPoint (double quarter, double bpm,
                                                  bool rampFromPrevious,
                                                  bool beginUndoTransaction)
    {
        if (beginUndoTransaction)
            beginUndoStep ("Add tempo change");
        auto points = tempoPoints();
        const double q = juce::jmax (0.0, quarter);

        // Editing at an existing point changes it rather than creating two
        // contradictory tempos at the same beat.
        for (auto point : points)
            if (std::abs ((double) point.getProperty (ids::time, 0.0) - q) < 1.0e-7)
            {
                setTempoPoint (point, q, bpm);
                return point;
            }

        ValueTree point (ids::TempoPoint);
        point.setProperty (ids::time, q, nullptr);
        point.setProperty (ids::bpm, juce::jlimit (20.0, 300.0, bpm), nullptr);

        int insertAt = points.getNumChildren();
        for (int i = 0; i < points.getNumChildren(); ++i)
            if ((double) points.getChild (i).getProperty (ids::time, 0.0) > q)
            {
                insertAt = i;
                break;
            }
        points.addChild (point, insertAt, &undo);

        if (rampFromPrevious && insertAt > 0)
            points.getChild (insertAt - 1).setProperty (ids::curve, "linear", &undo);
        return point;
    }

    void ProjectModel::setTempoPoint (ValueTree point, double quarter, double bpm)
    {
        if (! point.hasType (ids::TempoPoint))
            return;

        auto points = tempoPoints();
        const bool isFirst = points.indexOf (point) == 0;
        point.setProperty (ids::time, isFirst ? 0.0 : juce::jmax (0.0, quarter), &undo);
        point.setProperty (ids::bpm, juce::jlimit (20.0, 300.0, bpm), &undo);

        // Keep ValueTree order chronological so saved projects are readable and
        // editor hit-testing can walk the children directly.
        int target = 0;
        const double q = (double) point.getProperty (ids::time, 0.0);
        for (int i = 0; i < points.getNumChildren(); ++i)
            if (points.getChild (i) != point
                && (double) points.getChild (i).getProperty (ids::time, 0.0) < q)
                ++target;
        const int current = points.indexOf (point);
        if (current != target)
            points.moveChild (current, target, &undo);

        if ((double) point.getProperty (ids::time, 0.0) == 0.0)
            state.setProperty (ids::bpm, point[ids::bpm], &undo);
    }

    void ProjectModel::setTempoPointRampToNext (ValueTree point, bool linear)
    {
        if (! point.hasType (ids::TempoPoint))
            return;
        if (linear) point.setProperty (ids::curve, "linear", &undo);
        else        point.removeProperty (ids::curve, &undo);
    }

    void ProjectModel::removeTempoPoint (ValueTree point)
    {
        auto points = tempoPoints();
        const int index = points.indexOf (point);
        if (index <= 0)
            return; // song-start tempo is an invariant, never absent
        beginUndoStep ("Delete tempo change");
        points.removeChild (point, &undo);
    }

    juce::ValueTree ProjectModel::addTimeSignaturePoint (double quarter, int numerator,
                                                          int denominator)
    {
        beginUndoStep ("Add time signature change");
        auto points = timeSignaturePoints();
        const double requested = juce::jmax (0.0, quarter);
        const auto currentMap = timeSignatureMap();
        const double before = currentMap.barStartAtOrBefore (requested);
        const double after  = currentMap.nextBarAtOrAfter (requested + 1.0e-8);
        const double q = requested - before <= after - requested ? before : after;
        for (auto point : points)
            if (std::abs ((double) point.getProperty (ids::time, 0.0) - q) < 1.0e-7)
            {
                setTimeSignaturePoint (point, q, numerator, denominator);
                return point;
            }

        ValueTree point (ids::TimeSignature);
        point.setProperty (ids::time, q, nullptr);
        const auto ts = music::TimeSignatureMap::sanitise ({ numerator, denominator });
        point.setProperty (ids::num, ts.num, nullptr);
        point.setProperty (ids::den, ts.den, nullptr);

        int insertAt = points.getNumChildren();
        for (int i = 0; i < points.getNumChildren(); ++i)
            if ((double) points.getChild (i).getProperty (ids::time, 0.0) > q)
            {
                insertAt = i;
                break;
            }
        points.addChild (point, insertAt, &undo);
        return point;
    }

    void ProjectModel::setTimeSignaturePoint (ValueTree point, double quarter,
                                               int numerator, int denominator)
    {
        if (! point.hasType (ids::TimeSignature))
            return;
        auto points = timeSignaturePoints();
        const bool isFirst = points.indexOf (point) == 0;
        const auto ts = music::TimeSignatureMap::sanitise ({ numerator, denominator });
        double q = 0.0;
        if (! isFirst)
        {
            const double requested = juce::jmax (0.0, quarter);
            const auto currentMap = timeSignatureMap();
            const double before = currentMap.barStartAtOrBefore (requested);
            const double after  = currentMap.nextBarAtOrAfter (requested + 1.0e-8);
            q = requested - before <= after - requested ? before : after;
        }
        point.setProperty (ids::time, q, &undo);
        point.setProperty (ids::num, ts.num, &undo);
        point.setProperty (ids::den, ts.den, &undo);

        int target = 0;
        const double storedQ = (double) point.getProperty (ids::time, 0.0);
        for (int i = 0; i < points.getNumChildren(); ++i)
            if (points.getChild (i) != point
                && (double) points.getChild (i).getProperty (ids::time, 0.0) < storedQ)
                ++target;
        const int current = points.indexOf (point);
        if (current != target)
            points.moveChild (current, target, &undo);

        if ((double) point.getProperty (ids::time, 0.0) == 0.0)
        {
            state.setProperty (ids::timeSigNum, ts.num, &undo);
            state.setProperty (ids::timeSigDen, ts.den, &undo);
        }
    }

    void ProjectModel::removeTimeSignaturePoint (ValueTree point)
    {
        auto points = timeSignaturePoints();
        const int index = points.indexOf (point);
        if (index <= 0)
            return;
        beginUndoStep ("Delete time signature change");
        points.removeChild (point, &undo);
    }

    juce::ValueTree ProjectModel::addKeySignaturePoint (double quarter, int root, int mode)
    {
        beginUndoStep ("Add key signature change");
        auto points = keySignaturePoints();
        const double requested = juce::jmax (0.0, quarter);
        const auto meters = timeSignatureMap();
        const double before = meters.barStartAtOrBefore (requested);
        const double after = meters.nextBarAtOrAfter (requested + 1.0e-8);
        const double q = requested - before <= after - requested ? before : after;
        for (auto point : points)
            if (std::abs ((double) point.getProperty (ids::time, 0.0) - q) < 1.0e-7)
            {
                setKeySignaturePoint (point, q, root, mode);
                return point;
            }

        const auto key = music::KeySignatureMap::sanitise ({ root, mode });
        ValueTree point (ids::KeySignature);
        point.setProperty (ids::time, q, nullptr);
        point.setProperty (ids::root, key.root, nullptr);
        point.setProperty (ids::mode, key.mode, nullptr);
        int insertAt = points.getNumChildren();
        for (int index = 0; index < points.getNumChildren(); ++index)
            if ((double) points.getChild (index).getProperty (ids::time, 0.0) > q)
            {
                insertAt = index;
                break;
            }
        points.addChild (point, insertAt, &undo);
        return point;
    }

    void ProjectModel::setKeySignaturePoint (ValueTree point, double quarter,
                                              int root, int mode)
    {
        if (! point.hasType (ids::KeySignature)) return;
        auto points = keySignaturePoints();
        const bool first = points.indexOf (point) == 0;
        double q = 0.0;
        if (! first)
        {
            const double requested = juce::jmax (0.0, quarter);
            const auto meters = timeSignatureMap();
            const double before = meters.barStartAtOrBefore (requested);
            const double after = meters.nextBarAtOrAfter (requested + 1.0e-8);
            q = requested - before <= after - requested ? before : after;
        }
        const auto key = music::KeySignatureMap::sanitise ({ root, mode });
        point.setProperty (ids::time, q, &undo);
        point.setProperty (ids::root, key.root, &undo);
        point.setProperty (ids::mode, key.mode, &undo);
        int target = 0;
        for (int index = 0; index < points.getNumChildren(); ++index)
            if (points.getChild (index) != point
                && (double) points.getChild (index).getProperty (ids::time, 0.0) < q)
                ++target;
        const int current = points.indexOf (point);
        if (current != target) points.moveChild (current, target, &undo);
    }

    void ProjectModel::removeKeySignaturePoint (ValueTree point)
    {
        auto points = keySignaturePoints();
        const int index = points.indexOf (point);
        if (index <= 0) return;
        beginUndoStep ("Delete key signature change");
        points.removeChild (point, &undo);
    }

    // One-time load migration (schema v1 seconds → v2 beats). Legacy files stored
    // musical times in seconds at the file's tempo; convert each to quarter-note
    // beats with beats = seconds * bpm/60. Audio clip contentOffset is a
    // source-domain real-seconds position and is left as-is (matches the
    // audio/MIDI split in clipOffsetSeconds). Not undoable — runs at load.
    void ProjectModel::migrateSecondsToBeats (double fileBpm)
    {
        const double toBeats = (fileBpm > 0.0 ? fileBpm : 120.0) / 60.0;
        auto conv = [toBeats] (ValueTree v, const juce::Identifier& id)
        {
            if (v.hasProperty (id))
                v.setProperty (id, (double) v[id] * toBeats, nullptr);
        };

        if (auto srcs = sources(); srcs.isValid())
            for (auto src : srcs)
                if (src[ids::type].toString() == "midi")
                {
                    if (auto notes = getNotes (src); notes.isValid())
                        for (auto n : notes) { conv (n, ids::start); conv (n, ids::length); }
                    if (auto controllers = getControllers (src); controllers.isValid())
                        for (auto lane : controllers)
                            for (auto point : lane)
                                conv (point, ids::time);
                }

        if (auto trks = tracks(); trks.isValid())
            for (auto track : trks)
            {
                if (auto clips = track.getChildWithName (ids::Clips); clips.isValid())
                    for (auto clip : clips)
                    {
                        conv (clip, ids::start);
                        conv (clip, ids::length);
                        conv (clip, ids::fadeIn);
                        conv (clip, ids::fadeOut);
                        auto src = getSourceById (clip[ids::contentRef]);
                        if (src.isValid() && src[ids::type].toString() == "midi")
                            conv (clip, ids::contentOffset);   // audio offset stays seconds
                    }

                if (auto autom = track.getChildWithName (ids::Automation); autom.isValid())
                    for (auto lane : autom)
                        for (auto pt : lane)
                            conv (pt, ids::time);
            }

        // The v1 app already had the Clip Tray. Those entries are clips with
        // their arrangement start removed, so they carry the same musical
        // length/fade fields (and MIDI source offset) as ordinary clips. They
        // must be converted BEFORE migrateTrayToLauncher turns them into
        // Dumpster slots; otherwise seconds are reinterpreted as beats and a
        // saved MIDI phrase changes length/content window merely by opening it.
        if (auto tray = state.getChildWithName (ids::ClipTray); tray.isValid())
            for (auto trayClip : tray)
            {
                conv (trayClip, ids::length);
                conv (trayClip, ids::fadeIn);
                conv (trayClip, ids::fadeOut);
                conv (trayClip, ids::loopLength);
                const auto src = getSourceById (trayClip[ids::contentRef]);
                if (src.isValid() && src[ids::type].toString() == "midi")
                    conv (trayClip, ids::contentOffset);
            }

        if (auto mk = state.getChildWithName (ids::Markers); mk.isValid())
            for (auto m : mk)
            {
                conv (m, ids::time);
                conv (m, ids::length);
            }
    }

    void ProjectModel::migrateToTempoMap()
    {
        if (! state.getChildWithName (ids::TempoMap).isValid())
        {
            ValueTree map (ids::TempoMap), point (ids::TempoPoint);
            point.setProperty (ids::time, 0.0, nullptr);
            point.setProperty (ids::bpm, state.getProperty (ids::bpm, 120.0), nullptr);
            map.appendChild (point, nullptr);
            state.appendChild (map, nullptr);
        }

        if (! state.getChildWithName (ids::TimeSignatures).isValid())
        {
            ValueTree map (ids::TimeSignatures), point (ids::TimeSignature);
            point.setProperty (ids::time, 0.0, nullptr);
            point.setProperty (ids::num, state.getProperty (ids::timeSigNum, 4), nullptr);
            point.setProperty (ids::den, state.getProperty (ids::timeSigDen, 4), nullptr);
            map.appendChild (point, nullptr);
            state.appendChild (map, nullptr);
        }
        if (! state.getChildWithName (ids::KeySignatures).isValid())
        {
            ValueTree map (ids::KeySignatures), point (ids::KeySignature);
            point.setProperty (ids::time, 0.0, nullptr);
            point.setProperty (ids::root, 0, nullptr);
            point.setProperty (ids::mode, 0, nullptr);
            map.appendChild (point, nullptr);
            state.appendChild (map, nullptr);
        }
    }

    void ProjectModel::normalizeMidiSources()
    {
        // Notes and Controllers are structural children, not optional content.
        // Older, interrupted, or hand-repaired files can omit either one. The
        // editors then appear writable while new events are actually appended
        // to an invalid ValueTree. Repair in place without touching existing
        // note data, and do the same for every saved drum variation.
        const auto normalizePoints = [] (ValueTree lane, double maximumTime)
        {
            for (int i = lane.getNumChildren(); --i >= 0;)
            {
                auto point = lane.getChild (i);
                if (! point.hasType (ids::Point)
                    || ! point.hasProperty (ids::time)
                    || ! point.hasProperty (ids::value))
                {
                    lane.removeChild (i, nullptr);
                    continue;
                }

                const double time = (double) point.getProperty (ids::time);
                const double value = (double) point.getProperty (ids::value);
                if (! std::isfinite (time) || ! std::isfinite (value))
                {
                    lane.removeChild (i, nullptr);
                    continue;
                }

                point.setProperty (ids::time,
                    maximumTime >= 0.0 ? juce::jlimit (0.0, maximumTime, time)
                                       : juce::jmax (0.0, time), nullptr);
                point.setProperty (ids::value, juce::jlimit (0.0, 1.0, value), nullptr);
                if (point.hasProperty (ids::curve))
                {
                    const double curve = (double) point.getProperty (ids::curve, 0.0);
                    point.setProperty (ids::curve,
                        juce::jlimit (-1.0, 1.0,
                            std::isfinite (curve) ? curve : 0.0), nullptr);
                }
            }

            // Editing operations keep lanes ordered, but hand-edited and
            // interrupted files need the same invariant restored on load.
            // Stable ordering preserves the authored winner for coincident
            // points while making future insert/thin operations deterministic.
            std::vector<ValueTree> ordered;
            ordered.reserve ((size_t) lane.getNumChildren());
            for (auto point : lane)
                ordered.push_back (point);
            std::stable_sort (ordered.begin(), ordered.end(), [] (const auto& a, const auto& b)
            {
                return (double) a.getProperty (ids::time, 0.0)
                     < (double) b.getProperty (ids::time, 0.0);
            });
            for (int target = 0; target < (int) ordered.size(); ++target)
            {
                const int current = lane.indexOf (ordered[(size_t) target]);
                if (current != target)
                    lane.moveChild (current, target, nullptr);
            }
        };

        const auto normalizeNotes = [&normalizePoints] (ValueTree noteList)
        {
            for (int i = noteList.getNumChildren(); --i >= 0;)
            {
                auto note = noteList.getChild (i);
                if (! note.hasType (ids::Note)
                    || ! note.hasProperty (ids::note)
                    || ! note.hasProperty (ids::start)
                    || ! note.hasProperty (ids::length))
                {
                    noteList.removeChild (i, nullptr);
                    continue;
                }

                const double start = (double) note.getProperty (ids::start);
                const double length = (double) note.getProperty (ids::length);
                if (! std::isfinite (start) || ! std::isfinite (length)
                    || length <= 0.0)
                {
                    noteList.removeChild (i, nullptr);
                    continue;
                }

                note.setProperty (ids::note,
                    juce::jlimit (0, 127, (int) note.getProperty (ids::note)), nullptr);
                note.setProperty (ids::start, juce::jmax (0.0, start), nullptr);
                note.setProperty (ids::length, juce::jmax (1.0e-4, length), nullptr);
                const double velocity = (double) note.getProperty (ids::velocity, 0.8);
                note.setProperty (ids::velocity,
                    juce::jlimit (0.0, 1.0,
                        std::isfinite (velocity) ? velocity : 0.8), nullptr);

                if (auto expressions = getNoteExpressions (note); expressions.isValid())
                    for (int laneIndex = expressions.getNumChildren(); --laneIndex >= 0;)
                    {
                        auto lane = expressions.getChild (laneIndex);
                        if (! lane.hasType (ids::Lane) || ! lane.hasProperty (ids::paramRef))
                        {
                            expressions.removeChild (laneIndex, nullptr);
                            continue;
                        }
                        normalizePoints (lane, length);
                    }
            }
        };

        for (auto source : sources())
        {
            if (source[ids::type].toString() != "midi")
                continue;

            if (! getNotes (source).isValid())
                source.appendChild (ValueTree (ids::Notes), nullptr);
            if (! getControllers (source).isValid())
                source.appendChild (ValueTree (ids::Controllers), nullptr);

            normalizeNotes (getNotes (source));
            auto controllers = getControllers (source);
            for (int laneIndex = controllers.getNumChildren(); --laneIndex >= 0;)
            {
                auto lane = controllers.getChild (laneIndex);
                if (! lane.hasType (ids::Lane) || ! lane.hasProperty (ids::paramRef))
                {
                    controllers.removeChild (laneIndex, nullptr);
                    continue;
                }
                normalizePoints (lane, -1.0);
            }

            if (auto patterns = source.getChildWithName (ids::DrumPatterns);
                patterns.isValid())
                for (auto pattern : patterns)
                    if (pattern.hasType (ids::DrumPattern))
                    {
                        if (! getNotes (pattern).isValid())
                            pattern.appendChild (ValueTree (ids::Notes), nullptr);
                        normalizeNotes (getNotes (pattern));
                    }
        }
    }

    juce::ValueTree ProjectModel::markers() const
    {
        // Created lazily so older projects (saved before markers existed) work.
        auto m = state.getChildWithName (ids::Markers);
        if (! m.isValid())
        {
            m = ValueTree (ids::Markers);
            const_cast<ValueTree&> (state).appendChild (m, nullptr);
        }
        return m;
    }

    juce::ValueTree ProjectModel::addMarker (double timeSeconds, const juce::String& name)
    {
        beginUndoStep ("Add marker");
        ValueTree marker (ids::Marker);
        marker.setProperty (ids::id,   newId(), nullptr);
        marker.setProperty (ids::name, name.isEmpty() ? "Marker" : name, nullptr);
        setMarkerTimeSeconds (marker, juce::jmax (0.0, timeSeconds), nullptr);
        markers().appendChild (marker, &undo);
        return marker;
    }

    ValueTree ProjectModel::addSection (double startSeconds, double lengthSeconds,
                                        const juce::String& name)
    {
        beginUndoStep ("Add section");
        ValueTree section (ids::Marker);
        section.setProperty (ids::id,   newId(), nullptr);
        section.setProperty (ids::name, name.isEmpty() ? "Section" : name, nullptr);
        setMarkerTimeSeconds (section, juce::jmax (0.0, startSeconds), nullptr);
        // Stored in the same unit as the time (beats in v2 projects), so a
        // section stretches with the tempo exactly as its start moves.
        section.setProperty (ids::length,
                             secondsSpanToBeats (juce::jmax (0.0, startSeconds),
                                                 juce::jmax (0.05, lengthSeconds)), nullptr);
        markers().appendChild (section, &undo);
        return section;
    }

    void ProjectModel::setMarkerLengthSeconds (ValueTree marker, double lengthSeconds)
    {
        if (marker.isValid())
            marker.setProperty (ids::length,
                                secondsSpanToBeats (markerTimeSeconds (marker),
                                                    juce::jmax (0.0, lengthSeconds)), &undo);
    }

    double ProjectModel::markerLengthSeconds (const ValueTree& marker) const
    {
        return beatSpanToSeconds ((double) marker.getProperty (ids::time, 0.0),
                                  (double) marker.getProperty (ids::length, 0.0));
    }

    void ProjectModel::setMarkerColourArgb (juce::ValueTree marker, int argb)
    {
        if (marker.isValid())
        {
            beginUndoStep ("Marker colour");
            marker.setProperty (ids::colour, argb, &undo);
        }
    }

    void ProjectModel::clearMarkerColour (juce::ValueTree marker)
    {
        if (marker.isValid())
        {
            beginUndoStep ("Marker colour");
            marker.removeProperty (ids::colour, &undo);
        }
    }

    void ProjectModel::renameMarker (juce::ValueTree marker, const juce::String& name)
    {
        if (marker.isValid())
        {
            beginUndoStep ("Rename marker");
            marker.setProperty (ids::name, name, &undo);
        }
    }

    void ProjectModel::removeMarker (juce::ValueTree marker)
    {
        if (marker.isValid())
        {
            beginUndoStep ("Delete marker");
            markers().removeChild (marker, &undo);
        }
    }

    ValueTree ProjectModel::chords() const
    {
        auto result = state.getChildWithName (ids::Chords);
        if (! result.isValid())
        {
            result = ValueTree (ids::Chords);
            const_cast<ValueTree&> (state).appendChild (result, nullptr);
        }
        return result;
    }

    ValueTree ProjectModel::addChord (double startSeconds, double lengthSeconds,
                                      int rootPitchClass, const juce::String& qualityId,
                                      int inversionValue, const juce::String& customName)
    {
        beginUndoStep ("Add chord");
        const double start = juce::jmax (0.0, startSeconds);
        double length = juce::jmax (0.05, lengthSeconds);
        auto parent = chords();

        // A harmony lane has one answer at a given time. Clamp against the next
        // region and trim the previous one to the insertion point rather than
        // silently creating ambiguous overlaps.
        juce::Array<ValueTree> replace;
        for (auto other : parent)
        {
            const double otherStart = chordStartSeconds (other);
            if (std::abs (otherStart - start) <= 1.0e-8)
            {
                replace.add (other); // writing at the same boundary replaces harmony
                continue;
            }
            if (otherStart > start)
            {
                length = juce::jmin (length, juce::jmax (0.05, otherStart - start));
                break;
            }
            const double otherEnd = otherStart + chordLengthSeconds (other);
            if (otherEnd > start + 1.0e-8)
            {
                if (start - otherStart < 0.05)
                    replace.add (other);
                else
                    other.setProperty (ids::length,
                        secondsSpanToBeats (otherStart, start - otherStart), &undo);
            }
        }
        for (auto& other : replace)
            parent.removeChild (other, &undo);

        const auto qualityText = qualityId.toStdString();
        const auto quality = chord_track::qualityFromId (qualityText);
        const int maxInversion = juce::jmax (0,
            (int) chord_track::intervals (quality).size() - 1);

        ValueTree chord (ids::Chord);
        chord.setProperty (ids::id, newId(), nullptr);
        chord.setProperty (ids::time, secondsToBeats (start), nullptr);
        chord.setProperty (ids::length, secondsSpanToBeats (start, length), nullptr);
        chord.setProperty (ids::root, juce::jlimit (0, 11, rootPitchClass), nullptr);
        chord.setProperty (ids::quality, chord_track::qualityId (quality), nullptr);
        chord.setProperty (ids::inversion,
                           juce::jlimit (0, maxInversion, inversionValue), nullptr);
        if (customName.trim().isNotEmpty())
            chord.setProperty (ids::name, customName.trim(), nullptr);

        int insertAt = 0;
        while (insertAt < parent.getNumChildren()
               && chordStartSeconds (parent.getChild (insertAt)) <= start)
            ++insertAt;
        parent.addChild (chord, insertAt, &undo);
        return chord;
    }

    void ProjectModel::setChordSpanSeconds (ValueTree chord, double startSeconds,
                                            double lengthSeconds)
    {
        if (! chord.hasType (ids::Chord)) return;
        auto parent = chord.getParent();
        const double start = juce::jmax (0.0, startSeconds);
        double length = juce::jmax (0.05, lengthSeconds);

        // Dialog edits use this path as well as pointer drags, so enforce the
        // lane invariant here rather than relying only on UI neighbour clamps.
        if (parent.hasType (ids::Chords))
            for (auto other : parent)
                if (other != chord)
                {
                    const double otherStart = chordStartSeconds (other);
                    if (otherStart > start + 1.0e-8)
                    {
                        length = juce::jmin (length, juce::jmax (0.01, otherStart - start));
                        break;
                    }
                }
        chord.setProperty (ids::time, secondsToBeats (start), &undo);
        chord.setProperty (ids::length,
                           secondsSpanToBeats (start, length),
                           &undo);

        // Keep saved projects human-readable and chordAtSeconds deterministic.
        if (parent.hasType (ids::Chords))
        {
            parent.removeChild (chord, &undo);
            int insertAt = 0;
            while (insertAt < parent.getNumChildren()
                   && chordStartSeconds (parent.getChild (insertAt)) <= start)
                ++insertAt;
            parent.addChild (chord, insertAt, &undo);
        }
    }

    void ProjectModel::setChordDefinition (ValueTree chord, int rootPitchClass,
                                           const juce::String& qualityId,
                                           int inversionValue,
                                           const juce::String& customName)
    {
        if (! chord.hasType (ids::Chord)) return;
        const auto qualityText = qualityId.toStdString();
        const auto quality = chord_track::qualityFromId (qualityText);
        const int maxInversion = juce::jmax (0,
            (int) chord_track::intervals (quality).size() - 1);
        chord.setProperty (ids::root, juce::jlimit (0, 11, rootPitchClass), &undo);
        chord.setProperty (ids::quality, chord_track::qualityId (quality), &undo);
        chord.setProperty (ids::inversion,
                           juce::jlimit (0, maxInversion, inversionValue), &undo);
        if (customName.trim().isEmpty()) chord.removeProperty (ids::name, &undo);
        else chord.setProperty (ids::name, customName.trim(), &undo);
    }

    double ProjectModel::chordStartSeconds (const ValueTree& chord) const
    {
        return beatsToSeconds ((double) chord.getProperty (ids::time, 0.0));
    }

    double ProjectModel::chordLengthSeconds (const ValueTree& chord) const
    {
        return beatSpanToSeconds ((double) chord.getProperty (ids::time, 0.0),
                                  (double) chord.getProperty (ids::length, 0.0));
    }

    ValueTree ProjectModel::chordAtSeconds (double songSeconds) const
    {
        ValueTree result;
        double latest = -1.0;
        for (const auto chord : chords())
        {
            const double start = chordStartSeconds (chord);
            const double end = start + chordLengthSeconds (chord);
            if (songSeconds >= start && songSeconds < end && start >= latest)
            {
                result = chord;
                latest = start;
            }
        }
        return result;
    }

    void ProjectModel::removeChord (ValueTree chord)
    {
        if (chord.hasType (ids::Chord) && chord.getParent().hasType (ids::Chords))
        {
            beginUndoStep ("Delete chord");
            chord.getParent().removeChild (chord, &undo);
        }
    }

    ValueTree ProjectModel::grooves() const
    {
        auto result = state.getChildWithName (ids::Grooves);
        if (! result.isValid())
        {
            result = ValueTree (ids::Grooves);
            const_cast<ValueTree&> (state).appendChild (result, nullptr);
        }
        return result;
    }

    ValueTree ProjectModel::addGrooveTemplate (const juce::String& requestedName,
                                                double step,
                                                const music::GrooveTemplate& groove)
    {
        if (! groove.valid() || step <= 0.0)
            return {};

        auto parent = grooves();
        auto base = requestedName.trim();
        if (base.isEmpty()) base = "Audio groove";
        auto unique = base;
        for (int suffix = 2;; ++suffix)
        {
            bool exists = false;
            for (const auto item : parent)
                exists = exists || item.getProperty (ids::name).toString() == unique;
            if (! exists) break;
            unique = base + " " + juce::String (suffix);
        }

        beginUndoStep ("Save groove template");
        ValueTree item (ids::Groove);
        item.setProperty (ids::id, newId(), nullptr);
        item.setProperty (ids::name, unique, nullptr);
        item.setProperty (ids::stepBeats, step, nullptr);
        item.setProperty (ids::cycle, groove.cycle, nullptr);
        for (double offset : groove.offsets)
        {
            ValueTree point (ids::GrooveOffset);
            point.setProperty (ids::value, juce::jlimit (-0.5, 0.5, offset), nullptr);
            item.appendChild (point, nullptr);
        }
        parent.appendChild (item, &undo);
        return item;
    }

    music::GrooveTemplate ProjectModel::grooveTemplate (const ValueTree& item)
    {
        music::GrooveTemplate result;
        if (! item.hasType (ids::Groove))
            return result;
        result.cycle = juce::jlimit (1, 128,
                                    (int) item.getProperty (ids::cycle, 0));
        for (const auto point : item)
            if (point.hasType (ids::GrooveOffset))
                result.offsets.push_back (juce::jlimit (
                    -0.5, 0.5, (double) point.getProperty (ids::value, 0.0)));
        if (! result.valid())
            return {};
        return result;
    }

    double ProjectModel::grooveStepBeats (const ValueTree& item)
    {
        return item.hasType (ids::Groove)
            ? juce::jlimit (1.0 / 32.0, 4.0,
                            (double) item.getProperty (ids::stepBeats, 0.25))
            : 0.0;
    }

    void ProjectModel::removeGrooveTemplate (ValueTree item)
    {
        if (item.hasType (ids::Groove) && item.getParent().hasType (ids::Grooves))
        {
            beginUndoStep ("Delete groove template");
            item.getParent().removeChild (item, &undo);
        }
    }

    music::TimeSig ProjectModel::getTimeSig() const
    {
        return timeSignatureMap().atQuarter (0.0);
    }
    void ProjectModel::setTimeSig (int numerator, int denominator)
    {
        auto points = timeSignaturePoints();
        if (points.getNumChildren() == 0)
            addTimeSignaturePoint (0.0, numerator, denominator);
        else
            setTimeSignaturePoint (points.getChild (0), 0.0, numerator, denominator);
    }

    // ── Plugin insert chains ────────────────────────────────────────────────────
    bool ProjectModel::canAddInstrument (const ValueTree& track)
    {
        return track.hasType (ids::Track) && track[ids::kind].toString() == "midi";
    }

    ValueTree ProjectModel::addPlugin (ValueTree track, const juce::String& descXml,
                                       const juce::String& displayName,
                                       const juce::String& slot,
                                       const juce::String& initialStateBlob)
    {
        if (slot == pluginslot::instrument && ! canAddInstrument (track))
            return {};

        auto chain = track.getOrCreateChildWithName (ids::Plugins, &undo);

        // One instrument per track: a new instrument replaces the old one.
        if (slot == pluginslot::instrument)
            if (auto existing = getInstrument (track); existing.isValid())
                removePlugin (existing);

        ValueTree node (ids::Plugin);
        node.setProperty (ids::id,      newId(),     &undo);
        node.setProperty (ids::name,    displayName, &undo);
        node.setProperty (ids::desc,    descXml,     &undo);
        node.setProperty (ids::slot,    slot,        &undo);
        node.setProperty (ids::enabled, true,        &undo);
        if (initialStateBlob.isNotEmpty())
            node.setProperty (ids::blob, initialStateBlob, nullptr);
        chain.appendChild (node, &undo);
        return node;
    }

    ValueTree ProjectModel::getInstrument (const ValueTree& track)
    {
        if (auto chain = getPlugins (track); chain.isValid())
            for (auto node : chain)
                if (node[ids::slot].toString() == pluginslot::instrument)
                    return node;
        return {};
    }

    void ProjectModel::removePlugin (ValueTree pluginNode)
    {
        const auto nodeId = pluginNode[ids::id].toString();
        for (auto track : tracks())
            if (getTrackPluginRef (track) == nodeId)
            {
                track.removeProperty (ids::pluginRef, &undo);
                track.removeProperty (ids::pluginBus, &undo);
            }
        if (auto mappings = getMidiMappings (state); mappings.isValid())
            for (int i = mappings.getNumChildren(); --i >= 0;)
                if (mappings.getChild (i)[ids::targetType].toString() == "plugin"
                    && mappings.getChild (i)[ids::targetId].toString() == nodeId)
                    mappings.removeChild (i, &undo);
        if (auto parent = pluginNode.getParent(); parent.isValid())
            parent.removeChild (pluginNode, &undo);
    }

    // Reorder a plugin within its OWN slot (delta -1 = earlier, +1 = later). The
    // engine runs inserts in child order, so this changes the processing order
    // (e.g. compressor before vs after reverb). Moves are bounded to same-slot
    // neighbours so the staged order (midifx → instrument → audiofx) is preserved.
    void ProjectModel::movePlugin (ValueTree node, int delta)
    {
        auto chain = node.getParent();
        if (! chain.isValid() || delta == 0)
            return;

        const auto slot = node[ids::slot].toString();
        std::vector<int> same;
        for (int i = 0; i < chain.getNumChildren(); ++i)
            if (chain.getChild (i)[ids::slot].toString() == slot)
                same.push_back (i);

        const int myAbs = chain.indexOf (node);
        int pos = -1;
        for (size_t k = 0; k < same.size(); ++k)
            if (same[k] == myAbs) pos = (int) k;
        const int target = pos + delta;
        if (pos < 0 || target < 0 || target >= (int) same.size())
            return;

        beginUndoStep ("Move plugin");
        chain.moveChild (myAbs, same[(size_t) target], &undo);
    }

    void ProjectModel::setPluginEnabled (ValueTree node, bool enabled)
    {
        node.setProperty (ids::enabled, enabled, &undo);
    }

    bool ProjectModel::canSetPluginSidechain (const ValueTree& node,
                                              const juce::String& sourceTrackId) const
    {
        if (! node.isValid())
            return false;
        if (sourceTrackId.isEmpty())
            return true;

        const auto owner = node.getParent().getParent();
        if (! owner.hasType (ids::Track))
            return false;   // master-sidechain hosting is a separate bus-routing slice

        std::map<juce::String, int> indexOf;
        int index = 0;
        for (const auto t : tracks())
            indexOf[t[ids::id].toString()] = index++;

        const auto ownerId = owner[ids::id].toString();
        if (! indexOf.count (sourceTrackId) || ! indexOf.count (ownerId)
            || sourceTrackId == ownerId)
            return false;

        std::vector<int> outputOf;
        std::vector<std::pair<int, int>> edges;
        outputOf.reserve ((size_t) tracks().getNumChildren());

        for (const auto t : tracks())
        {
            const auto out = getTrackOutput (t);
            outputOf.push_back (indexOf.count (out) ? indexOf[out] : -1);

            for (const auto send : getSends (t))
                if ((bool) send.getProperty (ids::on, true))
                {
                    const auto destId = send[ids::dest].toString();
                    if (indexOf.count (destId))
                        edges.emplace_back (indexOf[t[ids::id].toString()], indexOf[destId]);
                }

            for (const auto plugin : getPlugins (t))
            {
                const auto source = plugin == node ? sourceTrackId
                                                    : getPluginSidechain (plugin);
                if (indexOf.count (source))
                    edges.emplace_back (indexOf[source], indexOf[t[ids::id].toString()]);
            }
        }

        return ! routing::computeRenderOrder (outputOf, edges).brokeCycle;
    }

    bool ProjectModel::setPluginSidechain (ValueTree node,
                                           const juce::String& sourceTrackId)
    {
        if (! canSetPluginSidechain (node, sourceTrackId))
            return false;

        if (sourceTrackId.isEmpty())
            node.removeProperty (ids::sidechain, &undo);
        else
            node.setProperty (ids::sidechain, sourceTrackId, &undo);
        return true;
    }

    juce::String ProjectModel::getPluginSidechain (const ValueTree& node)
    {
        return node[ids::sidechain].toString();
    }

    void ProjectModel::setPluginStateBlob (ValueTree node, const juce::String& base64)
    {
        // State capture isn't a user edit — keep it out of the undo history.
        node.setProperty (ids::blob, base64, nullptr);
    }

    ValueTree ProjectModel::getPlugins (const ValueTree& track)
    {
        return track.getChildWithName (ids::Plugins);
    }

    ValueTree ProjectModel::getPluginNodeById (const juce::String& nodeId) const
    {
        for (const auto track : tracks())
            if (auto chain = getPlugins (track); chain.isValid())
                if (auto node = chain.getChildWithProperty (ids::id, nodeId); node.isValid())
                    return node;
        if (auto chain = getPlugins (master()); chain.isValid())
            if (auto node = chain.getChildWithProperty (ids::id, nodeId); node.isValid())
                return node;
        return {};
    }

    ValueTree ProjectModel::addPluginOutputTrack (ValueTree pluginNode, int busIndex,
                                                  const juce::String& busName)
    {
        if (! pluginNode.hasType (ids::Plugin) || busIndex <= 0)
            return {};
        const auto nodeId = pluginNode[ids::id].toString();
        if (nodeId.isEmpty())
            return {};
        if (auto existing = getPluginOutputTrack (nodeId, busIndex); existing.isValid())
            return existing;

        auto track = addTrack (pluginNode[ids::name].toString() + " - "
                                   + (busName.isNotEmpty() ? busName
                                                          : "Out " + juce::String (busIndex + 1)),
                               "bus");
        track.setProperty (ids::pluginRef, nodeId, &undo);
        track.setProperty (ids::pluginBus, busIndex, &undo);
        return track;
    }

    ValueTree ProjectModel::getPluginOutputTrack (const juce::String& nodeId,
                                                  int busIndex) const
    {
        for (const auto track : tracks())
            if (getTrackPluginRef (track) == nodeId
                && getTrackPluginBus (track) == busIndex)
                return track;
        return {};
    }

    juce::String ProjectModel::getTrackPluginRef (const ValueTree& track)
    {
        return track[ids::pluginRef].toString();
    }

    int ProjectModel::getTrackPluginBus (const ValueTree& track)
    {
        return (int) track.getProperty (ids::pluginBus, -1);
    }

    // ── Routing ─────────────────────────────────────────────────────────────────
    void ProjectModel::setTrackOutput (ValueTree track, const juce::String& destTrackId)
    {
        track.setProperty (ids::output, destTrackId, &undo);
    }

    juce::String ProjectModel::getTrackOutput (const ValueTree& track)
    {
        return track.getProperty (ids::output, juce::String()).toString();
    }

    ValueTree ProjectModel::addSend (ValueTree track, const juce::String& destTrackId)
    {
        auto sends = track.getOrCreateChildWithName (ids::Sends, &undo);

        // One send per destination — asking again just returns the existing one.
        if (auto existing = sends.getChildWithProperty (ids::dest, destTrackId); existing.isValid())
            return existing;

        ValueTree send (ids::Send);
        send.setProperty (ids::dest,    destTrackId, &undo);
        send.setProperty (ids::level,   -6.0f,       &undo);   // audible but polite
        send.setProperty (ids::prePost, "post",      &undo);
        send.setProperty (ids::on,      true,        &undo);
        sends.appendChild (send, &undo);
        return send;
    }

    void ProjectModel::removeSend (ValueTree send)
    {
        if (auto parent = send.getParent(); parent.isValid())
            parent.removeChild (send, &undo);
    }

    void ProjectModel::setSendLevelDb (ValueTree send, float dB) { send.setProperty (ids::level, dB, &undo); }
    void ProjectModel::setSendOn      (ValueTree send, bool on)  { send.setProperty (ids::on, on, &undo); }
    void ProjectModel::setSendPreFader(ValueTree send, bool pre) { send.setProperty (ids::prePost, pre ? "pre" : "post", &undo); }
    void ProjectModel::setSendPan     (ValueTree send, float pan) { send.setProperty (ids::pan, juce::jlimit (-1.0f, 1.0f, pan), &undo); }

    ValueTree ProjectModel::getSends (const ValueTree& track)
    {
        return track.getChildWithName (ids::Sends);
    }

    ValueTree ProjectModel::getTrackById (const juce::String& trackId) const
    {
        return tracks().getChildWithProperty (ids::id, trackId);
    }

    ValueTree ProjectModel::trackForClip (const ValueTree& clip) const
    {
        if (! clip.isValid())
            return {};
        auto parent = clip.getParent();
        if (auto t = parent.getParent(); t.hasType (ids::Track))   // timeline clip
            return t;
        if (parent.hasType (ids::ClipLauncher))                    // Dumpster slot
            return getTrackById (clip[ids::trackRef].toString());
        return {};
    }

    // ── Automation ──────────────────────────────────────────────────────────────
    ValueTree ProjectModel::getLane (const ValueTree& track, const juce::String& paramRef)
    {
        auto automation = track.getChildWithName (ids::Automation);
        return automation.getChildWithProperty (ids::paramRef, paramRef);
    }

    ValueTree ProjectModel::getOrCreateLane (ValueTree track, const juce::String& paramRef)
    {
        if (! track.isValid() || ! track.isAChildOf (state))
            return {};
        if (auto lane = getLane (track, paramRef); lane.isValid())
            return lane;

        auto automation = track.getOrCreateChildWithName (ids::Automation, &undo);
        ValueTree lane (ids::Lane);
        lane.setProperty (ids::paramRef, paramRef, &undo);
        automation.appendChild (lane, &undo);
        return lane;
    }

    ValueTree ProjectModel::addAutomationPoint (ValueTree lane, double t, float value)
    {
        if (! lane.hasType (ids::Lane) || ! lane.isAChildOf (state))
            return {};

        const bool controllerLane = isControllerPoint (lane);
        const double pointTime = juce::jmax (0.0, std::isfinite (t) ? t : 0.0);
        const float pointValue = controllerLane
            ? juce::jlimit (0.0f, 1.0f, std::isfinite (value) ? value : 0.0f)
            : value;
        ValueTree point (ids::Point);
        // The new point has no ancestors yet, so setPointTimeSeconds cannot
        // identify a controller lane here. Controller times are source beats
        // at the project's base BPM; ordinary automation follows the tempo map.
        point.setProperty (ids::time,
                           controllerLane ? music::TempoMap (getBpm()).toQuarters (pointTime)
                                          : secondsToBeats (pointTime),
                           &undo);
        point.setProperty (ids::value, pointValue, &undo);

        // Keep children sorted by time so evaluation can binary-search.
        int insertAt = 0;
        while (insertAt < lane.getNumChildren()
               && pointTimeSeconds (lane.getChild (insertAt)) <= pointTime)
            ++insertAt;

        lane.addChild (point, insertAt, &undo);
        return point;
    }

    ValueTree ProjectModel::addControllerPointBeats (ValueTree lane, double sourceQuarter,
                                                      float value)
    {
        jassert (isControllerPoint (lane) || lane.getParent().hasType (ids::Controllers));
        if (! lane.hasType (ids::Lane) || ! lane.isAChildOf (state)
            || ! isControllerPoint (lane))
            return {};

        const double pointQuarter = juce::jmax (
            0.0, std::isfinite (sourceQuarter) ? sourceQuarter : 0.0);
        ValueTree point (ids::Point);
        point.setProperty (ids::time, pointQuarter, &undo);
        point.setProperty (ids::value,
                           juce::jlimit (0.0f, 1.0f,
                               std::isfinite (value) ? value : 0.0f), &undo);

        int insertAt = 0;
        while (insertAt < lane.getNumChildren()
               && (double) lane.getChild (insertAt).getProperty (ids::time, 0.0)
                    <= pointQuarter)
            ++insertAt;
        lane.addChild (point, insertAt, &undo);
        return point;
    }

    void ProjectModel::moveAutomationPoint (ValueTree point, double t, float value)
    {
        auto lane = point.getParent();
        if (! point.hasType (ids::Point) || ! lane.hasType (ids::Lane)
            || ! lane.isAChildOf (state))
            return;

        const bool controllerLane = isControllerPoint (point);
        const double pointTime = juce::jmax (0.0, std::isfinite (t) ? t : 0.0);
        const float pointValue = controllerLane
            ? juce::jlimit (0.0f, 1.0f, std::isfinite (value) ? value : 0.0f)
            : value;
        // Reorder without detaching: a removal notification means deletion to
        // editors and would cancel a live controller-point drag mid-gesture.
        point.setProperty (ids::time,
                           controllerLane ? music::TempoMap (getBpm()).toQuarters (pointTime)
                                          : secondsToBeats (pointTime),
                           &undo);
        point.setProperty (ids::value, pointValue, &undo);

        int insertAt = 0;
        for (const auto other : lane)
            if (other != point && pointTimeSeconds (other) <= pointTime)
                ++insertAt;
        lane.moveChild (lane.indexOf (point), insertAt, &undo);
    }

    void ProjectModel::removeAutomationPoint (ValueTree point)
    {
        if (auto lane = point.getParent();
            point.hasType (ids::Point) && lane.hasType (ids::Lane)
                && lane.isAChildOf (state))
            lane.removeChild (point, &undo);
    }

    void ProjectModel::setAutomationPointCurve (ValueTree point, float curve)
    {
        if (! point.hasType (ids::Point) || ! point.isAChildOf (state))
            return;
        point.setProperty (ids::curve, juce::jlimit (-1.0f, 1.0f, curve), &undo);
    }

    void ProjectModel::writeAutomationPoint (ValueTree lane, double t, float value,
                                             double windowSeconds)
    {
        if (! lane.hasType (ids::Lane) || ! lane.isAChildOf (state))
            return;

        // Thin out anything inside the window so live writes stay sparse.
        for (int i = lane.getNumChildren(); --i >= 0;)
            if (std::abs (pointTimeSeconds (lane.getChild (i)) - t) <= windowSeconds)
                lane.removeChild (i, &undo);

        addAutomationPoint (lane, t, value);
    }

    ValueTree ProjectModel::getClipLane (const ValueTree& clip,
                                         const juce::String& paramRef)
    {
        return clip.getChildWithName (ids::Automation)
                   .getChildWithProperty (ids::paramRef, paramRef);
    }

    ValueTree ProjectModel::getOrCreateClipLane (ValueTree clip,
                                                  const juce::String& paramRef)
    {
        if ((! clip.hasType (ids::Clip) && ! clip.hasType (ids::LauncherSlot))
            || ! clip.isAChildOf (state))
            return {};
        if (auto lane = getClipLane (clip, paramRef); lane.isValid())
            return lane;
        auto automation = clip.getOrCreateChildWithName (ids::Automation, &undo);
        ValueTree lane (ids::Lane);
        lane.setProperty (ids::paramRef, paramRef, &undo);
        automation.appendChild (lane, &undo);
        return lane;
    }

    static float clampClipEnvelopeValue (const juce::String& paramRef, float value)
    {
        if (paramRef == ids::gainDb.toString())
            return juce::jlimit (-24.0f, 12.0f, value);
        if (paramRef == ids::pan.toString())
            return juce::jlimit (-1.0f, 1.0f, value);
        return value;
    }

    ValueTree ProjectModel::addClipAutomationPoint (ValueTree clip,
                                                     const juce::String& paramRef,
                                                     double localSeconds, float value)
    {
        if ((! clip.hasType (ids::Clip) && ! clip.hasType (ids::LauncherSlot))
            || ! clip.isAChildOf (state))
            return {};
        const double startQ = (double) clip.getProperty (ids::start, 0.0);
        const double lengthQ = juce::jmax (
            0.0, (double) clip.getProperty (ids::length, 0.0));
        const double localQ = juce::jlimit (
            0.0, lengthQ,
            secondsToBeats (clipStartSeconds (clip)
                            + juce::jlimit (0.0, clipLengthSeconds (clip), localSeconds))
                - startQ);
        auto lane = getOrCreateClipLane (clip, paramRef);
        if (! lane.isValid())
            return {};
        ValueTree point (ids::Point);
        point.setProperty (ids::time, localQ, &undo);
        point.setProperty (ids::value, clampClipEnvelopeValue (paramRef, value), &undo);
        int insertAt = 0;
        while (insertAt < lane.getNumChildren()
               && (double) lane.getChild (insertAt).getProperty (ids::time, 0.0) <= localQ)
            ++insertAt;
        lane.addChild (point, insertAt, &undo);
        return point;
    }

    void ProjectModel::moveClipAutomationPoint (ValueTree clip, ValueTree point,
                                                 double localSeconds, float value)
    {
        auto lane = point.getParent();
        if ((! clip.hasType (ids::Clip) && ! clip.hasType (ids::LauncherSlot))
            || ! clip.isAChildOf (state) || ! point.hasType (ids::Point)
            || ! lane.hasType (ids::Lane) || ! lane.isAChildOf (state)
            || lane.getParent().getParent() != clip)
            return;
        const auto paramRef = lane.getProperty (ids::paramRef).toString();
        lane.removeChild (point, &undo);
        const double startQ = (double) clip.getProperty (ids::start, 0.0);
        const double localQ = juce::jlimit (
            0.0, (double) clip.getProperty (ids::length, 0.0),
            secondsToBeats (clipStartSeconds (clip)
                            + juce::jlimit (0.0, clipLengthSeconds (clip), localSeconds))
                - startQ);
        point.setProperty (ids::time, localQ, &undo);
        point.setProperty (ids::value, clampClipEnvelopeValue (paramRef, value), &undo);
        int insertAt = 0;
        while (insertAt < lane.getNumChildren()
               && (double) lane.getChild (insertAt).getProperty (ids::time, 0.0) <= localQ)
            ++insertAt;
        lane.addChild (point, insertAt, &undo);
    }

    double ProjectModel::clipAutomationPointSeconds (const ValueTree& clip,
                                                       const ValueTree& point) const
    {
        const double startQ = (double) clip.getProperty (ids::start, 0.0);
        return beatsToSeconds (
            startQ + (double) point.getProperty (ids::time, 0.0))
            - beatsToSeconds (startQ);
    }

    void ProjectModel::clearClipAutomationLane (ValueTree clip,
                                                 const juce::String& paramRef)
    {
        if ((! clip.hasType (ids::Clip) && ! clip.hasType (ids::LauncherSlot))
            || ! clip.isAChildOf (state))
            return;
        auto automation = clip.getChildWithName (ids::Automation);
        auto lane = automation.getChildWithProperty (ids::paramRef, paramRef);
        if (lane.isValid())
            automation.removeChild (lane, &undo);
        if (automation.isValid() && automation.getNumChildren() == 0)
            clip.removeChild (automation, &undo);
    }

    // ── Modulation (sources → params) ───────────────────────────────────────────
    ValueTree ProjectModel::getModulators (const ValueTree& track)
    {
        return track.getChildWithName (ids::Modulators);
    }

    ValueTree ProjectModel::addModulator (ValueTree track)
    {
        auto mods = track.getOrCreateChildWithName (ids::Modulators, &undo);

        ValueTree mod (ids::Modulator);
        mod.setProperty (ids::id,        newId(),                       &undo);
        mod.setProperty (ids::name,      "Mod " + juce::String (mods.getNumChildren() + 1), &undo);
        mod.setProperty (ids::sourceType,"lfo",                         &undo);
        mod.setProperty (ids::shape,     "sine",                        &undo);
        mod.setProperty (ids::sync,      true,                          &undo);   // tempo-locked by default
        mod.setProperty (ids::rateBeats, 4.0,                           &undo);   // one cycle per bar (4/4)
        mod.setProperty (ids::rateHz,    1.0,                           &undo);
        mod.setProperty (ids::phase,     0.0,                           &undo);
        mod.setProperty (ids::bipolar,   true,                          &undo);
        mod.setProperty (ids::enabled,   true,                          &undo);
        mod.setProperty (ids::attackMs,  30.0,                          &undo);
        mod.setProperty (ids::releaseMs, 250.0,                         &undo);
        mod.setProperty (ids::sensitivity, 0.0,                         &undo);
        mod.setProperty (ids::macroValue, 0.5,                          &undo);
        mod.setProperty (ids::stepValues, "0,0.75,0.25,1,0.5,0.85,0.35,0.65", &undo);
        mods.appendChild (mod, &undo);
        return mod;
    }

    void ProjectModel::removeModulator (ValueTree modulator)
    {
        const auto modulatorId = modulator[ids::id].toString();
        if (auto mappings = getMidiMappings (state); mappings.isValid())
            for (int i = mappings.getNumChildren(); --i >= 0;)
                if (mappings.getChild (i)[ids::targetType].toString() == "macro"
                    && mappings.getChild (i)[ids::targetId].toString() == modulatorId)
                    mappings.removeChild (i, &undo);
        if (auto parent = modulator.getParent(); parent.isValid())
            parent.removeChild (modulator, &undo);
    }

    ValueTree ProjectModel::getModTarget (const ValueTree& modulator, const juce::String& paramRef)
    {
        return modulator.getChildWithProperty (ids::paramRef, paramRef);
    }

    ValueTree ProjectModel::addModTarget (ValueTree modulator,
                                          const juce::String& paramRef, float depth)
    {
        // One target per (modulator, param): reuse if it already exists.
        if (auto t = getModTarget (modulator, paramRef); t.isValid())
        {
            t.setProperty (ids::depth, depth, &undo);
            return t;
        }

        ValueTree target (ids::Target);
        target.setProperty (ids::paramRef, paramRef, &undo);
        target.setProperty (ids::depth,    depth,    &undo);
        target.setProperty (ids::curve,    "linear", &undo);
        modulator.appendChild (target, &undo);
        return target;
    }

    void ProjectModel::removeModTarget (ValueTree target)
    {
        if (auto parent = target.getParent(); parent.isValid())
            parent.removeChild (target, &undo);
    }

    void ProjectModel::setModTargetDepth (ValueTree target, float depth)
    {
        target.setProperty (ids::depth, juce::jlimit (-1.0f, 1.0f, depth), &undo);
    }

    void ProjectModel::setModTargetCurve (ValueTree target, const juce::String& curveName)
    {
        const bool valid = curveName == "linear" || curveName == "easeIn"
                        || curveName == "easeOut" || curveName == "sCurve";
        target.setProperty (ids::curve, valid ? curveName : "linear", &undo);
    }

    void ProjectModel::setModSourceType (ValueTree mod, const juce::String& type)
    {
        const bool valid = type == "lfo" || type == "envelope" || type == "follower"
                        || type == "step" || type == "macro";
        mod.setProperty (ids::sourceType, valid ? type : "lfo", &undo);
    }
    void ProjectModel::setModShape   (ValueTree mod, const juce::String& shape) { mod.setProperty (ids::shape, shape, &undo); }
    void ProjectModel::setModSync    (ValueTree mod, bool tempoSynced)          { mod.setProperty (ids::sync, tempoSynced, &undo); }
    void ProjectModel::setModRateHz  (ValueTree mod, double hz)                 { mod.setProperty (ids::rateHz, juce::jlimit (0.01, 100.0, hz), &undo); }
    void ProjectModel::setModRateBeats (ValueTree mod, double beats)            { mod.setProperty (ids::rateBeats, juce::jlimit (0.03125, 64.0, beats), &undo); }
    void ProjectModel::setModPhase   (ValueTree mod, double phase01)           { mod.setProperty (ids::phase, juce::jlimit (0.0, 1.0, phase01), &undo); }
    void ProjectModel::setModBipolar (ValueTree mod, bool bipolar)             { mod.setProperty (ids::bipolar, bipolar, &undo); }
    void ProjectModel::setModEnabled (ValueTree mod, bool on)                  { mod.setProperty (ids::enabled, on, &undo); }
    void ProjectModel::setModAttackMs (ValueTree mod, double milliseconds)     { mod.setProperty (ids::attackMs, juce::jlimit (1.0, 5000.0, milliseconds), &undo); }
    void ProjectModel::setModReleaseMs (ValueTree mod, double milliseconds)    { mod.setProperty (ids::releaseMs, juce::jlimit (1.0, 10000.0, milliseconds), &undo); }
    void ProjectModel::setModSensitivity (ValueTree mod, float decibels)       { mod.setProperty (ids::sensitivity, juce::jlimit (-24.0f, 36.0f, decibels), &undo); }
    void ProjectModel::setModMacroValue (ValueTree mod, float value01)         { mod.setProperty (ids::macroValue, juce::jlimit (0.0f, 1.0f, value01), &undo); }
    void ProjectModel::setModStepValues (ValueTree mod, const juce::String& csvValues) { mod.setProperty (ids::stepValues, csvValues, &undo); }

    ValueTree ProjectModel::midiMappings()
    {
        return state.getOrCreateChildWithName (ids::MidiMappings, nullptr);
    }

    ValueTree ProjectModel::getMidiMappings (const ValueTree& project)
    {
        return project.getChildWithName (ids::MidiMappings);
    }

    ValueTree ProjectModel::getMidiMappingForTarget (const ValueTree& project,
                                                      const juce::String& type,
                                                      const juce::String& target,
                                                      int parameter)
    {
        for (const auto mapping : getMidiMappings (project))
            if (mapping.hasType (ids::MidiMapping)
                && mapping[ids::targetType].toString() == type
                && mapping[ids::targetId].toString() == target
                && (int) mapping.getProperty (ids::targetParam, -1) == parameter)
                return mapping;
        return {};
    }

    ValueTree ProjectModel::addMidiMapping (const juce::String& controller,
                                             int channelNumber,
                                             const juce::String& type,
                                             const juce::String& target,
                                             int parameter,
                                             const juce::String& sourceDeviceId)
    {
        if (controller.isEmpty() || target.isEmpty()
            || (type != "macro" && type != "plugin" && type != "command"))
            return {};

        auto mappings = midiMappings();
        auto mapping = getMidiMappingForTarget (state, type, target, parameter);
        if (! mapping.isValid())
        {
            mapping = ValueTree (ids::MidiMapping);
            mapping.setProperty (ids::id, newId(), &undo);
            mapping.setProperty (ids::targetType, type, &undo);
            mapping.setProperty (ids::targetId, target, &undo);
            mapping.setProperty (ids::targetParam, parameter, &undo);
            mapping.setProperty (ids::minValue, 0.0f, &undo);
            mapping.setProperty (ids::maxValue, 1.0f, &undo);
            mappings.appendChild (mapping, &undo);
        }
        mapping.setProperty (ids::controllerRef, controller, &undo);
        mapping.setProperty (ids::channel, juce::jlimit (0, 16, channelNumber), &undo);
        mapping.setProperty (ids::sourceDevice, sourceDeviceId, &undo);
        return mapping;
    }

    void ProjectModel::removeMidiMapping (ValueTree mapping)
    {
        if (auto parent = mapping.getParent(); parent.hasType (ids::MidiMappings))
            parent.removeChild (mapping, &undo);
    }

    void ProjectModel::clearMidiMappings()
    {
        auto mappings = midiMappings();
        while (mappings.getNumChildren() > 0)
            mappings.removeChild (mappings.getNumChildren() - 1, &undo);
    }

    void ProjectModel::setMidiMappingChannel (ValueTree mapping, int channelNumber)
    {
        mapping.setProperty (ids::channel, juce::jlimit (0, 16, channelNumber), &undo);
    }

    void ProjectModel::setMidiMappingRange (ValueTree mapping, float minimum, float maximum)
    {
        mapping.setProperty (ids::minValue, juce::jlimit (0.0f, 1.0f, minimum), &undo);
        mapping.setProperty (ids::maxValue, juce::jlimit (0.0f, 1.0f, maximum), &undo);
    }

    float ProjectModel::applyMidiMapping (const ValueTree& mapping, float input01)
    {
        const float minimum = (float) mapping.getProperty (ids::minValue, 0.0f);
        const float maximum = (float) mapping.getProperty (ids::maxValue, 1.0f);
        return juce::jlimit (0.0f, 1.0f, minimum
            + juce::jlimit (0.0f, 1.0f, input01) * (maximum - minimum));
    }

    void ProjectModel::setModMacroValueFromController (ValueTree mod, float value01)
    {
        mod.setProperty (ids::macroValue, juce::jlimit (0.0f, 1.0f, value01), nullptr);
    }

    juce::String ProjectModel::addAudioSource (const juce::File& audioFile)
    {
        // Same file already registered? Reuse it — Sources are content, and
        // identical content should exist once (reference-counted later).
        for (auto source : sources())
            if (source[ids::file].toString() == audioFile.getFullPathName())
                return source[ids::id];

        ValueTree source (ids::Source);
        const auto sourceId = newId();
        source.setProperty (ids::id,   sourceId, &undo);
        source.setProperty (ids::type, "audio",  &undo);
        source.setProperty (ids::file, audioFile.getFullPathName(), &undo);
        source.setProperty (ids::name, audioFile.getFileNameWithoutExtension(), &undo);
        sources().appendChild (source, &undo);
        return sourceId;
    }

    void ProjectModel::discardUnusedAudioSource (const juce::String& sourceId)
    {
        if (countSourceRefs (sourceId) != 0) return;
        if (auto source = getSourceById (sourceId);
            source.isValid() && source[ids::type].toString() == "audio")
            sources().removeChild (source, &undo);
    }

    ValueTree ProjectModel::addClip (ValueTree track, const juce::String& sourceId,
                                     double startSeconds, double lengthSeconds,
                                     const juce::String& clipName)
    {
        // Invariant: clips must reference a registered Source.
        jassert (getSourceById (sourceId).isValid());
        jassert (track.hasType (ids::Track));

        ValueTree clip (ids::Clip);
        clip.setProperty (ids::id,            newId(),       &undo);
        clip.setProperty (ids::name,          clipName,      &undo);
        clip.setProperty (ids::contentRef,    sourceId,      &undo);
        setClipStartSeconds  (clip, startSeconds,  &undo);
        setClipLengthSeconds (clip, lengthSeconds, &undo);
        setClipOffsetSeconds (clip, 0.0,           &undo);
        clip.setProperty (ids::gain,          1.0f,          &undo);

        // Audio clips remember the tempo their samples sit at, so when the
        // project tempo changes we know how far to time-stretch them. MIDI
        // clips don't need it (their events re-time directly).
        if (auto src = getSourceById (sourceId); src.isValid() && src[ids::type].toString() == "audio")
            clip.setProperty (ids::originalBpm, getBpmAtSeconds (startSeconds), &undo);

        track.getChildWithName (ids::Clips).appendChild (clip, &undo);
        return clip;
    }

    // Mix properties live on the Track node with implicit defaults — a track
    // saved before these existed (or a hand-edited file) still loads fine.
    void ProjectModel::setTrackGainDb (ValueTree track, float dB)  { track.setProperty (ids::gainDb, dB,  &undo); }
    void ProjectModel::setTrackDelayMs (ValueTree track, float milliseconds)
    {
        if (! track.isValid())
            return;
        const auto kind = track[ids::kind].toString();
        if (kind != "audio" && kind != "midi")
            return;

        const float value = juce::jlimit (-200.0f, 200.0f, milliseconds);
        if (std::abs (value) < 0.0001f) track.removeProperty (ids::trackDelayMs, &undo);
        else                            track.setProperty (ids::trackDelayMs, value, &undo);
    }
    void ProjectModel::setTrackPan    (ValueTree track, float p)   { track.setProperty (ids::pan, juce::jlimit (-1.0f, 1.0f, p), &undo); }
    void ProjectModel::setTrackMute   (ValueTree track, bool m)    { track.setProperty (ids::mute, m, &undo); }
    void ProjectModel::setTrackSolo   (ValueTree track, bool s)    { track.setProperty (ids::solo, s, &undo); }
    void ProjectModel::setTrackSoloSafe (ValueTree track, bool safe) { track.setProperty (ids::soloSafe, safe, &undo); }

    void ProjectModel::setTrackArmed (ValueTree track, bool armed)
    {
        track.setProperty (ids::armed, armed, &undo);
    }

    void ProjectModel::setTrackInput (ValueTree track, int firstChannel, int numChannels)
    {
        if (! track.isValid() || track[ids::kind].toString() != "audio")
            return;

        const int width = numChannels == 1 ? 1 : 2;
        const int first = juce::jlimit (0, maxTrackInputChannels - width, firstChannel);
        track.removeProperty (ids::recordSource, &undo);

        // Stereo 1/2 is the backwards-compatible default. Store it as absence
        // so merely opening an older project does not dirty or rewrite it.
        if (first == 0 && width == 2)
        {
            track.removeProperty (ids::inputChannel, &undo);
            track.removeProperty (ids::inputChannels, &undo);
        }
        else
        {
            track.setProperty (ids::inputChannel, first, &undo);
            track.setProperty (ids::inputChannels, width, &undo);
        }
    }

    int ProjectModel::getTrackInputChannels (const ValueTree& track)
    {
        return (int) track.getProperty (ids::inputChannels, 2) == 1 ? 1 : 2;
    }

    int ProjectModel::getTrackInputChannel (const ValueTree& track)
    {
        const int width = getTrackInputChannels (track);
        return juce::jlimit (0, maxTrackInputChannels - width,
                            (int) track.getProperty (ids::inputChannel, 0));
    }

    void ProjectModel::setTrackRecordSource (ValueTree track, const juce::String& sourceId)
    {
        if (! track.isValid() || track[ids::kind].toString() != "audio")
            return;

        if (sourceId.isEmpty())
        {
            track.removeProperty (ids::recordSource, &undo);
            return;
        }

        if (sourceId != "master")
        {
            const auto source = getTrackById (sourceId);
            const auto kind = source[ids::kind].toString();
            if (! source.isValid() || source == track
                || (kind != "bus" && kind != "return"))
                return;
        }

        track.setProperty (ids::recordSource, sourceId, &undo);
    }

    juce::String ProjectModel::getTrackRecordSource (const ValueTree& track)
    {
        return track[ids::recordSource].toString();
    }

    void ProjectModel::setTrackMidiOutput (ValueTree track, const juce::String& deviceIdentifier,
                                           int channel)
    {
        if (! track.isValid() || track[ids::kind].toString() != "midi")
            return;

        if (deviceIdentifier.isEmpty())
        {
            track.removeProperty (ids::midiOutDevice, &undo);
            track.removeProperty (ids::midiOutChannel, &undo);
            return;
        }

        const int clampedChannel = juce::jlimit (0, 16, channel);
        track.setProperty (ids::midiOutDevice, deviceIdentifier, &undo);
        if (clampedChannel == 0)
            track.removeProperty (ids::midiOutChannel, &undo);
        else
            track.setProperty (ids::midiOutChannel, clampedChannel, &undo);
    }

    juce::String ProjectModel::getTrackMidiOutDevice (const ValueTree& track)
    {
        if (! track.isValid() || track[ids::kind].toString() != "midi")
            return {};
        return track[ids::midiOutDevice].toString();
    }

    int ProjectModel::getTrackMidiOutChannel (const ValueTree& track)
    {
        if (! track.isValid() || track[ids::kind].toString() != "midi")
            return 0;
        return juce::jlimit (0, 16, (int) track.getProperty (ids::midiOutChannel, 0));
    }

    void ProjectModel::setTrackHardwareInsert (ValueTree track, const HardwareInsertConfig& config)
    {
        if (! track.isValid())
            return;
        const auto kind = track[ids::kind].toString();
        if (kind == "vca" || kind == "folder")
            return;

        const int width = config.numChannels == 1 ? 1 : 2;
        const int maxFirst = maxTrackInputChannels - width;
        const int outCh = config.outChannel < 0 ? -1 : juce::jlimit (0, maxFirst, config.outChannel);
        const int inCh  = config.inChannel  < 0 ? -1 : juce::jlimit (0, maxFirst, config.inChannel);
        const float sendDb   = juce::jlimit (-24.0f, 12.0f, config.sendDb);
        const float returnDb = juce::jlimit (-24.0f, 12.0f, config.returnDb);
        const float mix      = juce::jlimit (0.0f, 1.0f, config.mix);
        const int latency    = juce::jlimit (0, maxHardwareInsertLatencySamples, config.latencySamples);
        const bool enabled   = config.enabled && outCh >= 0 && inCh >= 0;

        if (! enabled && outCh < 0 && inCh < 0 && latency == 0
            && std::abs (sendDb) < 1.0e-5f && std::abs (returnDb) < 1.0e-5f
            && std::abs (mix - 1.0f) < 1.0e-5f && width == 2)
        {
            track.removeProperty (ids::hwInsertOn, &undo);
            track.removeProperty (ids::hwInsertOutChannel, &undo);
            track.removeProperty (ids::hwInsertInChannel, &undo);
            track.removeProperty (ids::hwInsertChannels, &undo);
            track.removeProperty (ids::hwInsertSendDb, &undo);
            track.removeProperty (ids::hwInsertReturnDb, &undo);
            track.removeProperty (ids::hwInsertMix, &undo);
            track.removeProperty (ids::hwInsertLatency, &undo);
            return;
        }

        track.setProperty (ids::hwInsertOn, enabled, &undo);
        track.setProperty (ids::hwInsertOutChannel, outCh, &undo);
        track.setProperty (ids::hwInsertInChannel, inCh, &undo);
        track.setProperty (ids::hwInsertChannels, width, &undo);
        track.setProperty (ids::hwInsertSendDb, sendDb, &undo);
        track.setProperty (ids::hwInsertReturnDb, returnDb, &undo);
        track.setProperty (ids::hwInsertMix, mix, &undo);
        track.setProperty (ids::hwInsertLatency, latency, &undo);
    }

    void ProjectModel::setTrackHardwareInsertEnabled (ValueTree track, bool enabled)
    {
        auto cfg = getTrackHardwareInsert (track);
        cfg.enabled = enabled;
        setTrackHardwareInsert (track, cfg);
    }

    void ProjectModel::setTrackHardwareInsertLatency (ValueTree track, int latencySamples)
    {
        auto cfg = getTrackHardwareInsert (track);
        cfg.latencySamples = latencySamples;
        setTrackHardwareInsert (track, cfg);
    }

    ProjectModel::HardwareInsertConfig ProjectModel::getTrackHardwareInsert (const ValueTree& track)
    {
        HardwareInsertConfig cfg;
        if (! track.isValid())
            return cfg;
        const auto kind = track[ids::kind].toString();
        if (kind == "vca" || kind == "folder")
            return cfg;

        cfg.numChannels = (int) track.getProperty (ids::hwInsertChannels, 2) == 1 ? 1 : 2;
        const int maxFirst = maxTrackInputChannels - cfg.numChannels;
        const int rawOut = (int) track.getProperty (ids::hwInsertOutChannel, -1);
        const int rawIn  = (int) track.getProperty (ids::hwInsertInChannel, -1);
        cfg.outChannel = rawOut < 0 ? -1 : juce::jlimit (0, maxFirst, rawOut);
        cfg.inChannel  = rawIn  < 0 ? -1 : juce::jlimit (0, maxFirst, rawIn);
        cfg.sendDb     = juce::jlimit (-24.0f, 12.0f, (float) track.getProperty (ids::hwInsertSendDb, 0.0f));
        cfg.returnDb   = juce::jlimit (-24.0f, 12.0f, (float) track.getProperty (ids::hwInsertReturnDb, 0.0f));
        cfg.mix        = juce::jlimit (0.0f, 1.0f, (float) track.getProperty (ids::hwInsertMix, 1.0f));
        cfg.latencySamples = juce::jlimit (0, maxHardwareInsertLatencySamples,
                                           (int) track.getProperty (ids::hwInsertLatency, 0));
        cfg.enabled    = (bool) track.getProperty (ids::hwInsertOn, false) && cfg.isConfigured();
        return cfg;
    }

    void ProjectModel::setTrackColour (ValueTree track, juce::uint32 argb)
    {
        track.setProperty (ids::colour, (int) argb, &undo);
    }

    void ProjectModel::clearTrackColour (ValueTree track)
    {
        track.removeProperty (ids::colour, &undo);
    }

    bool ProjectModel::getTrackArmed (const ValueTree& t) { return (bool) t.getProperty (ids::armed, false); }

    float ProjectModel::getTrackGainDb (const ValueTree& t) { return (float) t.getProperty (ids::gainDb, 0.0f); }
    float ProjectModel::getTrackDelayMs (const ValueTree& t)
    {
        return juce::jlimit (-200.0f, 200.0f,
                            (float) t.getProperty (ids::trackDelayMs, 0.0f));
    }
    float ProjectModel::getTrackPan    (const ValueTree& t) { return (float) t.getProperty (ids::pan,    0.0f); }
    bool  ProjectModel::getTrackMute   (const ValueTree& t) { return (bool)  t.getProperty (ids::mute,  false); }
    bool  ProjectModel::getTrackSolo   (const ValueTree& t) { return (bool)  t.getProperty (ids::solo,  false); }

    void ProjectModel::setMasterGainDb (float dB)
    {
        state.setProperty (ids::masterGainDb, dB, &undo);
    }

    float ProjectModel::getMasterGainDb() const
    {
        return (float) state.getProperty (ids::masterGainDb, -12.0f);
    }

    void ProjectModel::setPanLawIndex (int law)
    {
        state.setProperty (ids::panLaw, juce::jlimit (0, 3, law), &undo);
    }

    int ProjectModel::getPanLawIndex() const
    {
        // Absent = 1 (-3 dB constant power), which is what the engine did before
        // the setting existed - so old projects keep sounding the same.
        return juce::jlimit (0, 3, (int) state.getProperty (ids::panLaw, 1));
    }

    // ── Clip editing ────────────────────────────────────────────────────────────
    void ProjectModel::setClipName (ValueTree clip, const juce::String& name)
    {
        clip.setProperty (ids::name, name, &undo);
    }

    void ProjectModel::moveClip (ValueTree clip, double newStart)
    {
        setClipStartSeconds (clip, juce::jmax (0.0, newStart), &undo);
    }

    void ProjectModel::rippleDeleteClip (ValueTree clip)
    {
        auto clips = clip.getParent();          // the Clips node
        auto track = clips.getParent();
        const double delStartQ = (double) clip.getProperty (ids::start, 0.0);
        const double delLenQ   = (double) clip.getProperty (ids::length, 0.0);

        beginUndoStep ("Ripple delete");

        // Capture the later clips first (removeClip mutates the children).
        juce::Array<ValueTree> later;
        for (auto c : clips)
            if (c != clip
                && (double) c.getProperty (ids::start, 0.0) >= delStartQ - 1.0e-9)
                later.add (c);

        removeClip (clip);

        // Pull them earlier by the deleted clip's length to close the gap.
        for (auto& c : later)
            if (c.isValid())
                c.setProperty (ids::start, juce::jmax (
                    0.0, (double) c.getProperty (ids::start, 0.0) - delLenQ), &undo);

        if (track.isValid())
            applyAutoCrossfades (track);
    }

    void ProjectModel::insertTime (double atSeconds, double durationSeconds)
    {
        if (durationSeconds <= 0.0)
            return;

        const auto oldTempo = tempoMap();
        const double atQuarter = oldTempo.toQuarters (atSeconds);
        const double durationQuarters = oldTempo.toQuarters (atSeconds + durationSeconds)
                                      - atQuarter;
        beginUndoStep ("Insert time");

        for (auto track : tracks())
        {
            auto clips = track.getChildWithName (ids::Clips);
            if (! clips.isValid())
                continue;

            // Snapshot first (splitting mutates the child list).
            juce::Array<ValueTree> all;
            for (auto c : clips) all.add (c);

            juce::Array<ValueTree> toShift;
            for (auto c : all)
            {
                const double s = clipStartSeconds (c);
                if (s >= atSeconds - 1.0e-6)
                    toShift.add (c);                                   // wholly after: move it
                else if (s + clipLengthSeconds (c) > atSeconds + 1.0e-6)
                    if (auto right = splitClipImpl (c, atSeconds); right.isValid())
                        toShift.add (right);                           // straddles: move the right half
            }

            for (auto& c : toShift)
                if (c.isValid())
                    c.setProperty (ids::start,
                                   (double) c.getProperty (ids::start, 0.0)
                                       + durationQuarters,
                                   &undo);

            applyAutoCrossfades (track);
        }

        // Track & Master automation are arrangement-time data. Keep their
        // breakpoints with the clips; controller lanes inside a MIDI Source
        // deliberately do not move because they are clip content.
        auto shiftAutomation = [&] (ValueTree owner)
        {
            for (auto lane : owner.getChildWithName (ids::Automation))
                for (auto point : lane)
                {
                    const double q = (double) point.getProperty (ids::time, 0.0);
                    if (q >= atQuarter - 1.0e-9)
                        point.setProperty (ids::time, q + durationQuarters, &undo);
                }
        };
        for (auto track : tracks())
            shiftAutomation (track);
        shiftAutomation (master());

        // Chords are project-level arrangement regions. A chord that crosses
        // the insertion point expands across the new space; later chords move
        // right. Work in the old map's quarter-note domain so the operation is
        // musical and remains correct when a tempo event is moved below.
        for (auto chord : chords())
        {
            const double startQ = (double) chord.getProperty (ids::time, 0.0);
            const double lengthQ = (double) chord.getProperty (ids::length, 0.0);
            if (startQ >= atQuarter - 1.0e-9)
                chord.setProperty (ids::time, startQ + durationQuarters, &undo);
            else if (startQ + lengthQ > atQuarter + 1.0e-9)
                chord.setProperty (ids::length, lengthQ + durationQuarters, &undo);
        }

        // Point markers move with later material; a section crossing the edit
        // grows so it still covers the material on both sides of the new gap.
        for (auto marker : markers())
        {
            const double startQ = (double) marker.getProperty (ids::time, 0.0);
            const double lengthQ = (double) marker.getProperty (ids::length, 0.0);
            if (startQ >= atQuarter - 1.0e-9)
                marker.setProperty (ids::time, startQ + durationQuarters, &undo);
            else if (lengthQ > 0.0 && startQ + lengthQ > atQuarter + 1.0e-9)
                marker.setProperty (ids::length, lengthQ + durationQuarters, &undo);
        }

        // Tempo/meter events are arrangement events too. Move them in raw beat
        // space AFTER clip edits, while the old map still defines all seconds
        // conversions above.
        for (auto point : tempoPoints())
            if ((double) point.getProperty (ids::time, 0.0) >= atQuarter - 1.0e-9
                && (double) point.getProperty (ids::time, 0.0) > 0.0)
                point.setProperty (ids::time,
                                   (double) point[ids::time] + durationQuarters, &undo);
        for (auto point : timeSignaturePoints())
            if ((double) point.getProperty (ids::time, 0.0) >= atQuarter - 1.0e-9
                && (double) point.getProperty (ids::time, 0.0) > 0.0)
                point.setProperty (ids::time,
                                   (double) point[ids::time] + durationQuarters, &undo);
        for (auto point : keySignaturePoints())
            if ((double) point.getProperty (ids::time, 0.0) >= atQuarter - 1.0e-9
                && (double) point.getProperty (ids::time, 0.0) > 0.0)
                point.setProperty (ids::time,
                                   (double) point[ids::time] + durationQuarters, &undo);
    }

    void ProjectModel::removeTime (double startSeconds, double endSeconds)
    {
        const double dur = endSeconds - startSeconds;
        if (dur <= 0.0)
            return;

        const auto oldTempo = tempoMap();
        const auto oldMeter = timeSignatureMap();
        const auto oldKey = keySignatureMap();
        const double startQuarter = oldTempo.toQuarters (startSeconds);
        const double endQuarter   = oldTempo.toQuarters (endSeconds);
        const double removedQuarters = endQuarter - startQuarter;
        const double tempoAfter = oldTempo.bpmAtQuarter (endQuarter + 1.0e-8);
        const auto meterAfter = oldMeter.atQuarter (endQuarter + 1.0e-8);
        const auto keyAfter = oldKey.atQuarter (endQuarter + 1.0e-8);

        beginUndoStep ("Cut time");

        for (auto track : tracks())
        {
            auto clips = track.getChildWithName (ids::Clips);
            if (! clips.isValid())
                continue;

            // Split any clip straddling either boundary, so whole clips line up
            // with the range edges.
            for (double edge : { startSeconds, endSeconds })
            {
                juce::Array<ValueTree> all;
                for (auto c : clips) all.add (c);
                for (auto c : all)
                {
                    if (! c.isValid()) continue;
                    const double s = clipStartSeconds (c);
                    if (s < edge - 1.0e-6 && s + clipLengthSeconds (c) > edge + 1.0e-6)
                        splitClipImpl (c, edge);
                }
            }

            // Remove clips inside the range; pull clips after it earlier.
            juce::Array<ValueTree> toRemove, toShift;
            for (auto c : clips)
            {
                const double s = clipStartSeconds (c);
                if (s >= startSeconds - 1.0e-6 && s < endSeconds - 1.0e-6) toRemove.add (c);
                else if (s >= endSeconds - 1.0e-6)                          toShift.add (c);
            }
            for (auto& c : toRemove)
                if (c.isValid()) removeClip (c);
            for (auto& c : toShift)
                if (c.isValid())
                    c.setProperty (ids::start, juce::jmax (
                        0.0, (double) c.getProperty (ids::start, 0.0)
                                 - removedQuarters), &undo);

            applyAutoCrossfades (track);
        }

        // Cut the same range from track & Master automation. Material
        // immediately after the removed span becomes the value at the join,
        // even when there was no authored point exactly at the old end boundary.
        auto cutAutomation = [&] (ValueTree owner)
        {
            for (auto lane : owner.getChildWithName (ids::Automation))
            {
                if (lane.getNumChildren() == 0)
                    continue;

                std::vector<automation::Point> original;
                original.reserve ((size_t) lane.getNumChildren());
                float joinCurve = 0.0f;
                for (auto point : lane)
                {
                    const double q = (double) point.getProperty (ids::time, 0.0);
                    const float curve = (float) point.getProperty (ids::curve, 0.0f);
                    original.push_back ({ q,
                        (float) point.getProperty (ids::value, 0.0f), curve });
                    if (q <= endQuarter + 1.0e-9)
                        joinCurve = curve;
                }
                const float valueAfter = automation::evaluate (original, endQuarter);

                juce::Array<ValueTree> remove;
                ValueTree join;
                for (auto point : lane)
                {
                    const double q = (double) point.getProperty (ids::time, 0.0);
                    if (q >= startQuarter - 1.0e-9 && q < endQuarter - 1.0e-9)
                    {
                        remove.add (point);
                    }
                    else if (q >= endQuarter - 1.0e-9)
                    {
                        const double shiftedQ = q - removedQuarters;
                        point.setProperty (ids::time, shiftedQ, &undo);
                        if (std::abs (shiftedQ - startQuarter) < 1.0e-7)
                            join = point;
                    }
                }
                for (auto& point : remove)
                    lane.removeChild (point, &undo);

                if (! join.isValid())
                {
                    join = ValueTree (ids::Point);
                    join.setProperty (ids::time, startQuarter, nullptr);
                    join.setProperty (ids::value, valueAfter, nullptr);
                    if (std::abs (joinCurve) > 1.0e-7f)
                        join.setProperty (ids::curve, joinCurve, nullptr);
                    int insertAt = 0;
                    while (insertAt < lane.getNumChildren()
                           && (double) lane.getChild (insertAt).getProperty (
                                  ids::time, 0.0) <= startQuarter)
                        ++insertAt;
                    lane.addChild (join, insertAt, &undo);
                }
                else
                {
                    join.setProperty (ids::value, valueAfter, &undo);
                }
            }
        };
        for (auto track : tracks())
            cutAutomation (track);
        cutAutomation (master());

        // Apply the same cut-and-close operation to chord regions without
        // inventing overlaps at the join. Regions wholly inside the cut are
        // removed; crossing regions are trimmed; later regions move left.
        {
            auto parent = chords();
            juce::Array<ValueTree> remove;
            for (auto chord : parent)
            {
                const double startQ = (double) chord.getProperty (ids::time, 0.0);
                const double endQ = startQ
                                  + (double) chord.getProperty (ids::length, 0.0);
                double newStartQ = startQ;
                double newEndQ = endQ;

                if (endQ <= startQuarter + 1.0e-9)
                    continue;
                if (startQ >= endQuarter - 1.0e-9)
                {
                    newStartQ -= removedQuarters;
                    newEndQ -= removedQuarters;
                }
                else if (startQ < startQuarter && endQ > endQuarter)
                    newEndQ -= removedQuarters;
                else if (startQ < startQuarter)
                    newEndQ = startQuarter;
                else if (endQ > endQuarter)
                {
                    newStartQ = startQuarter;
                    newEndQ = endQ - removedQuarters;
                }
                else
                {
                    remove.add (chord);
                    continue;
                }

                if (newEndQ - newStartQ <= 1.0e-9)
                    remove.add (chord);
                else
                {
                    chord.setProperty (ids::time, juce::jmax (0.0, newStartQ), &undo);
                    chord.setProperty (ids::length, newEndQ - newStartQ, &undo);
                }
            }
            for (auto& chord : remove)
                parent.removeChild (chord, &undo);
        }


        // Markers follow the same cut-and-close geometry as clips/chords.
        // Plain markers inside the cut disappear; sections are trimmed,
        // shortened, or shifted depending on how they intersect the range.
        {
            auto parent = markers();
            juce::Array<ValueTree> remove;
            for (auto marker : parent)
            {
                const double startQ = (double) marker.getProperty (ids::time, 0.0);
                const double lengthQ = (double) marker.getProperty (ids::length, 0.0);
                if (lengthQ <= 0.0)
                {
                    if (startQ >= startQuarter - 1.0e-9
                        && startQ < endQuarter - 1.0e-9)
                        remove.add (marker);
                    else if (startQ >= endQuarter - 1.0e-9)
                        marker.setProperty (ids::time,
                                            startQ - removedQuarters, &undo);
                    continue;
                }

                const double endQ = startQ + lengthQ;
                double newStartQ = startQ;
                double newEndQ = endQ;
                if (endQ <= startQuarter + 1.0e-9)
                    continue;
                if (startQ >= endQuarter - 1.0e-9)
                {
                    newStartQ -= removedQuarters;
                    newEndQ -= removedQuarters;
                }
                else if (startQ < startQuarter && endQ > endQuarter)
                    newEndQ -= removedQuarters;
                else if (startQ < startQuarter)
                    newEndQ = startQuarter;
                else if (endQ > endQuarter)
                {
                    newStartQ = startQuarter;
                    newEndQ = endQ - removedQuarters;
                }
                else
                {
                    remove.add (marker);
                    continue;
                }

                if (newEndQ - newStartQ <= 1.0e-9)
                    remove.add (marker);
                else
                {
                    marker.setProperty (ids::time, juce::jmax (0.0, newStartQ), &undo);
                    marker.setProperty (ids::length, newEndQ - newStartQ, &undo);
                }
            }
            for (auto& marker : remove)
                parent.removeChild (marker, &undo);
        }

        // Preserve the musical state heard immediately AFTER the cut at the new
        // join, discard events inside the removed span, and pull later events
        // left by the exact removed beat count.
        {
            auto points = tempoPoints();
            juce::Array<ValueTree> remove;
            for (auto point : points)
            {
                const double q = (double) point.getProperty (ids::time, 0.0);
                if (q > startQuarter + 1.0e-9 && q < endQuarter - 1.0e-9)
                    remove.add (point);
                else if (q >= endQuarter - 1.0e-9 && q > 0.0)
                    point.setProperty (ids::time, q - removedQuarters, &undo);
            }
            for (auto& point : remove) points.removeChild (point, &undo);
            ValueTree join;
            juce::Array<ValueTree> duplicates;
            for (auto point : points)
                if (std::abs ((double) point.getProperty (ids::time, 0.0) - startQuarter) < 1.0e-7)
                {
                    if (! join.isValid()) join = point;
                    else                  duplicates.add (point);
                }
            for (auto& point : duplicates) points.removeChild (point, &undo);
            if (join.isValid())
                setTempoPoint (join, startQuarter, tempoAfter);
            else
            {
                join = ValueTree (ids::TempoPoint);
                join.setProperty (ids::time, startQuarter, nullptr);
                join.setProperty (ids::bpm, tempoAfter, nullptr);
                points.appendChild (join, &undo);
                setTempoPoint (join, startQuarter, tempoAfter);
            }
        }
        {
            auto points = timeSignaturePoints();
            juce::Array<ValueTree> remove;
            for (auto point : points)
            {
                const double q = (double) point.getProperty (ids::time, 0.0);
                if (q > startQuarter + 1.0e-9 && q < endQuarter - 1.0e-9)
                    remove.add (point);
                else if (q >= endQuarter - 1.0e-9 && q > 0.0)
                    point.setProperty (ids::time, q - removedQuarters, &undo);
            }
            for (auto& point : remove) points.removeChild (point, &undo);
            ValueTree join;
            juce::Array<ValueTree> duplicates;
            for (auto point : points)
                if (std::abs ((double) point.getProperty (ids::time, 0.0) - startQuarter) < 1.0e-7)
                {
                    if (! join.isValid()) join = point;
                    else                  duplicates.add (point);
                }
            for (auto& point : duplicates) points.removeChild (point, &undo);
            if (! join.isValid())
            {
                join = ValueTree (ids::TimeSignature);
                join.setProperty (ids::time, startQuarter, nullptr);
                points.appendChild (join, &undo);
            }
            join.setProperty (ids::time, startQuarter, &undo);
            join.setProperty (ids::num, meterAfter.num, &undo);
            join.setProperty (ids::den, meterAfter.den, &undo);
            int target = 0;
            for (int i = 0; i < points.getNumChildren(); ++i)
                if (points.getChild (i) != join
                    && (double) points.getChild (i).getProperty (ids::time, 0.0) < startQuarter)
                    ++target;
            const int current = points.indexOf (join);
            if (current != target) points.moveChild (current, target, &undo);
            if (startQuarter <= 1.0e-9)
            {
                state.setProperty (ids::timeSigNum, meterAfter.num, &undo);
                state.setProperty (ids::timeSigDen, meterAfter.den, &undo);
            }
        }
        {
            auto points = keySignaturePoints();
            juce::Array<ValueTree> remove;
            for (auto point : points)
            {
                const double q = (double) point.getProperty (ids::time, 0.0);
                if (q > startQuarter + 1.0e-9 && q < endQuarter - 1.0e-9)
                    remove.add (point);
                else if (q >= endQuarter - 1.0e-9 && q > 0.0)
                    point.setProperty (ids::time, q - removedQuarters, &undo);
            }
            for (auto& point : remove) points.removeChild (point, &undo);
            ValueTree join;
            juce::Array<ValueTree> duplicates;
            for (auto point : points)
                if (std::abs ((double) point.getProperty (ids::time, 0.0) - startQuarter) < 1.0e-7)
                {
                    if (! join.isValid()) join = point;
                    else                  duplicates.add (point);
                }
            for (auto& point : duplicates) points.removeChild (point, &undo);
            if (! join.isValid())
            {
                join = ValueTree (ids::KeySignature);
                join.setProperty (ids::time, startQuarter, nullptr);
                points.appendChild (join, &undo);
            }
            join.setProperty (ids::time, startQuarter, &undo);
            join.setProperty (ids::root, keyAfter.root, &undo);
            join.setProperty (ids::mode, keyAfter.mode, &undo);
            int target = 0;
            for (int i = 0; i < points.getNumChildren(); ++i)
                if (points.getChild (i) != join
                    && (double) points.getChild (i).getProperty (ids::time, 0.0) < startQuarter)
                    ++target;
            const int current = points.indexOf (join);
            if (current != target) points.moveChild (current, target, &undo);
        }
    }

    bool ProjectModel::moveClipToTrack (ValueTree clip, ValueTree destTrack)
    {
        auto oldClips = clip.getParent();
        auto newClips = destTrack.getChildWithName (ids::Clips);
        if (! clip.hasType (ids::Clip) || oldClips == newClips || ! newClips.isValid()
            || destTrack.getParent() != tracks())
            return false;

        const auto source = getSourceById (clip[ids::contentRef]);
        const auto contentKind = source.getProperty (ids::type).toString();
        const auto trackKind = destTrack.getProperty (ids::kind).toString();
        if ((contentKind != "audio" || trackKind != "audio")
            && (contentKind != "midi" || trackKind != "midi"))
            return false;

        oldClips.removeChild (clip, &undo);
        newClips.appendChild (clip, &undo);
        return true;
    }

    void ProjectModel::slipClipContent (ValueTree clip, double newContentOffsetSeconds)
    {
        if (! clip.hasType (ids::Clip))
            return;

        setClipOffsetSeconds (clip, juce::jmax (0.0, newContentOffsetSeconds), &undo);
    }

    void ProjectModel::slipClipContentByTimelineDelta (
        ValueTree clip, double originalContentOffsetSeconds,
        double timelineStartSeconds, double timelineDeltaSeconds)
    {
        if (! clip.hasType (ids::Clip))
            return;

        const auto source = getSourceById (clip[ids::contentRef]);
        if (source.isValid() && source[ids::type].toString() == "midi")
        {
            const music::TempoMap sourceScale (getBpm());
            const double originalOffsetQ = sourceScale.toQuarters (
                juce::jmax (0.0, originalContentOffsetSeconds));
            const double start = juce::jmax (0.0, timelineStartSeconds);
            const double draggedTo = juce::jmax (0.0, start + timelineDeltaSeconds);
            const double timelineDeltaQ = secondsToBeats (draggedTo)
                                        - secondsToBeats (start);
            slipClipContent (clip, sourceScale.toSeconds (
                juce::jmax (0.0, originalOffsetQ - timelineDeltaQ)));
            return;
        }

        slipClipContent (clip, originalContentOffsetSeconds - timelineDeltaSeconds);
    }

    bool ProjectModel::rollClipBoundary (ValueTree leftClip, ValueTree rightClip,
                                         double newBoundarySeconds)
    {
        if (! leftClip.hasType (ids::Clip) || ! rightClip.hasType (ids::Clip)
            || leftClip == rightClip || leftClip.getParent() != rightClip.getParent())
            return false;

        const double leftStart = clipStartSeconds (leftClip);
        const double boundary = clipStartSeconds (rightClip);
        const double leftEnd = leftStart + clipLengthSeconds (leftClip);
        const double rightEnd = boundary + clipLengthSeconds (rightClip);
        if (std::abs (leftEnd - boundary) > 1.0e-4)
            return false;

        const double rightOffset = clipOffsetSeconds (rightClip);
        const auto rightSource = getSourceById (rightClip[ids::contentRef]);
        const bool rightIsMidi = rightSource.isValid()
                              && rightSource[ids::type].toString() == "midi";
        // Besides the two minimum clip lengths, do not roll farther left than
        // the beginning of the right clip's source material. This exact bound
        // covers ordinary audio and remains a safe conservative bound for
        // stretched/warped clips. MIDI offsets are quarter notes, so find that
        // boundary in the tempo map instead of subtracting unrelated seconds.
        double sourceBeginning = boundary - rightOffset;
        if (rightIsMidi)
        {
            const double boundaryQ = secondsToBeats (boundary);
            const double rightOffsetQ =
                (double) rightClip.getProperty (ids::contentOffset, 0.0);
            sourceBeginning = beatsToSeconds (juce::jmax (0.0,
                                                          boundaryQ - rightOffsetQ));
        }
        const double earliest = juce::jmax (leftStart + 0.05, sourceBeginning);
        const double latest = rightEnd - 0.05;
        if (latest < earliest)
            return false;

        const double rolled = juce::jlimit (earliest, latest, newBoundarySeconds);
        const double delta = rolled - boundary;
        double newRightOffset = rightOffset;
        if (delta >= 0.0)
        {
            newRightOffset = clipSourceOffsetAtOutput (rightClip, delta);
        }
        else
        {
            if (rightIsMidi)
            {
                // The newly revealed content lies BEFORE the old boundary.
                // Measuring an equal-sized probe after it uses the tempo on
                // the wrong side of a change and can shift the Source window.
                const double offsetQ =
                    (double) rightClip.getProperty (ids::contentOffset, 0.0);
                const double deltaQ = secondsToBeats (rolled)
                                    - secondsToBeats (boundary);
                newRightOffset = music::TempoMap (getBpm()).toSeconds (
                    juce::jmax (0.0, offsetQ + deltaQ));
            }
            else
            {
                const double probe = -delta;
                const double forwardSource =
                    clipSourceOffsetAtOutput (rightClip, probe) - rightOffset;
                newRightOffset = juce::jmax (0.0, rightOffset - forwardSource);
            }
        }

        shiftClipAutomationPoints (rightClip,
            -(secondsToBeats (rolled) - secondsToBeats (boundary)), &undo);
        setClipLengthSeconds (leftClip, rolled - leftStart, &undo);
        setClipStartSeconds (rightClip, rolled, &undo);
        setClipLengthSeconds (rightClip, rightEnd - rolled, &undo);
        setClipOffsetSeconds (rightClip, newRightOffset, &undo);
        return true;
    }

    void ProjectModel::trimClip (ValueTree clip, double newStart, double newLength,
                                 double newContentOffset)
    {
        // A left trim changes the clip-local time origin. Rebase points by the
        // inverse musical delta but retain out-of-window points, so trimming is
        // non-destructive and extending the edge reveals the original curve.
        const double oldStart = clipStartSeconds (clip);
        const double deltaQ = secondsToBeats (juce::jmax (0.0, newStart))
                            - secondsToBeats (oldStart);
        shiftClipAutomationPoints (clip, -deltaQ, &undo);
        setClipStartSeconds  (clip, juce::jmax (0.0, newStart), &undo);
        setClipLengthSeconds (clip, juce::jmax (0.05, newLength), &undo);
        setClipOffsetSeconds (clip, juce::jmax (0.0, newContentOffset), &undo);
    }

    void ProjectModel::setClipFadeCurve (ValueTree clip, int curve)
    {
        clip.setProperty (ids::fadeCurve, juce::jlimit (0, 2, curve), &undo);
    }

    void ProjectModel::setTrackTrimDb (ValueTree track, float dB)
    {
        track.setProperty (ids::trimDb, juce::jlimit (minTrimDb, maxTrimDb, dB), &undo);
    }

    void ProjectModel::setTrackPolarity (ValueTree track, bool invert)
    {
        track.setProperty (ids::polarity, invert, &undo);
    }

    void ProjectModel::setTrackPanMode (ValueTree track, TrackPanMode mode)
    {
        // Absent means balance, so switching back REMOVES the property rather
        // than storing "balance" - old and new projects then look the same on
        // disk when they behave the same.
        if (mode == TrackPanMode::stereo)
            track.setProperty (ids::panMode, "stereo", &undo);
        else if (mode == TrackPanMode::dual)
            track.setProperty (ids::panMode, "dual", &undo);
        else
            track.removeProperty (ids::panMode, &undo);
    }

    void ProjectModel::setTrackPanMode (ValueTree track, bool stereo)
    {
        setTrackPanMode (track, stereo ? TrackPanMode::stereo
                                       : TrackPanMode::balance);
    }

    void ProjectModel::setTrackPanLeft (ValueTree track, float pan)
    {
        track.setProperty (ids::panLeft, juce::jlimit (-1.0f, 1.0f, pan), &undo);
    }

    void ProjectModel::setTrackPanRight (ValueTree track, float pan)
    {
        track.setProperty (ids::panRight, juce::jlimit (-1.0f, 1.0f, pan), &undo);
    }

    void ProjectModel::setTrackHighPassHz (ValueTree track, float hz)
    {
        // Zero means OFF and is stored as zero rather than clamped up to 20 Hz,
        // so "no filter" and "the lowest filter" stay distinguishable.
        track.setProperty (ids::hpHz, hz <= 0.0f ? 0.0f : juce::jlimit (20.0f, 400.0f, hz), &undo);
    }

    void ProjectModel::setTrackHeight (ValueTree track, int px)
    {
        track.setProperty (ids::height, juce::jlimit (minTrackHeight, maxTrackHeight, px), &undo);
    }

    void ProjectModel::setClipLoopEnabled (ValueTree clip, bool on)
    {
        if (on)
            // Stored in beats like every other clip time, so the repeat unit
            // follows the project tempo along with the clip itself.
            clip.setProperty (ids::loopLength, clip.getProperty (ids::length, 0.0), &undo);
        else
            clip.removeProperty (ids::loopLength, &undo);
    }

    void ProjectModel::setClipLoopLengthSeconds (ValueTree clip, double seconds)
    {
        if (seconds <= 0.0)
        {
            clip.removeProperty (ids::loopLength, &undo);
            return;
        }

        const double startSec = clipStartSeconds (clip);
        const double beats = secondsSpanToBeats (startSec, seconds);
        clip.setProperty (ids::loopLength, beats, &undo);

        if ((double) clip.getProperty (ids::length, 0.0) < beats)
            clip.setProperty (ids::length, beats, &undo);
    }

    double ProjectModel::clipLoopLengthSeconds (const ValueTree& clip) const
    {
        return beatSpanToSeconds ((double) clip.getProperty (ids::start, 0.0),
                                  (double) clip.getProperty (ids::loopLength, 0.0));
    }

    void ProjectModel::setClipMuted (ValueTree clip, bool muted)
    {
        clip.setProperty (ids::mute, muted, &undo);
    }

    void ProjectModel::setClipColourArgb (ValueTree clip, juce::uint32 argb)
    {
        clip.setProperty (ids::colour, (int) argb, &undo);
    }

    void ProjectModel::clearClipColour (ValueTree clip)
    {
        clip.removeProperty (ids::colour, &undo);
    }

    void ProjectModel::setClipGainDb (ValueTree clip, float dB)
    {
        const float linear = std::pow (10.0f, juce::jlimit (-24.0f, 12.0f, dB) / 20.0f);
        clip.setProperty (ids::gain, linear, &undo);
    }

    float ProjectModel::getClipGainDb (const ValueTree& clip)
    {
        return juce::jlimit (-24.0f, 12.0f, juce::Decibels::gainToDecibels (
            (float) clip.getProperty (ids::gain, 1.0f), -24.0f));
    }

    void ProjectModel::setClipFollowTempo (ValueTree clip, bool follow)
    {
        clip.setProperty (ids::followTempo, follow, &undo);
        // Re-anchor to "now" (at the clip's local tempo) so enabling follow
        // doesn't instantly repitch the clip: from this tempo onward it tracks
        // changes, starting unstretched.
        if (follow)
            clip.setProperty (ids::originalBpm, getBpmAtSeconds (clipStartSeconds (clip)), &undo);
    }

    bool ProjectModel::getClipFollowTempo (const ValueTree& clip)
    {
        return (bool) clip.getProperty (ids::followTempo, true);
    }

    void ProjectModel::setClipStretchRatio (ValueTree clip, double ratio)
    {
        clip.setProperty (ids::stretchRatio, juce::jlimit (0.1, 10.0, ratio), &undo);
    }

    double ProjectModel::getClipStretchRatio (const ValueTree& clip)
    {
        return (double) clip.getProperty (ids::stretchRatio, 1.0);
    }

    void ProjectModel::setClipStretchMode (ValueTree clip, int mode)
    {
        clip.setProperty (ids::stretchMode, juce::jlimit (0, 3, mode), &undo);
    }

    int ProjectModel::getClipStretchMode (const ValueTree& clip)
    {
        return juce::jlimit (0, 3, (int) clip.getProperty (ids::stretchMode, 0));
    }

    void ProjectModel::setAudioSourceTempo (ValueTree source, double bpm)
    {
        if (! source.isValid() || source[ids::type].toString() != "audio")
            return;
        bpm = juce::jlimit (20.0, 300.0, bpm);
        const auto sourceId = source[ids::id].toString();

        struct RetimedClip
        {
            ValueTree clip;
            double sourceSpan = 0.0;
            double loopSourceSpan = 0.0;
            double oldLengthQ = 0.0;
            double oldLoopQ = 0.0;
            double fadeInFraction = 0.0;
            double fadeOutFraction = 0.0;
            double stretch = 1.0;
        };
        std::vector<RetimedClip> affected;

        // Measure in the OLD source ruler first. Once warpBpm changes there is
        // no reliable way to reconstruct which real source span a beat length
        // used to mean.
        for (const auto track : tracks())
            for (const auto clip : track.getChildWithName (ids::Clips))
                if (clip[ids::contentRef].toString() == sourceId
                    && getClipFollowTempo (clip))
                {
                    RetimedClip item;
                    item.clip = clip;
                    item.oldLengthQ = juce::jmax (1.0e-9,
                        (double) clip.getProperty (ids::length, 0.0));
                    item.oldLoopQ = juce::jmax (0.0,
                        (double) clip.getProperty (ids::loopLength, 0.0));
                    item.fadeInFraction = (double) clip.getProperty (ids::fadeIn, 0.0)
                                        / item.oldLengthQ;
                    item.fadeOutFraction = (double) clip.getProperty (ids::fadeOut, 0.0)
                                         / item.oldLengthQ;
                    item.stretch = getClipStretchRatio (clip);
                    item.sourceSpan = clipWarpMap (clip, source).sourceSpanSeconds;

                    if (item.oldLoopQ > 0.0)
                    {
                        const double offset = clipOffsetSeconds (clip);
                        const double fallback = clip.getProperty (ids::originalBpm, getBpm());
                        const double beat0 = sourceBeatAtTime (source, offset, fallback);
                        item.loopSourceSpan = sourceTimeAtBeat (
                            source, beat0 + item.oldLoopQ / item.stretch, fallback) - offset;
                    }
                    affected.push_back (std::move (item));
                }

        source.setProperty (ids::warpBpm, bpm, &undo);

        // originalBpm is retained on every linked clip for compatibility with
        // older sessions and render paths, including pinned clips.
        for (const auto track : tracks())
            for (auto clip : track.getChildWithName (ids::Clips))
                if (clip[ids::contentRef].toString() == sourceId)
                    clip.setProperty (ids::originalBpm, bpm, &undo);

        for (auto& item : affected)
        {
            const double offset = clipOffsetSeconds (item.clip);
            const double beat0 = sourceBeatAtTime (source, offset, bpm);
            double newLengthQ = juce::jmax (1.0e-6,
                (sourceBeatAtTime (source, offset + item.sourceSpan, bpm) - beat0)
                    * item.stretch);

            if (item.oldLoopQ > 0.0 && item.loopSourceSpan > 0.0)
            {
                const double newLoopQ = juce::jmax (1.0e-6,
                    (sourceBeatAtTime (source, offset + item.loopSourceSpan, bpm) - beat0)
                        * item.stretch);
                newLengthQ = item.oldLengthQ * newLoopQ / item.oldLoopQ;
                item.clip.setProperty (ids::loopLength, newLoopQ, &undo);
            }

            item.clip.setProperty (ids::length, newLengthQ, &undo);
            item.clip.setProperty (ids::fadeIn,
                                   juce::jlimit (0.0, newLengthQ, newLengthQ * item.fadeInFraction),
                                   &undo);
            item.clip.setProperty (ids::fadeOut,
                                   juce::jlimit (0.0, newLengthQ, newLengthQ * item.fadeOutFraction),
                                   &undo);
        }
    }

    std::vector<ProjectModel::WarpMarkerPoint> ProjectModel::getWarpMarkers (
        const ValueTree& source)
    {
        std::vector<WarpMarkerPoint> result;
        const auto markers = source.getChildWithName (ids::WarpMarkers);
        for (const auto marker : markers)
            if (marker.hasType (ids::WarpMarker))
                result.push_back ({ marker,
                                    juce::jmax (0.0, (double) marker.getProperty (ids::sourceTime, 0.0)),
                                    juce::jmax (0.0, (double) marker.getProperty (ids::warpBeat, 0.0)) });

        std::sort (result.begin(), result.end(), [] (const auto& a, const auto& b)
        {
            if (std::abs (a.sourceSeconds - b.sourceSeconds) >= 1.0e-12)
                return a.sourceSeconds < b.sourceSeconds;
            return a.beat < b.beat;
        });

        // Hand-edited/legacy XML must not be allowed to fold time backwards.
        // Keep the longest monotonic prefix and let the editor repair the rest.
        std::vector<WarpMarkerPoint> monotonic;
        for (const auto& marker : result)
            if ((monotonic.empty() || (marker.sourceSeconds > monotonic.back().sourceSeconds + 1.0e-6
                                       && marker.beat > monotonic.back().beat + 1.0e-6))
                && marker.sourceSeconds > 1.0e-6 && marker.beat > 1.0e-6)
                monotonic.push_back (marker);
        return monotonic;
    }

    ValueTree ProjectModel::addWarpMarker (ValueTree source, double sourceSeconds,
                                           double beat, double baseBpm)
    {
        if (! source.isValid() || source[ids::type].toString() != "audio")
            return {};
        sourceSeconds = juce::jmax (0.001, sourceSeconds);
        beat = juce::jmax (0.001, beat);

        auto current = getWarpMarkers (source);
        for (const auto& marker : current)
            if (std::abs (marker.sourceSeconds - sourceSeconds) < 0.001
                || std::abs (marker.beat - beat) < 0.001)
                return marker.tree;

        // Both axes must agree on ordering. A marker that would fold the map is
        // rejected rather than silently changing the user's requested beat.
        for (size_t i = 0; i < current.size(); ++i)
        {
            if (sourceSeconds < current[i].sourceSeconds && beat >= current[i].beat)
                return {};
            if (sourceSeconds > current[i].sourceSeconds && beat <= current[i].beat)
                return {};
        }

        if (! source.hasProperty (ids::warpBpm))
            source.setProperty (ids::warpBpm, juce::jlimit (20.0, 400.0, baseBpm), &undo);
        auto parent = source.getOrCreateChildWithName (ids::WarpMarkers, &undo);
        ValueTree marker (ids::WarpMarker);
        marker.setProperty (ids::id, newId(), nullptr);
        marker.setProperty (ids::sourceTime, sourceSeconds, nullptr);
        marker.setProperty (ids::warpBeat, beat, nullptr);
        parent.appendChild (marker, &undo);
        return marker;
    }

    void ProjectModel::setWarpMarkerSourceSeconds (ValueTree marker, double sourceSeconds)
    {
        if (! marker.hasType (ids::WarpMarker)) return;
        const double beat = marker.getProperty (ids::warpBeat, 0.0);
        double low = 0.001, high = std::numeric_limits<double>::max();
        const auto source = marker.getParent().getParent();
        for (const auto& other : getWarpMarkers (source))
        {
            if (other.tree == marker) continue;
            if (other.beat < beat) low = juce::jmax (low, other.sourceSeconds + 0.001);
            if (other.beat > beat) high = juce::jmin (high, other.sourceSeconds - 0.001);
        }
        marker.setProperty (ids::sourceTime, juce::jlimit (low, high, sourceSeconds), &undo);
    }

    void ProjectModel::removeWarpMarker (ValueTree marker)
    {
        if (marker.hasType (ids::WarpMarker) && marker.getParent().isValid())
            marker.getParent().removeChild (marker, &undo);
    }

    void ProjectModel::clearWarpMarkers (ValueTree source)
    {
        if (auto markers = source.getChildWithName (ids::WarpMarkers); markers.isValid())
            source.removeChild (markers, &undo);
        source.removeProperty (ids::warpBpm, &undo);
    }

    double ProjectModel::getSourceWarpBpm (const ValueTree& source, double fallbackBpm)
    {
        return juce::jlimit (20.0, 400.0,
            (double) source.getProperty (ids::warpBpm, juce::jlimit (20.0, 400.0, fallbackBpm)));
    }

    double ProjectModel::sourceBeatAtTime (const ValueTree& source, double sourceSeconds,
                                           double fallbackBpm)
    {
        sourceSeconds = juce::jmax (0.0, sourceSeconds);
        const double beatsPerSecond = getSourceWarpBpm (source, fallbackBpm) / 60.0;
        auto markers = getWarpMarkers (source);
        double timeA = 0.0, beatA = 0.0;
        for (const auto& marker : markers)
        {
            if (sourceSeconds <= marker.sourceSeconds)
            {
                const double f = (sourceSeconds - timeA) / (marker.sourceSeconds - timeA);
                return beatA + f * (marker.beat - beatA);
            }
            timeA = marker.sourceSeconds;
            beatA = marker.beat;
        }
        return beatA + (sourceSeconds - timeA) * beatsPerSecond;
    }

    double ProjectModel::sourceTimeAtBeat (const ValueTree& source, double beat,
                                           double fallbackBpm)
    {
        beat = juce::jmax (0.0, beat);
        const double secondsPerBeat = 60.0 / getSourceWarpBpm (source, fallbackBpm);
        auto markers = getWarpMarkers (source);
        double timeA = 0.0, beatA = 0.0;
        for (const auto& marker : markers)
        {
            if (beat <= marker.beat)
            {
                const double f = (beat - beatA) / (marker.beat - beatA);
                return timeA + f * (marker.sourceSeconds - timeA);
            }
            timeA = marker.sourceSeconds;
            beatA = marker.beat;
        }
        return timeA + (beat - beatA) * secondsPerBeat;
    }

    ProjectModel::ClipWarpMap ProjectModel::clipWarpMap (
        const ValueTree& clip, const ValueTree& source) const
    {
        ClipWarpMap map;
        map.outputSpanSeconds = clipLengthSeconds (clip);
        if (map.outputSpanSeconds <= 0.0)
            return map;

        const double offset = clipOffsetSeconds (clip);
        const double stretch = juce::jlimit (0.1, 10.0, getClipStretchRatio (clip));
        if (! getClipFollowTempo (clip))
        {
            map.sourceSpanSeconds = map.outputSpanSeconds / stretch;
            map.points = { { 0.0, 0.0 },
                           { map.sourceSpanSeconds, map.outputSpanSeconds } };
        }
        else
        {
            const double startQ = (double) clip.getProperty (ids::start, 0.0);
            const double lengthQ = (double) clip.getProperty (ids::length, 0.0);
            const double endQ = startQ + lengthQ;
            const double fallbackBpm = clip.getProperty (
                ids::originalBpm, getBpmAtSeconds (clipStartSeconds (clip)));
            const double sourceBeat0 = sourceBeatAtTime (source, offset, fallbackBpm);
            const double sourceBeat1 = sourceBeat0 + lengthQ / stretch;
            map.sourceSpanSeconds = juce::jmax (0.0,
                sourceTimeAtBeat (source, sourceBeat1, fallbackBpm) - offset);

            std::vector<double> quarters { startQ, endQ };
            const auto tempo = tempoMap();
            for (size_t i = 0; i < tempo.points.size(); ++i)
            {
                const auto& point = tempo.points[i];
                if (point.quarter > startQ && point.quarter < endQ)
                    quarters.push_back (point.quarter);
                if (! point.linearToNext || i + 1 >= tempo.points.size()) continue;
                const double a = juce::jmax (startQ, point.quarter);
                const double b = juce::jmin (endQ, tempo.points[i + 1].quarter);
                for (double q = std::ceil (a * 4.0) / 4.0; q < b; q += 0.25)
                    if (q > a + 1.0e-8) quarters.push_back (q);
            }
            for (const auto& marker : getWarpMarkers (source))
                if (marker.beat > sourceBeat0 && marker.beat < sourceBeat1)
                    quarters.push_back (startQ + (marker.beat - sourceBeat0) * stretch);

            std::sort (quarters.begin(), quarters.end());
            quarters.erase (std::unique (quarters.begin(), quarters.end(), [] (double a, double b)
                { return std::abs (a - b) < 1.0e-8; }), quarters.end());

            const double startSeconds = tempo.toSeconds (startQ);
            for (double q : quarters)
            {
                const double sourceBeat = sourceBeat0 + (q - startQ) / stretch;
                map.points.push_back ({
                    sourceTimeAtBeat (source, sourceBeat, fallbackBpm) - offset,
                    tempo.toSeconds (q) - startSeconds });
            }
            if (! map.points.empty())
            {
                map.points.front() = { 0.0, 0.0 };
                map.points.back() = { map.sourceSpanSeconds, map.outputSpanSeconds };
            }
        }

        for (size_t i = 0; i + 1 < map.points.size(); ++i)
        {
            const double sourceDelta = map.points[i + 1].sourceSeconds
                                     - map.points[i].sourceSeconds;
            const double outputDelta = map.points[i + 1].outputSeconds
                                     - map.points[i].outputSeconds;
            if (sourceDelta > 1.0e-8
                && std::abs (outputDelta / sourceDelta - 1.0) >= 1.0e-4)
            { map.needsWarp = true; break; }
        }
        return map;
    }

    double ProjectModel::clipSourceOffsetAtOutput (const ValueTree& clip,
                                                   double outputSecondsIntoClip) const
    {
        const double offset = clipOffsetSeconds (clip);
        const auto source = getSourceById (clip[ids::contentRef].toString());
        if (! source.isValid()) return offset + juce::jmax (0.0, outputSecondsIntoClip);

        if (source[ids::type].toString() == "midi")
        {
            // MIDI Sources live in quarter notes. Converting a timeline delta
            // through the BPM at the clip position and then interpreting it via
            // the song-start BPM changes the source offset whenever a tempo point
            // precedes the clip. Compose in beats and convert only at the public
            // seconds-facing boundary. Looping clips wrap within their authored
            // source window so a split keeps the audible phase.
            const double startQ = (double) clip.getProperty (ids::start, 0.0);
            const double offsetQ = (double) clip.getProperty (ids::contentOffset, 0.0);
            const double output = juce::jlimit (
                0.0, clipLengthSeconds (clip), outputSecondsIntoClip);
            double advancedQ = secondsToBeats (clipStartSeconds (clip) + output) - startQ;
            const double loopQ = (double) clip.getProperty (ids::loopLength, 0.0);
            if (loopQ > 1.0e-9)
            {
                advancedQ = std::fmod (juce::jmax (0.0, advancedQ), loopQ);
                if (loopQ - advancedQ < 1.0e-9)
                    advancedQ = 0.0;
            }
            return music::TempoMap (getBpm()).toSeconds (offsetQ + advancedQ);
        }

        double effectiveOutput = juce::jmax (0.0, outputSecondsIntoClip);
        const double loopSec = clipLoopLengthSeconds (clip);
        if (loopSec > 1.0e-9)
        {
            effectiveOutput = std::fmod (effectiveOutput, loopSec);
            if (loopSec - effectiveOutput < 1.0e-9)
                effectiveOutput = 0.0;
        }
        const auto map = clipWarpMap (clip, source);
        const double output = juce::jlimit (0.0, map.outputSpanSeconds, effectiveOutput);
        for (size_t i = 0; i + 1 < map.points.size(); ++i)
            if (output <= map.points[i + 1].outputSeconds)
            {
                const double span = map.points[i + 1].outputSeconds
                                  - map.points[i].outputSeconds;
                const double f = span > 1.0e-9
                    ? (output - map.points[i].outputSeconds) / span : 0.0;
                return offset + map.points[i].sourceSeconds
                     + f * (map.points[i + 1].sourceSeconds - map.points[i].sourceSeconds);
            }
        return offset + map.sourceSpanSeconds;
    }

    void ProjectModel::setClipFades (ValueTree clip, double fadeIn, double fadeOut,
                                     bool markAuto)
    {
        const double len = clipLengthSeconds (clip);
        setClipFadeInSeconds  (clip, juce::jlimit (0.0, len, fadeIn),  &undo);
        setClipFadeOutSeconds (clip, juce::jlimit (0.0, len, fadeOut), &undo);
        if (markAuto)
        {
            clip.setProperty (ids::autoFadeIn,  fadeIn  > 0.0, &undo);
            clip.setProperty (ids::autoFadeOut, fadeOut > 0.0, &undo);
        }
        else
        {
            // A manual gesture takes ownership of the fade.
            clip.setProperty (ids::autoFadeIn,  false, &undo);
            clip.setProperty (ids::autoFadeOut, false, &undo);
        }
    }

    int ProjectModel::countSourceRefs (const juce::String& sourceId) const
    {
        int n = 0;
        for (const auto track : tracks())
        {
            for (const auto clip : track.getChildWithName (ids::Clips))
                if (clip[ids::contentRef].toString() == sourceId)
                    ++n;
            for (const auto take : track.getChildWithName (ids::Takes))
                if (take[ids::contentRef].toString() == sourceId)
                    ++n;
            // A frozen track's original clips are intentionally dormant, not
            // dead. Count them so ordinary clip GC cannot remove the Sources
            // that Unfreeze must restore after a save/reopen cycle.
            const auto frozen = track.getChildWithName (ids::FreezeState);
            for (const auto clip : frozen.getChildWithName (ids::Clips))
                if (clip[ids::contentRef].toString() == sourceId)
                    ++n;
            for (const auto take : frozen.getChildWithName (ids::Takes))
                if (take[ids::contentRef].toString() == sourceId)
                    ++n;
        }
        for (const auto trayClip : clipTray())
            if (trayClip[ids::contentRef].toString() == sourceId)
                ++n;
        for (const auto slot : clipLauncher())
            if (slot[ids::contentRef].toString() == sourceId)
                ++n;
        return n;
    }

    ValueTree ProjectModel::glueClips (const juce::Array<ValueTree>& clips)
    {
        if (clips.size() < 2) return {};

        // Everything has to live on one track and be MIDI. Audio consolidation
        // is an offline RENDER, not a tree edit, so it is deliberately not
        // silently half-done here.
        auto track = clips[0].getParent().getParent();
        if (! track.isValid()) return {};

        double firstQ = std::numeric_limits<double>::max(), lastQ = 0.0;
        for (auto& c : clips)
        {
            if (! c.isValid() || c.getParent().getParent() != track) return {};
            auto src = getSourceById (c[ids::contentRef]);
            if (! src.isValid() || src[ids::type].toString() != "midi") return {};

            const double startQ = (double) c.getProperty (ids::start, 0.0);
            firstQ = juce::jmin (firstQ, startQ);
            lastQ  = juce::jmax (lastQ, startQ
                                         + (double) c.getProperty (ids::length, 0.0));
        }
        if (lastQ <= firstQ) return {};

        const auto gluedId = addMidiSource();
        auto glued = getSourceById (gluedId);

        // Flatten each clip's audible window into the new Source in quarter
        // notes. MIDI Source coordinates are musical time, so composing these
        // positions in seconds would shift material whenever a tempo point
        // sits between the clips. Loop repetitions and pattern-chain
        // variations must be materialised too; otherwise glue silently drops
        // everything after the first pass.
        for (auto& c : clips)
        {
            auto src = getSourceById (c[ids::contentRef]);
            const double clipStartQ = (double) c.getProperty (ids::start, 0.0);
            const double clipLenQ   = (double) c.getProperty (ids::length, 0.0);
            const double offsetQ    = (double) c.getProperty (ids::contentOffset, 0.0);
            const double loopLenQ   = (double) c.getProperty (ids::loopLength, 0.0);
            const double windowQ    = loopLenQ > 0.0 ? loopLenQ : clipLenQ;
            if (clipLenQ <= 0.0 || windowQ <= 0.0)
                continue;

            const bool flatteningLoop = loopLenQ > 0.0;
            const int numReps = flatteningLoop
                ? juce::jmax (1, (int) std::ceil (clipLenQ / loopLenQ)) : 1;
            const auto patternChain = getDrumPatternChain (c);

            for (int rep = 0; rep < numReps; ++rep)
            {
                const int variation = patternChain[
                    (size_t) (rep % (int) patternChain.size())];
                const auto patternSource = getDrumVariation (src, variation);
                const double repStartQ = (clipStartQ - firstQ) + rep * windowQ;
                const double repEndQ = juce::jmin ((clipStartQ - firstQ) + clipLenQ,
                                                   repStartQ + windowQ);

                // Match playback's stable chronological ordering so Previous
                // conditions and deterministic probability rolls are baked
                // consistently when a loop becomes ordinary notes.
                struct IndexedNote { ValueTree note; int sourceIndex = 0; };
                std::vector<IndexedNote> orderedNotes;
                int sourceIndex = 0;
                for (const auto note : getNotes (patternSource))
                    orderedNotes.push_back ({ note, sourceIndex++ });
                std::stable_sort (orderedNotes.begin(), orderedNotes.end(),
                    [] (const IndexedNote& a, const IndexedNote& b)
                    {
                        return (double) a.note.getProperty (ids::start, 0.0)
                             < (double) b.note.getProperty (ids::start, 0.0);
                    });

                bool previousFired = false;
                for (const auto& indexed : orderedNotes)
                {
                    const auto note = indexed.note;
                    const double sourceStartQ =
                        (double) note.getProperty (ids::start, 0.0);
                    if (sourceStartQ < offsetQ || sourceStartQ >= offsetQ + windowQ)
                        continue;

                    if (flatteningLoop)
                    {
                        const bool conditionPassed = music::conditionAllows (
                            getNoteCondition (note), getNoteConditionCycle (note), rep,
                            getFillMode(), previousFired);
                        const bool fired = conditionPassed && music::noteFires (
                            music::kProbabilitySeed, indexed.sourceIndex, rep,
                            getNoteProbability (note));
                        previousFired = fired;
                        if (! fired)
                            continue;
                    }

                    const double outputStartQ = repStartQ + (sourceStartQ - offsetQ);
                    if (outputStartQ >= repEndQ)
                        continue;
                    const double outputLengthQ = juce::jmin (
                        (double) note.getProperty (ids::length, 0.0),
                        repEndQ - outputStartQ);

                    auto fresh = addNoteBeats (glued, (int) note[ids::note],
                                               outputStartQ, outputLengthQ,
                                               (float) note[ids::velocity]);
                    setNoteChannel (fresh, getNoteChannel (note));
                    setNoteRatchet (fresh, getNoteRatchet (note));
                    for (const auto* prop : { &ids::scoreVoice, &ids::scoreStaff,
                                              &ids::scoreBeamGroup, &ids::scoreTuplets,
                                              &ids::scoreSlurs, &ids::scoreText,
                                              &ids::scoreTextPlacement, &ids::scoreArticulation,
                                              &ids::scoreDynamic })
                        if (note.hasProperty (*prop))
                            fresh.setProperty (*prop, note[*prop], &undo);
                    // A loop's probability/condition result is already baked
                    // into the materialised pass. An unlooped clip still owns
                    // those live fields and retains them unchanged.
                    if (! flatteningLoop)
                    {
                        setNoteProbability (fresh, getNoteProbability (note));
                        setNoteCondition (fresh, getNoteCondition (note),
                                          getNoteConditionCycle (note));
                    }
                    for (auto lane : getNoteExpressions (note))
                        for (auto point : lane)
                        {
                            const double expressionOffset =
                                (double) point.getProperty (ids::time, 0.0);
                            if (expressionOffset > outputLengthQ + 1.0e-9) continue;
                            auto copied = addNoteExpressionPoint (
                                fresh, lane[ids::paramRef].toString(), expressionOffset,
                                (float) point.getProperty (ids::value, 0.0f));
                            if (point.hasProperty (ids::curve))
                                copied.setProperty (ids::curve, point[ids::curve], &undo);
                        }
                }
            }

            // Controller lanes belong to the base Source (not a variation),
            // but follow the clip's same source window and loop repetitions.
            for (auto lane : getControllers (src))
            {
                const auto paramRef = lane[ids::paramRef].toString();
                auto targetLane = getOrCreateControllerLane (glued, paramRef);
                for (int rep = 0; rep < numReps; ++rep)
                {
                    const double repStartQ = (clipStartQ - firstQ) + rep * windowQ;
                    const double repEndQ = juce::jmin ((clipStartQ - firstQ) + clipLenQ,
                                                       repStartQ + windowQ);
                    for (auto point : lane)
                    {
                        const double sourceQ =
                            (double) point.getProperty (ids::time, 0.0);
                        if (sourceQ < offsetQ || sourceQ >= offsetQ + windowQ)
                            continue;
                        const double outputQ = repStartQ + (sourceQ - offsetQ);
                        if (outputQ >= repEndQ)
                            continue;
                        auto copied = addControllerPointBeats (
                            targetLane, outputQ,
                            (float) point.getProperty (ids::value, 0.0f));
                        if (point.hasProperty (ids::curve))
                            copied.setProperty (ids::curve, point[ids::curve], &undo);
                    }
                }
            }
        }

        const auto name = clips[0][ids::name].toString();
        for (auto& c : clips)
            removeClip (c);

        return addClip (track, gluedId, beatsToSeconds (firstQ),
                        beatSpanToSeconds (firstQ, lastQ - firstQ),
                        name.isEmpty() ? juce::String ("Glued") : name);
    }

    ValueTree ProjectModel::replaceClipsWithBounce (
        const juce::Array<ValueTree>& clips, const juce::File& renderedAudio,
        double startSeconds, double lengthSeconds, double sourceOffsetSeconds)
    {
        if (clips.isEmpty() || renderedAudio == juce::File()
            || startSeconds < 0.0 || lengthSeconds <= 0.0 || sourceOffsetSeconds < 0.0)
            return {};

        auto sourceTrack = trackForClip (clips.getFirst());
        if (! sourceTrack.isValid())
            return {};
        const auto kind = sourceTrack[ids::kind].toString();
        if (kind != "audio" && kind != "midi")
            return {};

        std::set<juce::String> clipIds;
        for (const auto& clip : clips)
        {
            if (! clip.isValid() || trackForClip (clip) != sourceTrack)
                return {};
            const auto clipId = clip[ids::id].toString();
            if (clipId.isEmpty() || ! clipIds.insert (clipId).second)
                return {};
        }

        const int sourceIndex = tracks().indexOf (sourceTrack);
        if (sourceIndex < 0)
            return {};

        const auto baseName = sourceTrack[ids::name].toString();
        auto outputTrack = addAudioTrack (baseName + " Bounce");
        if (sourceTrack.hasProperty (ids::colour))
            setTrackColour (outputTrack, (juce::uint32) (int) sourceTrack[ids::colour]);

        // addTrack appends; keep the printed result beside its source without
        // changing the order of anything else.
        const int appendedIndex = tracks().indexOf (outputTrack);
        const int wantedIndex = juce::jmin (sourceIndex + 1,
                                            tracks().getNumChildren() - 1);
        moveTrack (appendedIndex, wantedIndex);

        const auto sourceId = addAudioSource (renderedAudio);
        for (const auto& clip : clips)
            removeClip (clip);

        auto bounced = addClip (outputTrack, sourceId, startSeconds, lengthSeconds,
                                baseName + " (bounce)");
        setClipOffsetSeconds (bounced, sourceOffsetSeconds, &undo);
        return bounced;
    }

    bool ProjectModel::isTrackFrozen (const ValueTree& track)
    {
        return track.isValid() && track.getChildWithName (ids::FreezeState).isValid();
    }

    ValueTree ProjectModel::freezeTrackWithAudio (
        ValueTree track, const juce::File& renderedAudio,
        double lengthSeconds, double sourceOffsetSeconds)
    {
        if (! track.isValid() || track.getParent() != tracks()
            || isTrackFrozen (track) || renderedAudio == juce::File()
            || lengthSeconds <= 0.0 || sourceOffsetSeconds < 0.0)
            return {};

        const auto originalKind = track[ids::kind].toString();
        if (originalKind != "audio" && originalKind != "midi")
            return {};
        auto clips = track.getChildWithName (ids::Clips);
        if (! clips.isValid() || clips.getNumChildren() == 0)
            return {};

        ValueTree frozen (ids::FreezeState);
        frozen.setProperty (ids::kind, originalKind, nullptr);
        for (auto prop : { &ids::trimDb, &ids::polarity, &ids::hpHz })
            if (track.hasProperty (*prop))
                frozen.setProperty (*prop, track.getProperty (*prop), nullptr);
        frozen.addChild (clips.createCopy(), -1, nullptr);
        if (auto takes = track.getChildWithName (ids::Takes); takes.isValid())
            frozen.addChild (takes.createCopy(), -1, nullptr);
        if (auto plugins = getPlugins (track); plugins.isValid())
            frozen.addChild (plugins.createCopy(), -1, nullptr);

        // Publish the dormant references before deleting live clips, so their
        // Sources remain reachable throughout the transaction.
        track.addChild (frozen, -1, &undo);
        for (int i = clips.getNumChildren(); --i >= 0;)
            removeClip (clips.getChild (i));
        if (auto takes = track.getChildWithName (ids::Takes); takes.isValid())
            track.removeChild (takes, &undo);

        // Keep automation lanes intact: their stable plugin ids become live
        // again on Unfreeze. A plugin added now is a post-freeze insert and is
        // appended after the restored chain later.
        if (auto plugins = getPlugins (track); plugins.isValid())
            track.removeChild (plugins, &undo);

        track.setProperty (ids::kind, "audio", &undo);
        track.removeProperty (ids::trimDb, &undo);
        track.removeProperty (ids::polarity, &undo);
        track.removeProperty (ids::hpHz, &undo);

        const auto sourceId = addAudioSource (renderedAudio);
        auto bounced = addClip (track, sourceId, 0.0, lengthSeconds,
                                track[ids::name].toString() + " (frozen)");
        setClipOffsetSeconds (bounced, sourceOffsetSeconds, &undo);
        return bounced;
    }

    bool ProjectModel::unfreezeTrack (ValueTree track)
    {
        if (! track.isValid() || track.getParent() != tracks())
            return false;
        auto frozen = track.getChildWithName (ids::FreezeState);
        if (! frozen.isValid())
            return false;

        // Preserve inserts intentionally added after freezing. They processed
        // the frozen audio after the printed chain, so that same order remains
        // correct when the original chain is restored.
        ValueTree postFreezePlugins;
        if (auto livePlugins = getPlugins (track); livePlugins.isValid())
            postFreezePlugins = livePlugins.createCopy();

        if (auto clips = track.getChildWithName (ids::Clips); clips.isValid())
            for (int i = clips.getNumChildren(); --i >= 0;)
                removeClip (clips.getChild (i));
        if (auto plugins = getPlugins (track); plugins.isValid())
            track.removeChild (plugins, &undo);

        if (auto originalClips = frozen.getChildWithName (ids::Clips);
            originalClips.isValid())
        {
            auto liveClips = track.getOrCreateChildWithName (ids::Clips, &undo);
            for (const auto clip : originalClips)
                liveClips.addChild (clip.createCopy(), -1, &undo);
        }
        if (auto originalTakes = frozen.getChildWithName (ids::Takes);
            originalTakes.isValid())
            track.addChild (originalTakes.createCopy(), -1, &undo);

        ValueTree restoredPlugins (ids::Plugins);
        if (auto originals = frozen.getChildWithName (ids::Plugins); originals.isValid())
            for (const auto plugin : originals)
                restoredPlugins.addChild (plugin.createCopy(), -1, nullptr);
        if (postFreezePlugins.isValid())
            for (const auto plugin : postFreezePlugins)
                restoredPlugins.addChild (plugin.createCopy(), -1, nullptr);
        if (restoredPlugins.getNumChildren() > 0)
            track.addChild (restoredPlugins, -1, &undo);

        track.setProperty (ids::kind, frozen.getProperty (ids::kind, "audio"), &undo);
        for (auto prop : { &ids::trimDb, &ids::polarity, &ids::hpHz })
        {
            track.removeProperty (*prop, &undo);
            if (frozen.hasProperty (*prop))
                track.setProperty (*prop, frozen.getProperty (*prop), &undo);
        }
        track.removeChild (frozen, &undo);
        return true;
    }

    void ProjectModel::clearClipRange (ValueTree track, double from, double to)
    {
        if (! track.isValid() || to <= from)
            return;

        auto clips = track.getChildWithName (ids::Clips);
        if (! clips.isValid())
            return;

        // Walk backwards: the loop removes and splits as it goes, and a
        // forward index would skip a clip every time one disappeared.
        for (int i = clips.getNumChildren(); --i >= 0;)
        {
            auto clip = clips.getChild (i);
            const double s = clipStartSeconds (clip);
            const double e = s + clipLengthSeconds (clip);

            if (e <= from || s >= to)
                continue;                       // outside the punch entirely

            if (s >= from && e <= to)
            {
                removeClip (clip);              // wholly inside
            }
            else if (s < from && e > to)
            {
                // Spans the whole punch: split at both edges, then drop the
                // middle. splitClip returns the RIGHT half each time.
                if (auto right = splitClipImpl (clip, from); right.isValid())
                    if (auto tail = splitClipImpl (right, to); tail.isValid())
                        removeClip (right);     // `right` is now just the middle
            }
            else if (s < from)
            {
                // Overlaps the start: same content, just shorter.
                trimClip (clip, s, from - s, clipOffsetSeconds (clip));
            }
            else
            {
                // Overlaps the end: start later, and slide the content offset by
                // the same amount so the audio does not shift under the clip.
                trimClip (clip, to, e - to, clipSourceOffsetAtOutput (clip, to - s));
            }
        }
    }

    void ProjectModel::removeClip (ValueTree clip)
    {
        const auto sourceId = clip[ids::contentRef].toString();
        clip.getParent().removeChild (clip, &undo);

        // Reference-count GC: a Source nobody points at any more goes too
        // (undoably, so undo restores both clip and Source together).
        if (countSourceRefs (sourceId) == 0)
            if (auto source = getSourceById (sourceId); source.isValid())
                sources().removeChild (source, &undo);
    }

    juce::Array<juce::ValueTree> ProjectModel::removeClipWithEditGroup (ValueTree clip)
    {
        juce::Array<juce::ValueTree> affectedTracks;
        if (! clip.isValid())
            return affectedTracks;

        const auto peers = findEditGroupPeerClips (clip);
        for (const auto& peer : peers)
        {
            if (! peer.isValid())
                continue;
            auto tr = peer.getParent().getParent();
            if (tr.isValid() && ! affectedTracks.contains (tr))
                affectedTracks.add (tr);
            removeClip (peer);
        }
        return affectedTracks;
    }

    // ── Phase-locked multi-track edit & comp groups ───────────────────────────
    ValueTree ProjectModel::editGroups() const
    {
        auto result = state.getChildWithName (ids::EditGroups);
        if (! result.isValid())
        {
            result = ValueTree (ids::EditGroups);
            const_cast<ValueTree&> (state).appendChild (result, nullptr);
        }
        return result;
    }

    ValueTree ProjectModel::addEditGroup (const juce::String& requestedName,
                                          bool phaseLock,
                                          bool linkEdit,
                                          bool linkComp)
    {
        auto parent = editGroups();
        auto base = requestedName.trim();
        if (base.isEmpty())
            base = "Group " + juce::String (parent.getNumChildren() + 1);

        auto unique = base;
        for (int suffix = 2;; ++suffix)
        {
            bool exists = false;
            for (const auto item : parent)
                exists = exists || item[ids::name].toString() == unique;
            if (! exists)
                break;
            unique = base + " " + juce::String (suffix);
        }

        beginUndoStep ("Add edit group");
        ValueTree group (ids::EditGroup);
        group.setProperty (ids::id, newId(), nullptr);
        group.setProperty (ids::name, unique, nullptr);
        group.setProperty (ids::enabled, true, nullptr);
        group.setProperty (ids::phaseLock, phaseLock, nullptr);
        group.setProperty (ids::linkEdit, linkEdit, nullptr);
        group.setProperty (ids::linkComp, linkComp, nullptr);
        parent.appendChild (group, &undo);
        return group;
    }

    void ProjectModel::removeEditGroup (ValueTree group)
    {
        if (! group.hasType (ids::EditGroup))
            return;
        const auto gid = group[ids::id].toString();
        beginUndoStep ("Delete edit group");
        for (auto tr : tracks())
            if (tr[ids::editGroupRef].toString() == gid)
                tr.removeProperty (ids::editGroupRef, &undo);
        group.getParent().removeChild (group, &undo);
    }

    void ProjectModel::setEditGroupName (ValueTree group, const juce::String& name)
    {
        if (! group.hasType (ids::EditGroup)) return;
        const auto trimmed = name.trim();
        if (trimmed.isEmpty()) return;
        group.setProperty (ids::name, trimmed, &undo);
    }

    void ProjectModel::setEditGroupEnabled (ValueTree group, bool enabled)
    {
        if (group.hasType (ids::EditGroup))
            group.setProperty (ids::enabled, enabled, &undo);
    }

    void ProjectModel::setEditGroupPhaseLock (ValueTree group, bool phaseLock)
    {
        if (group.hasType (ids::EditGroup))
            group.setProperty (ids::phaseLock, phaseLock, &undo);
    }

    void ProjectModel::setEditGroupLinkEdit (ValueTree group, bool linkEdit)
    {
        if (group.hasType (ids::EditGroup))
            group.setProperty (ids::linkEdit, linkEdit, &undo);
    }

    void ProjectModel::setEditGroupLinkComp (ValueTree group, bool linkComp)
    {
        if (group.hasType (ids::EditGroup))
            group.setProperty (ids::linkComp, linkComp, &undo);
    }

    ValueTree ProjectModel::getEditGroupById (const juce::String& groupId) const
    {
        if (groupId.isEmpty())
            return {};
        const auto container = state.getChildWithName (ids::EditGroups);
        if (! container.isValid())
            return {};
        for (const auto group : container)
            if (group[ids::id].toString() == groupId)
                return group;
        return {};
    }

    bool ProjectModel::isEditGroupEnabled (const ValueTree& group)
    {
        return group.hasType (ids::EditGroup) && (bool) group.getProperty (ids::enabled, true);
    }

    bool ProjectModel::isEditGroupPhaseLocked (const ValueTree& group)
    {
        return group.hasType (ids::EditGroup) && (bool) group.getProperty (ids::phaseLock, true);
    }

    bool ProjectModel::isEditGroupEditLinked (const ValueTree& group)
    {
        return group.hasType (ids::EditGroup) && (bool) group.getProperty (ids::linkEdit, true);
    }

    bool ProjectModel::isEditGroupCompLinked (const ValueTree& group)
    {
        return group.hasType (ids::EditGroup) && (bool) group.getProperty (ids::linkComp, true);
    }

    void ProjectModel::setTrackEditGroup (ValueTree track, const juce::String& groupId)
    {
        if (! track.hasType (ids::Track))
            return;
        const auto kind = track[ids::kind].toString();
        if (kind != "audio" && kind != "midi")
            return;

        if (groupId.isEmpty() || ! getEditGroupById (groupId).isValid())
        {
            track.removeProperty (ids::editGroupRef, &undo);
            return;
        }
        track.setProperty (ids::editGroupRef, groupId, &undo);
    }

    juce::String ProjectModel::getTrackEditGroup (const ValueTree& track)
    {
        return track.hasType (ids::Track) ? track[ids::editGroupRef].toString() : juce::String();
    }

    juce::Array<juce::ValueTree> ProjectModel::tracksInEditGroup (const juce::String& groupId) const
    {
        juce::Array<juce::ValueTree> result;
        if (groupId.isEmpty())
            return result;
        for (const auto tr : tracks())
            if (tr[ids::editGroupRef].toString() == groupId)
                result.add (tr);
        return result;
    }

    juce::Array<juce::ValueTree> ProjectModel::activeEditGroupPeers (const ValueTree& track,
                                                                     bool forComp) const
    {
        juce::Array<juce::ValueTree> result;
        if (! track.hasType (ids::Track))
            return result;
        result.add (track);

        const auto gid = getTrackEditGroup (track);
        if (gid.isEmpty())
            return result;
        const auto group = getEditGroupById (gid);
        if (! isEditGroupEnabled (group))
            return result;
        if (forComp ? ! isEditGroupCompLinked (group) : ! isEditGroupEditLinked (group))
            return result;

        for (const auto tr : tracks())
            if (tr != track && tr[ids::editGroupRef].toString() == gid)
                result.add (tr);
        return result;
    }

    juce::Array<juce::ValueTree> ProjectModel::findEditGroupPeerClips (const ValueTree& clip) const
    {
        juce::Array<juce::ValueTree> result;
        if (! clip.hasType (ids::Clip))
            return result;
        result.add (clip);

        const auto track = clip.getParent().getParent();
        const auto peers = activeEditGroupPeers (track, false);
        if (peers.size() <= 1)
            return result;

        const auto group = getEditGroupById (getTrackEditGroup (track));
        const bool phaseLocked = isEditGroupPhaseLocked (group);
        const double start = clipStartSeconds (clip);
        const double end   = start + clipLengthSeconds (clip);
        const double tol   = phaseLocked ? 2.0e-3 : 5.0e-2;

        for (const auto& peerTrack : peers)
        {
            if (peerTrack == track)
                continue;
            ValueTree bestMatch;
            double bestError = std::numeric_limits<double>::max();
            for (const auto candidate : peerTrack.getChildWithName (ids::Clips))
            {
                const double cs = clipStartSeconds (candidate);
                const double ce = cs + clipLengthSeconds (candidate);
                const double err = std::abs (cs - start) + std::abs (ce - end);
                if (std::abs (cs - start) <= tol && std::abs (ce - end) <= tol
                    && err < bestError)
                {
                    bestError = err;
                    bestMatch = candidate;
                }
            }
            if (bestMatch.isValid())
                result.add (bestMatch);
        }
        return result;
    }

    juce::Array<juce::ValueTree> ProjectModel::findEditGroupPeerTakes (const ValueTree& takeClip) const
    {
        juce::Array<juce::ValueTree> result;
        auto takes = takeClip.getParent();
        auto track = takes.getParent();
        if (! takes.hasType (ids::Takes) || ! track.hasType (ids::Track))
            return result;

        const auto peers = activeEditGroupPeers (track, true);
        if (peers.size() <= 1)
            return result;

        const double start = clipStartSeconds (takeClip);
        const double end   = start + clipLengthSeconds (takeClip);
        const double tol   = 5.0e-3;
        const auto leaderGroup = takeClip[ids::takeGroup].toString();

        // Determine the 0-based index of `takeClip` among takes on its own track
        // covering the same take region. Simultaneous multi-track recordings
        // stash takes in lockstep order, so index matching is exact and stable.
        int leaderIndex = -1;
        int matchIdx = 0;
        for (const auto candidate : takes)
        {
            const bool sameGroup = leaderGroup.isNotEmpty()
                                && candidate[ids::takeGroup].toString() == leaderGroup;
            const double cs = clipStartSeconds (candidate);
            const double ce = cs + clipLengthSeconds (candidate);
            const bool sameSpan = std::abs (cs - start) <= tol && std::abs (ce - end) <= tol;
            if (sameGroup || sameSpan)
            {
                if (candidate == takeClip)
                {
                    leaderIndex = matchIdx;
                    break;
                }
                ++matchIdx;
            }
        }
        if (leaderIndex < 0)
            return result;

        for (const auto& peerTrack : peers)
        {
            if (peerTrack == track)
                continue;
            const auto peerTakes = getTakes (peerTrack);
            if (! peerTakes.isValid())
                continue;
            std::vector<ValueTree> regionTakes;
            for (const auto candidate : peerTakes)
            {
                const double cs = clipStartSeconds (candidate);
                const double ce = cs + clipLengthSeconds (candidate);
                if (std::abs (cs - start) <= tol && std::abs (ce - end) <= tol)
                    regionTakes.push_back (candidate);
            }
            if (leaderIndex < (int) regionTakes.size())
                result.add (regionTakes[(size_t) leaderIndex]);
        }
        return result;
    }

    ValueTree ProjectModel::addWarpMarkerForClip (ValueTree clip, double sourceSeconds,
                                                  double beat, double baseBpm)
    {
        if (! clip.hasType (ids::Clip))
            return {};
        auto leaderSource = getSourceById (clip[ids::contentRef].toString());
        if (! leaderSource.isValid())
            return {};

        const double leaderOffset = clipOffsetSeconds (clip);
        const double relFromClip = sourceSeconds - leaderOffset;
        auto created = addWarpMarker (leaderSource, sourceSeconds, beat, baseBpm);
        if (! created.isValid())
            return {};

        std::set<juce::String> seenSources { leaderSource[ids::id].toString() };
        for (const auto& peer : findEditGroupPeerClips (clip))
        {
            if (peer == clip) continue;
            const auto sid = peer[ids::contentRef].toString();
            if (! seenSources.insert (sid).second) continue;
            if (auto peerSource = getSourceById (sid); peerSource.isValid())
            {
                const double peerSrcSec = juce::jmax (0.0, clipOffsetSeconds (peer) + relFromClip);
                addWarpMarker (peerSource, peerSrcSec, beat, baseBpm);
            }
        }
        return created;
    }

    void ProjectModel::moveWarpMarkerForClip (ValueTree clip, int markerIndex,
                                              double newSourceSeconds)
    {
        if (! clip.hasType (ids::Clip))
            return;
        auto leaderSource = getSourceById (clip[ids::contentRef].toString());
        const auto leaderMarkers = getWarpMarkers (leaderSource);
        if (markerIndex < 0 || markerIndex >= (int) leaderMarkers.size())
            return;

        const double targetBeat = leaderMarkers[(size_t) markerIndex].beat;
        const double deltaSec = newSourceSeconds - leaderMarkers[(size_t) markerIndex].sourceSeconds;
        setWarpMarkerSourceSeconds (leaderMarkers[(size_t) markerIndex].tree, newSourceSeconds);

        std::set<juce::String> seenSources { leaderSource[ids::id].toString() };
        for (const auto& peer : findEditGroupPeerClips (clip))
        {
            if (peer == clip) continue;
            const auto sid = peer[ids::contentRef].toString();
            if (! seenSources.insert (sid).second) continue;
            if (auto peerSource = getSourceById (sid); peerSource.isValid())
            {
                const auto peerMarkers = getWarpMarkers (peerSource);
                // Match by beat first (phase-locked grid); fall back to markerIndex.
                int matchIdx = -1;
                for (int i = 0; i < (int) peerMarkers.size(); ++i)
                    if (std::abs (peerMarkers[(size_t) i].beat - targetBeat) <= 1.0e-4)
                    {
                        matchIdx = i;
                        break;
                    }
                if (matchIdx < 0 && markerIndex < (int) peerMarkers.size())
                    matchIdx = markerIndex;
                if (matchIdx >= 0)
                    setWarpMarkerSourceSeconds (peerMarkers[(size_t) matchIdx].tree,
                        juce::jmax (1.0e-4, peerMarkers[(size_t) matchIdx].sourceSeconds + deltaSec));
            }
        }
    }

    void ProjectModel::removeWarpMarkerForClip (ValueTree clip, int markerIndex)
    {
        if (! clip.hasType (ids::Clip))
            return;
        auto leaderSource = getSourceById (clip[ids::contentRef].toString());
        const auto leaderMarkers = getWarpMarkers (leaderSource);
        if (markerIndex < 0 || markerIndex >= (int) leaderMarkers.size())
            return;

        const double targetBeat = leaderMarkers[(size_t) markerIndex].beat;
        removeWarpMarker (leaderMarkers[(size_t) markerIndex].tree);

        std::set<juce::String> seenSources { leaderSource[ids::id].toString() };
        for (const auto& peer : findEditGroupPeerClips (clip))
        {
            if (peer == clip) continue;
            const auto sid = peer[ids::contentRef].toString();
            if (! seenSources.insert (sid).second) continue;
            if (auto peerSource = getSourceById (sid); peerSource.isValid())
            {
                const auto peerMarkers = getWarpMarkers (peerSource);
                for (const auto& pm : peerMarkers)
                    if (std::abs (pm.beat - targetBeat) <= 1.0e-4)
                    {
                        removeWarpMarker (pm.tree);
                        break;
                    }
            }
        }
    }

    void ProjectModel::clearWarpMarkersForClip (ValueTree clip)
    {
        if (! clip.hasType (ids::Clip))
            return;
        auto leaderSource = getSourceById (clip[ids::contentRef].toString());
        if (! leaderSource.isValid())
            return;
        clearWarpMarkers (leaderSource);

        std::set<juce::String> seenSources { leaderSource[ids::id].toString() };
        for (const auto& peer : findEditGroupPeerClips (clip))
        {
            if (peer == clip) continue;
            const auto sid = peer[ids::contentRef].toString();
            if (! seenSources.insert (sid).second) continue;
            if (auto peerSource = getSourceById (sid); peerSource.isValid())
                clearWarpMarkers (peerSource);
        }
    }

    // ── Comp takes ───────────────────────────────────────────────────────────────
    juce::ValueTree ProjectModel::getTakes (const ValueTree& track)
    {
        return track.getChildWithName (ids::Takes);
    }

    void ProjectModel::stashAsTake (ValueTree clip, const juce::String& group)
    {
        auto clips = clip.getParent();          // Clips node
        auto track = clips.getParent();
        if (! track.isValid())
            return;
        clip.setProperty (ids::takeGroup, group, &undo);
        auto takes = track.getOrCreateChildWithName (ids::Takes, &undo);
        clips.removeChild (clip, &undo);        // clip is ref-counted, survives the move
        takes.appendChild (clip, &undo);
    }

    void ProjectModel::recordTakeStash (ValueTree track, ValueTree newClip)
    {
        const double ns = clipStartSeconds (newClip);
        const double ne = ns + clipLengthSeconds (newClip);
        auto clips = track.getChildWithName (ids::Clips);

        std::vector<ValueTree> overlapping;
        juce::String group;
        for (auto c : clips)
            if (c != newClip)
            {
                const double cs = clipStartSeconds (c);
                const double ce = cs + clipLengthSeconds (c);
                if (ns < ce && cs < ne)   // regions overlap → alternative takes of the same part
                {
                    overlapping.push_back (c);
                    if (group.isEmpty() && c[ids::takeGroup].toString().isNotEmpty())
                        group = c[ids::takeGroup].toString();
                }
            }

        if (overlapping.empty())
            return;
        if (group.isEmpty())
            group = newId();

        newClip.setProperty (ids::takeGroup, group, &undo);
        for (auto& c : overlapping)
            stashAsTake (c, group);   // the new recording stays active; the old ones become takes
    }

    void ProjectModel::activateTake (ValueTree takeClip)
    {
        auto takes = takeClip.getParent();
        auto track = takes.getParent();
        if (! takes.hasType (ids::Takes) || ! track.hasType (ids::Track))
            return;

        // Resolve phase-locked peer takes before mutating any track so indices stay aligned.
        const auto peerTakes = findEditGroupPeerTakes (takeClip);

        beginUndoStep ("Pick take");
        activateTakeSingle (takeClip);
        for (auto peerTake : peerTakes)
            activateTakeSingle (peerTake);
    }

    void ProjectModel::activateTakeSingle (ValueTree takeClip)
    {
        const auto group = takeClip[ids::takeGroup].toString();
        auto takes = takeClip.getParent();      // Takes node
        auto track = takes.getParent();
        if (! track.isValid())
            return;
        auto clips = track.getChildWithName (ids::Clips);

        bool isRegionalComp = false;
        for (auto c : clips)
            if (c[ids::takeGroup].toString() == group
                && (bool) c.getProperty (ids::compSegment, false))
                isRegionalComp = true;

        if (isRegionalComp)
        {
            // A quick-swipe comp consists of disposable linked regions; every
            // original full pass is already in Takes. Remove the composite and
            // promote the chosen full pass instead of polluting the take lanes
            // with fragments.
            for (int i = clips.getNumChildren(); --i >= 0;)
            {
                auto c = clips.getChild (i);
                if (c[ids::takeGroup].toString() == group)
                    removeClip (c);
            }
            takeClip.removeProperty (ids::compSegment, &undo);
            takes.removeChild (takeClip, &undo);
            clips.appendChild (takeClip, &undo);
            return;
        }

        // Demote the group's current active clip (if any) back into the stash.
        for (auto c : clips)
            if (c[ids::takeGroup].toString() == group)
            {
                clips.removeChild (c, &undo);
                takes.appendChild (c, &undo);
                break;
            }
        takes.removeChild (takeClip, &undo);
        clips.appendChild (takeClip, &undo);
    }

    ValueTree ProjectModel::compTakeRange (ValueTree takeClip, double from, double to)
    {
        auto takes = takeClip.getParent();
        auto track = takes.getParent();
        if (! takes.hasType (ids::Takes) || ! track.hasType (ids::Track))
            return {};

        const auto group = takeClip[ids::takeGroup].toString();
        if (group.isEmpty())
            return {};

        const double takeStart = clipStartSeconds (takeClip);
        const double takeEnd = takeStart + clipLengthSeconds (takeClip);
        from = juce::jmax (takeStart, from);
        to   = juce::jmin (takeEnd, to);
        if (to - from < 0.05)
            return {};

        // Resolve phase-locked peer takes BEFORE archiving/splitting so every
        // member track swipes the identical [from, to) slice in one undo step.
        const auto peerTakes = findEditGroupPeerTakes (takeClip);

        beginUndoStep ("Comp take region");
        auto selected = compTakeRangeSingle (takeClip, from, to);
        if (selected.isValid())
            for (auto peerTake : peerTakes)
                compTakeRangeSingle (peerTake, from, to);
        return selected;
    }

    ValueTree ProjectModel::compTakeRangeSingle (ValueTree takeClip, double from, double to)
    {
        auto takes = takeClip.getParent();
        auto track = takes.getParent();
        if (! takes.hasType (ids::Takes) || ! track.hasType (ids::Track))
            return {};

        const auto group = takeClip[ids::takeGroup].toString();
        if (group.isEmpty())
            return {};

        const double takeStart = clipStartSeconds (takeClip);
        const double takeEnd = takeStart + clipLengthSeconds (takeClip);
        from = juce::jmax (takeStart, from);
        to   = juce::jmin (takeEnd, to);
        if (to - from < 0.05)
            return {};

        auto clips = track.getChildWithName (ids::Clips);

        // The first regional edit turns the active full pass into a composite.
        // Archive that full pass once before splitting it so swiping can always
        // return to every original performance later.
        std::vector<ValueTree> activeGroup;
        bool alreadyComposite = false;
        for (auto c : clips)
            if (c[ids::takeGroup].toString() == group)
            {
                activeGroup.push_back (c);
                alreadyComposite = alreadyComposite
                    || (bool) c.getProperty (ids::compSegment, false);
            }
        if (! alreadyComposite && activeGroup.size() == 1)
        {
            auto full = activeGroup.front();
            bool archived = false;
            for (auto candidate : takes)
                archived = archived
                    || (candidate[ids::contentRef] == full[ids::contentRef]
                        && std::abs (clipStartSeconds (candidate) - clipStartSeconds (full)) < 1.0e-6
                        && std::abs (clipLengthSeconds (candidate) - clipLengthSeconds (full)) < 1.0e-6
                        && std::abs (clipOffsetSeconds (candidate) - clipOffsetSeconds (full)) < 1.0e-6);
            if (! archived)
            {
                auto saved = full.createCopy();
                saved.setProperty (ids::id, newId(), nullptr);
                saved.removeProperty (ids::compSegment, nullptr);
                takes.appendChild (saved, &undo);
            }
        }

        // Punch a hole only in the active regions from this take group. Other
        // clips on the track are unrelated arrangement material and untouched.
        for (int i = clips.getNumChildren(); --i >= 0;)
        {
            auto clip = clips.getChild (i);
            if (clip[ids::takeGroup].toString() != group)
                continue;
            const double s = clipStartSeconds (clip);
            const double e = s + clipLengthSeconds (clip);
            if (e <= from || s >= to)
                continue;

            if (s >= from && e <= to)
            {
                removeClip (clip);
            }
            else if (s < from && e > to)
            {
                if (auto middle = splitClipImpl (clip, from); middle.isValid())
                    if (auto tail = splitClipImpl (middle, to); tail.isValid())
                        removeClip (middle);
            }
            else if (s < from)
            {
                trimClip (clip, s, from - s, clipOffsetSeconds (clip));
            }
            else
            {
                trimClip (clip, to, e - to, clipSourceOffsetAtOutput (clip, to - s));
            }
        }

        auto selected = takeClip.createCopy();
        selected.setProperty (ids::id, newId(), nullptr);
        selected.setProperty (ids::compSegment, true, nullptr);
        const double compOffsetQ = secondsToBeats (from)
                                 - (double) takeClip.getProperty (ids::start, 0.0);
        shiftClipAutomationPoints (selected, -compOffsetQ, nullptr);
        setClipStartSeconds (selected, from, nullptr);
        setClipLengthSeconds (selected, to - from, nullptr);
        setClipOffsetSeconds (selected,
            clipSourceOffsetAtOutput (takeClip, from - takeStart), nullptr);
        setClipFadeInSeconds  (selected, 0.0, nullptr);
        setClipFadeOutSeconds (selected, 0.0, nullptr);
        clips.appendChild (selected, &undo);

        // Mark the preserved left/right regions too, so a later whole-take
        // click recognises and replaces the complete composite in one action.
        for (auto c : clips)
            if (c[ids::takeGroup].toString() == group)
                c.setProperty (ids::compSegment, true, &undo);
        return selected;
    }

    juce::ValueTree ProjectModel::duplicateClipCopy (ValueTree clip)
    {
        // Copy = duplicate the SOURCE too, so edits to one never touch the other.
        auto source = getSourceById (clip[ids::contentRef]);
        jassert (source.isValid());

        auto newSource = source.createCopy();
        newSource.setProperty (ids::id, newId(), nullptr);
        sources().appendChild (newSource, &undo);

        auto newClip = clip.createCopy();
        newClip.setProperty (ids::id, newId(), nullptr);
        newClip.setProperty (ids::contentRef, newSource[ids::id], nullptr);
        setClipStartSeconds (newClip,
                             clipStartSeconds (clip) + clipLengthSeconds (clip), nullptr);
        clip.getParent().appendChild (newClip, &undo);
        return newClip;
    }

    juce::ValueTree ProjectModel::duplicateClipClone (ValueTree clip)
    {
        // Clone = SHARE the Source id. Edit the content of one, all follow.
        auto newClip = clip.createCopy();
        newClip.setProperty (ids::id, newId(), nullptr);
        setClipStartSeconds (newClip,
                             clipStartSeconds (clip) + clipLengthSeconds (clip), nullptr);
        clip.getParent().appendChild (newClip, &undo);
        return newClip;
    }

    void ProjectModel::copyClipsToClipboard (const juce::Array<ValueTree>& clips)
    {
        clipboard.removeAllChildren (nullptr);
        if (clips.isEmpty()) return;

        // Anchor everything to the earliest clip and the topmost track it came
        // from, so paste can rebuild the same shape somewhere else.
        double earliestQ = std::numeric_limits<double>::max();
        int    topTrack = std::numeric_limits<int>::max();
        bool   foundValidClip = false;
        for (const auto& c : clips)
        {
            if (! c.isValid()) continue;
            foundValidClip = true;
            earliestQ = juce::jmin (
                earliestQ, (double) c.getProperty (ids::start, 0.0));
            if (auto tr = trackForClip (c); tr.isValid())
                topTrack = juce::jmin (topTrack, tracks().indexOf (tr));
        }
        if (! foundValidClip) return;

        for (const auto& c : clips)
        {
            if (! c.isValid()) continue;
            auto tr = trackForClip (c);
            if (! tr.isValid()) continue;

            auto entry = c.createCopy();
            entry.setProperty ("clipboardBeatOffset",
                               (double) c.getProperty (ids::start, 0.0) - earliestQ,
                               nullptr);
            entry.setProperty ("clipboardTrackDelta", tracks().indexOf (tr) - topTrack, nullptr);

            // Carry the Source itself, not a reference to it: the original can
            // be deleted (cut) before the paste happens.
            if (auto src = getSourceById (c[ids::contentRef]); src.isValid())
                entry.appendChild (src.createCopy(), nullptr);

            clipboard.appendChild (entry, nullptr);
        }
    }

    juce::Array<juce::ValueTree> ProjectModel::pasteClipboard (ValueTree destTrack, double atSeconds)
    {
        juce::Array<ValueTree> pasted;
        if (! destTrack.isValid() || clipboard.getNumChildren() == 0)
            return pasted;

        const int destIndex = tracks().indexOf (destTrack);
        if (destIndex < 0) return pasted;

        beginUndoStep ("Paste clips");
        const double pasteAnchorQ = secondsToBeats (juce::jmax (0.0, atSeconds));

        // A pasted selection is independent from the originals, but any
        // intentional links inside the selection remain links. Clone each
        // distinct stored Source once rather than forking two copied clones
        // into unrelated content.
        std::map<juce::String, juce::String> sourceIds;
        for (const auto entry : clipboard)
        {
            auto storedSource = entry.getChildWithName (ids::Source);
            if (! storedSource.isValid()) continue;

            // Land on the track the same distance below the paste target as it
            // was below the topmost copied track; clamp so a paste near the
            // bottom stacks on the last track rather than vanishing.
            const int wanted = destIndex + (int) entry["clipboardTrackDelta"];
            auto track = tracks().getChild (juce::jlimit (0, tracks().getNumChildren() - 1, wanted));
            if (! track.isValid()) continue;

            // Only audio/MIDI tracks can hold clips, and clip type must match.
            const auto trackKind  = track[ids::kind].toString();
            const auto sourceType = storedSource[ids::type].toString();
            if ((trackKind != "audio" && trackKind != "midi")
                || (trackKind == "audio" && sourceType != "audio")
                || (trackKind == "midi" && sourceType != "midi"))
                continue;

            const auto oldSourceId = storedSource[ids::id].toString();
            juce::String newSourceId;
            if (const auto found = sourceIds.find (oldSourceId); found != sourceIds.end())
            {
                newSourceId = found->second;
            }
            else
            {
                auto newSource = storedSource.createCopy();
                newSourceId = newId();
                newSource.setProperty (ids::id, newSourceId, nullptr);
                sources().appendChild (newSource, &undo);
                sourceIds.emplace (oldSourceId, newSourceId);
            }

            auto newClip = entry.createCopy();
            newClip.removeChild (newClip.getChildWithName (ids::Source), nullptr);
            const double beatOffset =
                (double) newClip.getProperty ("clipboardBeatOffset", 0.0);
            newClip.removeProperty ("clipboardBeatOffset", nullptr);
            newClip.removeProperty ("clipboardTrackDelta", nullptr);
            newClip.setProperty (ids::id, newId(), nullptr);
            newClip.setProperty (ids::contentRef, newSourceId, nullptr);
            newClip.setProperty (ids::start, pasteAnchorQ + beatOffset, nullptr);

            track.getChildWithName (ids::Clips).appendChild (newClip, &undo);
            pasted.add (newClip);
        }

        return pasted;
    }

    juce::ValueTree ProjectModel::splitClip (ValueTree clip, double atSeconds)
    {
        if (! clip.hasType (ids::Clip))
            return {};
        const auto track = clip.getParent().getParent();
        const auto peerTracks = activeEditGroupPeers (track, false);

        beginUndoStep ("Split clip");
        auto right = splitClipImpl (clip, atSeconds);
        if (! right.isValid())
            return {};

        // Sample-accurate phase-locked split: slice any clip on sibling tracks
        // in the same active EditGroup spanning the exact same `atSeconds`.
        for (const auto& peerTrack : peerTracks)
        {
            if (peerTrack == track)
                continue;
            std::vector<ValueTree> toSplit;
            for (auto c : peerTrack.getChildWithName (ids::Clips))
            {
                const double s = clipStartSeconds (c);
                const double e = s + clipLengthSeconds (c);
                if (atSeconds > s + 1.0e-6 && atSeconds < e - 1.0e-6)
                    toSplit.push_back (c);
            }
            for (auto& c : toSplit)
                splitClipImpl (c, atSeconds);
        }
        return right;
    }

    ValueTree ProjectModel::replaceClipRegionWithRender (
        ValueTree clip, const juce::File& renderedAudio,
        double fromSecondsIntoClip, double toSecondsIntoClip)
    {
        if (! clip.hasType (ids::Clip) || renderedAudio == juce::File())
            return {};
        auto oldSource = getSourceById (clip[ids::contentRef]);
        if (! oldSource.isValid() || oldSource[ids::type].toString() != "audio")
            return {};

        const double originalStart = clipStartSeconds (clip);
        const double originalLength = clipLengthSeconds (clip);
        const double from = juce::jlimit (0.0, originalLength, fromSecondsIntoClip);
        const double to = juce::jlimit (from, originalLength, toSecondsIntoClip);
        if (to - from < 1.0e-4)
            return {};

        const auto oldSourceId = oldSource[ids::id].toString();
        ValueTree middle = clip;
        if (from > 1.0e-6)
            middle = splitClipImpl (clip, originalStart + from);
        if (! middle.isValid())
            return {};

        const double wantedMiddleLength = to - from;
        if (wantedMiddleLength < clipLengthSeconds (middle) - 1.0e-6)
            if (! splitClipImpl (middle, originalStart + to).isValid())
                return {};

        const auto newSourceId = addAudioSource (renderedAudio);
        middle.setProperty (ids::contentRef, newSourceId, &undo);
        setClipOffsetSeconds (middle, 0.0, &undo);
        setClipLengthSeconds (middle, wantedMiddleLength, &undo);
        setClipLoopEnabled (middle, false);
        setClipFollowTempo (middle, false);
        setClipStretchRatio (middle, 1.0);
        setClipGainDb (middle, 0.0f);
        setClipFades (middle, 0.0, 0.0, false);
        middle.removeProperty (ids::pan, &undo);
        clearClipAutomationLane (middle, ids::gainDb.toString());
        clearClipAutomationLane (middle, ids::pan.toString());
        for (const auto& type : { ids::VocalPitchEdits, ids::VocalNoteStructure })
            if (auto child = middle.getChildWithName (type); child.isValid())
                middle.removeChild (child, &undo);

        // Whole-clip renders can orphan the previous source. Split renders keep
        // it through their left/right pieces (or linked clones/tray entries).
        if (countSourceRefs (oldSourceId) == 0)
            sources().removeChild (oldSource, &undo);
        return middle;
    }

    void ProjectModel::shiftClipAutomationPoints (ValueTree clip,
                                                   double deltaQuarter,
                                                   juce::UndoManager* um)
    {
        if (std::abs (deltaQuarter) <= 1.0e-12)
            return;
        for (auto lane : clip.getChildWithName (ids::Automation))
            for (auto point : lane)
                point.setProperty (ids::time,
                    (double) point.getProperty (ids::time, 0.0) + deltaQuarter, um);
    }

    juce::ValueTree ProjectModel::splitClipImpl (ValueTree clip, double atSeconds)
    {
        const double start  = clipStartSeconds (clip);
        const double length = clipLengthSeconds (clip);
        const double rel    = atSeconds - start;          // distance into the clip
        if (rel <= 1.0e-6 || rel >= length - 1.0e-6)
            return {};                                     // must land strictly inside

        const double splitSourceOffset = clipSourceOffsetAtOutput (clip, rel);

        // Right half = a clone (shares the Source) windowed to [atSeconds, end).
        auto right = clip.createCopy();
        right.setProperty (ids::id, newId(), nullptr);
        // The right clip's local zero is the split point. Keep the entire
        // envelope, including hidden points either side, and rebase it rather
        // than destructively cropping: extending either split later can reveal
        // the authored curve again.
        const double splitQuarter = secondsToBeats (atSeconds)
                                  - (double) clip.getProperty (ids::start, 0.0);
        shiftClipAutomationPoints (right, -splitQuarter, nullptr);
        setClipStartSeconds  (right, atSeconds,    nullptr);
        setClipLengthSeconds (right, length - rel, nullptr);
        setClipOffsetSeconds (right, splitSourceOffset, nullptr);
        // When splitting a looped clip mid-cycle, right's contentOffset is
        // shifted into the middle of the loop window, so keeping the original
        // loopLength would read past the loop end on subsequent cycles.
        // Disable looping on mid-cycle right halves; exact boundary splits keep
        // their loop intact.
        {
            const auto src = getSourceById (clip[ids::contentRef].toString());
            const bool isMidi = src.isValid() && src[ids::type].toString() == "midi";
            bool midLoopSplit = false;
            if (isMidi)
            {
                const double loopQ = (double) clip.getProperty (ids::loopLength, 0.0);
                if (loopQ > 1.0e-9)
                {
                    double phaseQ = std::fmod (juce::jmax (0.0, splitQuarter), loopQ);
                    if (loopQ - phaseQ < 1.0e-6) phaseQ = 0.0;
                    midLoopSplit = phaseQ > 1.0e-6;
                }
            }
            else
            {
                const double loopSec = clipLoopLengthSeconds (clip);
                if (loopSec > 1.0e-9)
                {
                    double phaseSec = std::fmod (juce::jmax (0.0, rel), loopSec);
                    if (loopSec - phaseSec < 1.0e-6) phaseSec = 0.0;
                    midLoopSplit = phaseSec > 1.0e-6;
                }
            }
            if (midLoopSplit)
                right.removeProperty (ids::loopLength, nullptr);
        }
        setClipFadeInSeconds (right, 0.0, nullptr);    // inner edges aren't faded
        setClipFadeOutSeconds (right,
                           juce::jmin (clipFadeOutSeconds (right), length - rel), nullptr);
        clip.getParent().appendChild (right, &undo);

        // Left half = the original, trimmed to [start, atSeconds).
        setClipLengthSeconds (clip, rel, &undo);
        setClipFadeOutSeconds (clip, 0.0, &undo);
        setClipFadeInSeconds (clip,
                          juce::jmin (clipFadeInSeconds (clip), rel), &undo);

        return right;
    }

    // ── Auto-crossfade ──────────────────────────────────────────────────────────
    void ProjectModel::applyAutoCrossfades (ValueTree track)
    {
        auto clips = track.getChildWithName (ids::Clips);
        if (! clips.isValid() || clips.getNumChildren() < 1)
            return;

        // Work on a time-sorted index of the children.
        std::vector<ValueTree> sorted;
        for (auto clip : clips)
            sorted.push_back (clip);
        std::sort (sorted.begin(), sorted.end(),
                   [this] (const ValueTree& a, const ValueTree& b)
                   { return clipStartSeconds (a) < clipStartSeconds (b); });

        auto clearAutoFade = [this] (ValueTree& clip, const juce::Identifier& flag, bool isFadeIn)
        {
            if ((bool) clip.getProperty (flag, false))
            {
                if (isFadeIn) setClipFadeInSeconds  (clip, 0.0, &undo);
                else          setClipFadeOutSeconds (clip, 0.0, &undo);
                clip.setProperty (flag, false, &undo);
            }
        };

        // Boundary edges (and a sole remaining clip) have no neighbour to crossfade with.
        clearAutoFade (sorted.front(), ids::autoFadeIn,  true);
        clearAutoFade (sorted.back(),  ids::autoFadeOut, false);

        for (size_t i = 0; i + 1 < sorted.size(); ++i)
        {
            auto& prev = sorted[i];
            auto& next = sorted[i + 1];

            const double prevLen = clipLengthSeconds (prev);
            const double nextLen = clipLengthSeconds (next);
            const double prevEnd = clipStartSeconds (prev) + prevLen;
            const double overlap = juce::jmin (prevEnd - clipStartSeconds (next),
                                               juce::jmin (prevLen, nextLen));

            if (overlap > 0.0)
            {
                // Crossfade across the overlap without overwriting user manual fades.
                const bool prevManualOut = clipFadeOutSeconds (prev) > 0.0
                                        && ! (bool) prev.getProperty (ids::autoFadeOut, false);
                const bool nextManualIn  = clipFadeInSeconds (next) > 0.0
                                        && ! (bool) next.getProperty (ids::autoFadeIn, false);
                if (! prevManualOut)
                {
                    setClipFadeOutSeconds (prev, overlap, &undo);
                    prev.setProperty (ids::autoFadeOut, true, &undo);
                }
                if (! nextManualIn)
                {
                    setClipFadeInSeconds (next, overlap, &undo);
                    next.setProperty (ids::autoFadeIn, true, &undo);
                }
            }
            else
            {
                // Overlap gone: take back only fades WE created.
                clearAutoFade (prev, ids::autoFadeOut, false);
                clearAutoFade (next, ids::autoFadeIn,  true);
            }
        }
    }

    // ── Clip tray ───────────────────────────────────────────────────────────────
    juce::ValueTree ProjectModel::stashClipToTray (ValueTree clip,
                                                   const juce::String& category,
                                                   const juce::String& nameOverride)
    {
        // A tray entry is the clip minus its timeline position — the original
        // STAYS where it is. Same Source reference (that's what makes the tray
        // cheap: stashing copies no audio).
        const auto source = getSourceById (clip[ids::contentRef]);
        const bool isMidi = source.isValid() && source[ids::type].toString() == "midi";
        const double audioLengthSeconds = isMidi ? 0.0 : clipLengthSeconds (clip);
        const double audioOffsetSeconds = isMidi ? 0.0 : clipOffsetSeconds (clip);

        ValueTree trayClip (ids::TrayClip);
        for (int i = 0; i < clip.getNumProperties(); ++i)
        {
            const auto property = clip.getPropertyName (i);
            if (property != ids::id && property != ids::start)
                trayClip.setProperty (property, clip.getProperty (property), &undo);
        }
        for (const auto child : clip)
            trayClip.appendChild (child.createCopy(), &undo);

        trayClip.setProperty (ids::name,          nameOverride.isNotEmpty() ? nameOverride
                                                                            : clip[ids::name].toString(), &undo);
        trayClip.setProperty (ids::category,      category, &undo);
        trayClip.setProperty (ids::contentRef,    clip[ids::contentRef], &undo);
        trayClip.setProperty (ids::gain,          clip.getProperty (ids::gain, 1.0f), &undo);

        if (! isMidi)
        {
            setClipLengthSeconds (trayClip, audioLengthSeconds, &undo);
            setClipOffsetSeconds (trayClip, audioOffsetSeconds, &undo);
        }

        state.getOrCreateChildWithName (ids::ClipTray, &undo).appendChild (trayClip, &undo);
        return trayClip;
    }

    void ProjectModel::setTrayClipName (ValueTree trayClip, const juce::String& name)
    {
        if (trayClip.isValid()) trayClip.setProperty (ids::name, name, &undo);
    }

    void ProjectModel::setTrayClipCategory (ValueTree trayClip, const juce::String& category)
    {
        if (trayClip.isValid()) trayClip.setProperty (ids::category, category, &undo);
    }

    void ProjectModel::removeTrayClip (ValueTree trayClip)
    {
        const auto sourceId = trayClip[ids::contentRef].toString();
        trayClip.getParent().removeChild (trayClip, &undo);

        if (countSourceRefs (sourceId) == 0)
            if (auto source = getSourceById (sourceId); source.isValid())
                sources().removeChild (source, &undo);
    }

    juce::ValueTree ProjectModel::placeTrayClip (ValueTree trayClip, ValueTree track,
                                                 double startSeconds, bool asClone)
    {
        auto sourceId = trayClip[ids::contentRef].toString();
        const auto originalSource = getSourceById (sourceId);
        const bool isMidi = originalSource.isValid()
                         && originalSource[ids::type].toString() == "midi";
        const double audioLengthSeconds = isMidi ? 0.0 : clipLengthSeconds (trayClip);
        const double audioOffsetSeconds = isMidi ? 0.0 : clipOffsetSeconds (trayClip);

        if (! asClone)
        {
            // Copy: a fresh Source so the placed clip is independent.
            auto source = getSourceById (sourceId);
            jassert (source.isValid());
            auto newSource = source.createCopy();
            newSource.setProperty (ids::id, newId(), nullptr);
            sources().appendChild (newSource, &undo);
            sourceId = newSource[ids::id].toString();
        }

        ValueTree clip (ids::Clip);
        for (int i = 0; i < trayClip.getNumProperties(); ++i)
        {
            const auto property = trayClip.getPropertyName (i);
            if (property != ids::id && property != ids::start && property != ids::category)
                clip.setProperty (property, trayClip.getProperty (property), nullptr);
        }
        for (const auto child : trayClip)
            clip.appendChild (child.createCopy(), nullptr);

        clip.setProperty (ids::id,            newId(), nullptr);
        clip.setProperty (ids::name,          trayClip[ids::name], nullptr);
        clip.setProperty (ids::contentRef,    sourceId, nullptr);
        setClipStartSeconds  (clip, juce::jmax (0.0, startSeconds),  nullptr);
        clip.setProperty (ids::gain,          trayClip.getProperty (ids::gain, 1.0f), nullptr);

        if (! isMidi)
        {
            setClipLengthSeconds (clip, audioLengthSeconds, nullptr);
            setClipOffsetSeconds (clip, audioOffsetSeconds, nullptr);
        }

        if (! clip.hasProperty (ids::originalBpm))
            if (auto src = getSourceById (sourceId);
                src.isValid() && src[ids::type].toString() == "audio")
                clip.setProperty (ids::originalBpm,
                                  getBpmAtSeconds (juce::jmax (0.0, startSeconds)), nullptr);

        track.getChildWithName (ids::Clips).appendChild (clip, &undo);
        applyAutoCrossfades (track);
        return clip;
    }

    // ── Clip launcher ───────────────────────────────────────────────────────────
    juce::ValueTree ProjectModel::addLauncherSlot (ValueTree clip, const juce::String& trackId,
                                                   int sceneIndex, const juce::String& nameOverride)
    {
        // Replace whatever already sits in this cell (undoably, as one gesture
        // with the add below).
        if (auto existing = launcherSlotAt (trackId, sceneIndex); existing.isValid())
            removeLauncherSlot (existing);

        const auto source = getSourceById (clip[ids::contentRef]);
        const bool isMidi = source.isValid() && source[ids::type].toString() == "midi";
        const double audioLengthSeconds = isMidi ? 0.0 : clipLengthSeconds (clip);
        const double audioOffsetSeconds = isMidi ? 0.0 : clipOffsetSeconds (clip);

        // A slot is a lossless clip snapshot minus timeline position — the
        // original stays put, and the Source is shared (stashing copies no
        // audio). Copying the whole property/child payload keeps MIDI loop and
        // drum-pattern state, clip automation and future clip-local features.
        ValueTree slot (ids::LauncherSlot);
        for (int i = 0; i < clip.getNumProperties(); ++i)
        {
            const auto property = clip.getPropertyName (i);
            if (property != ids::id && property != ids::start)
                slot.setProperty (property, clip.getProperty (property), &undo);
        }
        for (const auto child : clip)
            slot.appendChild (child.createCopy(), &undo);

        slot.setProperty (ids::id,         newId(), &undo);
        slot.setProperty (ids::name,       nameOverride.isNotEmpty() ? nameOverride
                                                                     : clip[ids::name].toString(), &undo);
        slot.setProperty (ids::trackRef,   trackId, &undo);
        slot.setProperty (ids::sceneIndex, sceneIndex, &undo);
        slot.setProperty (ids::contentRef, clip[ids::contentRef], &undo);
        slot.setProperty (ids::gain,       clip.getProperty (ids::gain, 1.0f), &undo);

        // Audio windows are measured in real seconds at their arrangement
        // position. MIDI windows stay as raw quarter notes so a four-bar phrase
        // remains four bars when stashed across a tempo map.
        if (! isMidi)
        {
            setClipLengthSeconds (slot, audioLengthSeconds, &undo);
            setClipOffsetSeconds (slot, audioOffsetSeconds, &undo);
        }

        state.getOrCreateChildWithName (ids::ClipLauncher, &undo).appendChild (slot, &undo);
        return slot;
    }

    juce::ValueTree ProjectModel::addLauncherSlotRaw (const juce::String& trackId, int sceneIndex,
                                                      const juce::String& sourceId,
                                                      const juce::String& name, double lengthSeconds)
    {
        if (auto existing = launcherSlotAt (trackId, sceneIndex); existing.isValid())
            removeLauncherSlot (existing);

        ValueTree slot (ids::LauncherSlot);
        slot.setProperty (ids::id,         newId(), &undo);
        slot.setProperty (ids::name,       name, &undo);
        slot.setProperty (ids::trackRef,   trackId, &undo);
        slot.setProperty (ids::sceneIndex, sceneIndex, &undo);
        slot.setProperty (ids::contentRef, sourceId, &undo);
        setClipLengthSeconds (slot, juce::jmax (0.05, lengthSeconds), &undo);
        setClipOffsetSeconds (slot, 0.0, &undo);
        slot.setProperty (ids::gain, 1.0f, &undo);

        // Fresh audio drops anchor to the CURRENT tempo (same as addClip), so
        // later BPM changes stretch them correctly when placed on the timeline.
        if (auto src = getSourceById (sourceId);
            src.isValid() && src[ids::type].toString() == "audio")
            slot.setProperty (ids::originalBpm, getBpm(), &undo);

        state.getOrCreateChildWithName (ids::ClipLauncher, &undo).appendChild (slot, &undo);
        return slot;
    }

    void ProjectModel::removeLauncherSlot (ValueTree slot)
    {
        const auto sourceId = slot[ids::contentRef].toString();
        slot.getParent().removeChild (slot, &undo);

        // Same reference-count GC as clips/tray entries.
        if (countSourceRefs (sourceId) == 0)
            if (auto source = getSourceById (sourceId); source.isValid())
                sources().removeChild (source, &undo);
    }

    void ProjectModel::setLauncherSlotName (ValueTree slot, const juce::String& name)
    {
        if (slot.isValid()) slot.setProperty (ids::name, name, &undo);
    }

    void ProjectModel::setLauncherFollowAction (ValueTree slot, LauncherFollowAction action,
                                                int afterLoops, double chance, int targetScene)
    {
        if (! slot.isValid() || ! slot.hasType (ids::LauncherSlot))
            return;

        action = sanitiseLauncherFollowAction ((int) action);
        slot.setProperty (ids::followAction, (int) action, &undo);
        slot.setProperty (ids::followLoops, juce::jlimit (1, 64, afterLoops), &undo);
        slot.setProperty (ids::followChance, juce::jlimit (0.0, 1.0, chance), &undo);
        slot.setProperty (ids::followTarget,
                          action == LauncherFollowAction::target ? juce::jmax (0, targetScene) : -1,
                          &undo);
    }

    juce::ValueTree ProjectModel::launcherSlotAt (const juce::String& trackId, int sceneIndex) const
    {
        for (const auto slot : clipLauncher())
            if (slot[ids::trackRef].toString() == trackId
                && (int) slot[ids::sceneIndex] == sceneIndex)
                return slot;
        return {};
    }

    int ProjectModel::firstFreeScene (const juce::String& trackId) const
    {
        for (int row = 0; row < 512; ++row)
            if (! launcherSlotAt (trackId, row).isValid())
                return row;
        return 0;
    }

    juce::ValueTree ProjectModel::placeLauncherSlot (ValueTree slot, ValueTree track,
                                                     double startSeconds, bool asClone)
    {
        auto sourceId = slot[ids::contentRef].toString();
        const auto originalSource = getSourceById (sourceId);
        const bool isMidi = originalSource.isValid()
                         && originalSource[ids::type].toString() == "midi";
        const double audioLengthSeconds = isMidi ? 0.0 : clipLengthSeconds (slot);
        const double audioOffsetSeconds = isMidi ? 0.0 : clipOffsetSeconds (slot);

        if (! asClone)
        {
            // Copy: a fresh Source so the placed clip is independent.
            auto source = getSourceById (sourceId);
            jassert (source.isValid());
            auto newSource = source.createCopy();
            newSource.setProperty (ids::id, newId(), nullptr);
            sources().appendChild (newSource, &undo);
            sourceId = newSource[ids::id].toString();
        }

        ValueTree clip (ids::Clip);
        for (int i = 0; i < slot.getNumProperties(); ++i)
        {
            const auto property = slot.getPropertyName (i);
            if (property != ids::id && property != ids::start
                && property != ids::trackRef && property != ids::sceneIndex
                && property != ids::followAction && property != ids::followLoops
                && property != ids::followChance && property != ids::followTarget)
                clip.setProperty (property, slot.getProperty (property), nullptr);
        }
        for (const auto child : slot)
            clip.appendChild (child.createCopy(), nullptr);

        clip.setProperty (ids::id,         newId(), nullptr);
        clip.setProperty (ids::name,       slot[ids::name], nullptr);
        clip.setProperty (ids::contentRef, sourceId, nullptr);
        setClipStartSeconds  (clip, juce::jmax (0.0, startSeconds), nullptr);
        clip.setProperty (ids::gain,       slot.getProperty (ids::gain, 1.0f), nullptr);

        if (! isMidi)
        {
            setClipLengthSeconds (clip, audioLengthSeconds, nullptr);
            setClipOffsetSeconds (clip, audioOffsetSeconds, nullptr);
        }

        // Older slots (or browser drops) may predate the metadata capture: an
        // audio clip still needs a tempo anchor, so fall back to the current BPM.
        if (! clip.hasProperty (ids::originalBpm))
            if (auto src = getSourceById (sourceId);
                src.isValid() && src[ids::type].toString() == "audio")
                clip.setProperty (ids::originalBpm,
                                  getBpmAtSeconds (juce::jmax (0.0, startSeconds)), nullptr);

        track.getChildWithName (ids::Clips).appendChild (clip, &undo);
        applyAutoCrossfades (track);
        return clip;
    }

    void ProjectModel::migrateTrayToLauncher()
    {
        auto tray = clipTray();
        if (! tray.isValid() || tray.getNumChildren() == 0)
        {
            if (tray.isValid())
                state.removeChild (tray, nullptr);
            return;
        }

        auto launcher = state.getOrCreateChildWithName (ids::ClipLauncher, nullptr);
        juce::StringArray legacySourceIds;

        // Each legacy entry lands in the first compatible track's column
        // (audio source → first audio track, midi → first midi track), one per
        // scene row. Best-effort: entries with no compatible track are dropped
        // (their Sources GC normally). Not undoable — load-time normalization.
        for (const auto trayClip : tray)
        {
            const auto sourceId = trayClip[ids::contentRef].toString();
            legacySourceIds.addIfNotAlreadyThere (sourceId);
            const auto srcType = getSourceById (sourceId)[ids::type].toString();
            const bool isMidi = srcType == "midi";
            const double audioLengthSeconds = isMidi ? 0.0 : clipLengthSeconds (trayClip);
            const double audioOffsetSeconds = isMidi ? 0.0 : clipOffsetSeconds (trayClip);
            juce::String destId;
            for (const auto track : tracks())
                if (track[ids::kind].toString() == srcType)
                {
                    destId = track[ids::id].toString();
                    break;
                }
            if (destId.isEmpty())
                continue;

            ValueTree slot (ids::LauncherSlot);
            for (int i = 0; i < trayClip.getNumProperties(); ++i)
            {
                const auto property = trayClip.getPropertyName (i);
                if (property != ids::id && property != ids::start)
                    slot.setProperty (property, trayClip.getProperty (property), nullptr);
            }
            for (const auto child : trayClip)
                slot.appendChild (child.createCopy(), nullptr);

            slot.setProperty (ids::id,         newId(), nullptr);
            slot.setProperty (ids::name,       trayClip[ids::name], nullptr);
            slot.setProperty (ids::trackRef,   destId, nullptr);
            slot.setProperty (ids::sceneIndex, firstFreeScene (destId), nullptr);
            slot.setProperty (ids::contentRef, sourceId, nullptr);
            slot.setProperty (ids::gain,       trayClip.getProperty (ids::gain, 1.0f), nullptr);
            if (! isMidi)
            {
                setClipLengthSeconds (slot, audioLengthSeconds, nullptr);
                setClipOffsetSeconds (slot, audioOffsetSeconds, nullptr);
            }
            launcher.appendChild (slot, nullptr);
        }

        state.removeChild (tray, nullptr);
        for (const auto& sourceId : legacySourceIds)
            if (countSourceRefs (sourceId) == 0)
                if (auto source = getSourceById (sourceId); source.isValid())
                    sources().removeChild (source, nullptr);
    }

    // ── Lookups ─────────────────────────────────────────────────────────────────
    ValueTree ProjectModel::getSourceById (const juce::String& sourceId) const
    {
        return sources().getChildWithProperty (ids::id, sourceId);
    }

    // ── Persistence ─────────────────────────────────────────────────────────────
    // Copy any audio Source that lives OUTSIDE the project folder into
    // <projectDir>/Audio, and repoint it there — so the project gathers its
    // media and becomes a portable folder. Already-inside files are left alone.
    juce::StringArray ProjectModel::collectMediaInto (const juce::File& projectDir)
    {
        auto audioDir = projectDir.getChildFile ("Audio");
        juce::StringArray uncollected;
        std::map<juce::String, juce::File> collected;

        for (auto source : sources())
        {
            if (source[ids::type].toString() != "audio")
                continue;
            const juce::File f (source[ids::file].toString());
            if (! f.existsAsFile())
            {
                uncollected.addIfNotAlreadyThere (f.getFullPathName());
                continue;
            }
            if (f.isAChildOf (projectDir))
                continue;

            // Equal names and sizes do not establish content identity. Only
            // reuse a destination for the exact same original path in this pass.
            auto found = collected.find (f.getFullPathName());
            if (found != collected.end())
            {
                source.setProperty (ids::file, found->second.getFullPathName(), nullptr);
                continue;
            }
            if (! audioDir.createDirectory())
            {
                uncollected.addIfNotAlreadyThere (f.getFullPathName());
                continue;
            }
            const auto dest = audioDir.getNonexistentChildFile (
                f.getFileNameWithoutExtension(), f.getFileExtension());
            juce::TemporaryFile temporary (dest);
            if (f.copyFileTo (temporary.getFile())
                && temporary.overwriteTargetFileWithTemporary())
            {
                collected.emplace (f.getFullPathName(), dest);
                source.setProperty (ids::file, dest.getFullPathName(), nullptr);
            }
            else
                uncollected.addIfNotAlreadyThere (f.getFullPathName());
        }
        return uncollected;
    }

    // In the saved XML, rewrite any `file` path inside the project folder to a
    // forward-slash RELATIVE path, so the project folder can be moved/shared.
    static void relativizeFilePaths (juce::XmlElement& el, const juce::File& dir)
    {
        if (el.hasAttribute ("file"))
        {
            const juce::File f (el.getStringAttribute ("file"));
            if (f.isAChildOf (dir))
                el.setAttribute ("file", f.getRelativePathFrom (dir).replaceCharacter ('\\', '/'));
        }
        for (auto* child : el.getChildIterator())
            relativizeFilePaths (*child, dir);
    }

    // On load, turn relative `file` paths back into absolute ones against the
    // project folder (the in-memory model always holds absolute paths).
    static void resolveFilePaths (juce::ValueTree tree, const juce::File& dir)
    {
        if (tree.hasProperty (ids::file))
        {
            const auto p = tree[ids::file].toString();
            if (p.isNotEmpty() && ! juce::File::isAbsolutePath (p))
                tree.setProperty (ids::file, dir.getChildFile (p).getFullPathName(), nullptr);
        }
        for (auto child : tree)
            resolveFilePaths (child, dir);
    }

    juce::StringArray ProjectModel::missingAudioFiles() const
    {
        // Audio Sources whose backing file is gone (moved/renamed/deleted) —
        // playback degrades to silence for those clips, so the UI should tell
        // the user WHY right after load instead of leaving them to wonder.
        juce::StringArray missing;
        for (const auto src : sources())
            if (src[ids::type].toString() == "audio")
                if (const auto path = src[ids::file].toString();
                    path.isNotEmpty() && ! juce::File (path).existsAsFile())
                    missing.add (path);
        return missing;
    }

    juce::StringArray ProjectModel::relinkMissingAudio (const juce::File& searchFolder,
                                                       juce::StringArray* ambiguousSources)
    {
        juce::StringArray relinked;
        if (! searchFolder.isDirectory())
            return relinked;

        // One directory sweep, then filename lookups against it - N missing
        // files must not mean N recursive scans of a sample library.
        const auto candidates = searchFolder.findChildFiles (
            juce::File::findFiles | juce::File::ignoreHiddenFiles, true);
        std::map<juce::String, juce::StringArray> originalPaths;
        for (const auto source : sources())
        {
            const auto path = source[ids::file].toString();
            if (source[ids::type].toString() == "audio" && path.isNotEmpty())
                originalPaths[juce::File (path).getFileName()].addIfNotAlreadyThere (path);
        }

        beginUndoStep ("Relink missing audio");
        for (auto src : sources())
        {
            if (src[ids::type].toString() != "audio")
                continue;
            const auto path = src[ids::file].toString();
            if (path.isEmpty() || juce::File (path).existsAsFile())
                continue;

            const auto wanted = juce::File (path).getFileName();
            juce::Array<juce::File> matches;
            for (const auto& cand : candidates)
                if (cand.getFileName() == wanted)
                    matches.add (cand);
            if (matches.isEmpty()) continue;
            if (matches.size() != 1 || originalPaths[wanted].size() != 1)
            {
                if (ambiguousSources != nullptr) ambiguousSources->add (src[ids::id].toString());
                continue;
            }
            src.setProperty (ids::file, matches[0].getFullPathName(), &undo);
            relinked.add (src[ids::id].toString());
        }
        return relinked;
    }

    bool ProjectModel::relinkMissingAudioFile (const juce::String& sourceId,
                                               const juce::File& chosenFile)
    {
        auto source = getSourceById (sourceId);
        const auto previous = source[ids::file].toString();
        if (! source.isAChildOf (state) || source[ids::type].toString() != "audio"
            || previous.isEmpty() || juce::File (previous).existsAsFile()
            || ! chosenFile.existsAsFile())
            return false;
        beginUndoStep ("Relink audio file");
        source.setProperty (ids::file, chosenFile.getFullPathName(), &undo);
        return true;
    }

    bool ProjectModel::saveSnapshotTo (const juce::File& file)
    {
        // Lightweight write for AUTOSAVE: raw XML with absolute media paths,
        // no media collection (loadFrom accepts absolute paths unchanged).
        auto xml = state.createXml();
        return xml != nullptr && xml->writeTo (file);
    }

    bool ProjectModel::saveTo (const juce::File& file, juce::StringArray* uncollectedMedia)
    {
        const auto uncollected = collectMediaInto (file.getParentDirectory());
        if (uncollectedMedia != nullptr) *uncollectedMedia = uncollected;

        auto xml = state.createXml();
        if (xml == nullptr)
            return false;
        relativizeFilePaths (*xml, file.getParentDirectory());
        return xml->writeTo (file);
    }

    bool ProjectModel::loadFrom (const juce::File& file)
    {
        auto xml = juce::XmlDocument::parse (file);
        if (xml == nullptr)
            return false;

        auto loaded = ValueTree::fromXml (*xml);
        if (! loaded.hasType (ids::Project))
            return false;

        // Replace the whole document. Loading isn't undoable (standard DAW
        // behaviour), and stale undo steps would point at dead nodes anyway.
        undo.clearUndoHistory();

        // copyPropertiesAndChildrenFrom mutates the EXISTING tree object, so
        // listeners attached to `state` (UI views) survive the load and get
        // change callbacks — instead of being orphaned by `state = loaded`.
        state.copyPropertiesAndChildrenFrom (loaded, nullptr);

        // Resolve project-relative media paths back to absolute (runtime uses
        // absolute; older projects with absolute paths pass through unchanged).
        // Incremental backups and named versions live one folder below their
        // project, but their paths still belong to the project root. Remove
        // transport markers after resolving so a restore saves as a normal file.
        const bool archived = (bool) state.getProperty (ids::incrementalBackup, false)
                           || (bool) state.getProperty (ids::namedVersion, false);
        const auto mediaRoot = archived
            ? file.getParentDirectory().getParentDirectory()
            : file.getParentDirectory();
        resolveFilePaths (state, mediaRoot);
        state.removeProperty (ids::incrementalBackup, nullptr);
        state.removeProperty (ids::backupProjectFile, nullptr);
        state.removeProperty (ids::namedVersion, nullptr);
        state.removeProperty (ids::versionName, nullptr);
        state.removeProperty ("historyCreatedMilliseconds", nullptr);
        state.removeProperty ("historySequence", nullptr);

        // Projects saved by older versions may predate the master node.
        if (! state.getChildWithName (ids::Master).isValid())
        {
            ValueTree masterNode (ids::Master);
            masterNode.setProperty (ids::name, "Master", nullptr);
            state.appendChild (masterNode, nullptr);
        }

        // Schema migration: v1 (absent) stored musical times in seconds; v2
        // stores beats; v3 adds beat-positioned tempo and meter maps; v4 adds
        // the permanent neutral native Master strip.
        int version = (int) state.getProperty (ids::version, 1);
        if (version < 2)
        {
            const double fileBpm = (double) state.getProperty (ids::bpm, 120.0);
            migrateSecondsToBeats (fileBpm);
            version = 2;
        }
        if (version < 3)
            migrateToTempoMap();
        normalizeMidiSources();
        // Run for every file, not only v1-v3: this is also the repair pass for
        // hand-edited/partial v4 Master strips. Legacy per-track strip nodes are
        // retained as inert data so opening a newer project never destroys it.
        normalizeNativeStrips();
        state.setProperty (ids::version, currentSchemaVersion, nullptr);

        // Legacy Clip Dump entries become launcher cells (and the tray node
        // goes away). Runs after the beats migration so times are consistent.
        migrateTrayToLauncher();
        return true;
    }
}
