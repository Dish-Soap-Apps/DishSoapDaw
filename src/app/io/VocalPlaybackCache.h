#pragma once

#include "VocalPreparation.h"
#include "SampleCache.h"
#include "../model/ProjectModel.h"
#include <map>
#include <set>

namespace dishsoap::vocal_playback
{
    inline bool requiresRender (const juce::ValueTree& clip)
    {
        const auto edits = clip.getChildWithName (ids::VocalPitchEdits);
        return edits.isValid() && (bool) edits.getProperty (ids::enabled, true)
            && edits.getNumChildren() > 0;
    }

    struct Request
    {
        juce::String clipId, sourceId, key, fingerprint, error, label;
        vocal_preparation::Request media;
        juce::ValueTree clip; // detached render-relevant state only
        double start = 0, length = 0;
    };

    struct Result
    {
        std::shared_ptr<const LoadedSample> sample;
        juce::String error;
    };

    inline Result render (const Request& request, vocal_background::Context& context)
    {
        if (context.shouldCancel()) return {};
        if (request.error.isNotEmpty()) return { {}, request.error };
        vocal_background::Context preparation;
        preparation.parentCancelled = [&] { return context.shouldCancel(); };
        preparation.parentProgress = [&] (float p) { context.report (.3f * p); };
        auto loaded = vocal_preparation::load (request.media, preparation);
        if (context.shouldCancel()) return {};
        if (loaded.source == nullptr) return { {}, loaded.error };
        const auto analysis = loaded.source->cachedAnalysis();
        if (loaded.source->identity() != request.fingerprint || analysis == nullptr)
            return { {}, "Vocal analysis no longer matches its source. Reopen the vocal editor." };
        const auto& audio = loaded.source->audio();
        const double rate = loaded.source->rate();
        const double end = (request.start + request.length) * rate;
        if (! std::isfinite (request.start) || ! std::isfinite (request.length)
            || request.start < 0 || request.length <= 0 || ! std::isfinite (end)
            || end > audio.getNumSamples() + .5)
            return { {}, "Vocal correction exceeds its source window." };
        const int first = (int) std::llround (request.start * rate);
        const int count = (int) std::llround (request.length * rate);
        if (count <= 0 || first > audio.getNumSamples() - count)
            return { {}, "Vocal correction has an invalid source window." };
        juce::AudioBuffer<float> window (audio.getNumChannels(), count);
        for (int ch = 0; ch < window.getNumChannels(); ++ch)
        {
            if (context.shouldCancel()) return {};
            window.copyFrom (ch, 0, audio, ch, first, count);
        }
        dsp::vocal::RenderPlanOptions plan;
        plan.automaticEditing = false; // playback prints accepted edits, never new suggestions
        dsp::vocal::RenderOptions options;
        options.shouldCancel = [&] { return context.shouldCancel(); };
        options.progress = [&] (float p) { context.report (.3f + .7f * p); };
        auto rendered = vocal_project::renderClipWindowNoteEdits (
            window, rate, request.clip, request.fingerprint, *analysis, request.start, plan, options);
        if (context.shouldCancel() || rendered.cancelled) return {};
        if (! rendered.rendered || ! rendered.plan.canRender()
            || rendered.audio.getNumChannels() != window.getNumChannels()
            || rendered.audio.getNumSamples() != count)
            return { {}, "Vocal edits could not be rendered. Reopen the vocal editor to review them." };
        for (int ch = 0; ch < rendered.audio.getNumChannels(); ++ch)
            for (int i = 0; i < count; ++i)
            {
                if ((i & 8191) == 0 && context.shouldCancel()) return {};
                if (! std::isfinite (rendered.audio.getSample (ch, i)))
                    return { {}, "Vocal correction produced invalid audio." };
            }
        if (! request.media.mediaUnchanged()) return { {}, "Vocal source changed during rendering." };
        auto sample = std::make_shared<LoadedSample>();
        sample->buffer = std::move (rendered.audio);
        sample->sampleRate = rate;
        sample->lengthSeconds = count / rate;
        return { std::move (sample), {} };
    }

    struct BatchResult
    {
        std::vector<Result> results;
        juce::String error;
    };

    inline BatchResult renderBatch (const std::vector<Request>& requests, vocal_background::Context& context)
    {
        BatchResult batch;
        for (size_t i = 0; i < requests.size(); ++i)
        {
            if (context.shouldCancel()) return {};
            vocal_background::Context stage;
            stage.parentCancelled = [&] { return context.shouldCancel(); };
            stage.parentProgress = [&] (float p) { context.report (((float) i + p) / (float) requests.size()); };
            auto result = render (requests[i], stage);
            if (context.shouldCancel()) return {};
            if (result.sample == nullptr)
                return { {}, "Vocal \"" + requests[i].label + "\": "
                    + (result.error.isNotEmpty() ? result.error : "Vocal rendering was cancelled.") };
            batch.results.push_back (std::move (result));
        }
        return batch;
    }

    // Message-thread owner. Workers see only detached requests. No worker calls
    // the cache, reads the model, or publishes an EngineState.
    class Cache
    {
        // Watch the source analysis by identity/revision instead of serialising
        // its potentially large pitch curves on every fader/name/position edit.
        struct SourceRevision final : private juce::ValueTree::Listener
        {
            juce::ValueTree source;
            juce::uint64& clock;
            juce::uint64 revision;
            SourceRevision (juce::ValueTree s, juce::uint64& c) : source (s), clock (c), revision (++clock)
            { source.addListener (this); }
            ~SourceRevision() override { source.removeListener (this); }
            bool isAnalysis (juce::ValueTree tree) const
            {
                for (; tree.isValid() && tree != source; tree = tree.getParent())
                    if (tree.hasType (ids::VocalAnalysis)) return true;
                return false;
            }
            void valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& id) override
            { if (isAnalysis (tree) || (tree == source && (id == ids::file || id == ids::type))) revision = ++clock; }
            void valueTreeChildAdded (juce::ValueTree& p, juce::ValueTree& c) override
            { if (isAnalysis (p) || c.hasType (ids::VocalAnalysis)) revision = ++clock; }
            void valueTreeChildRemoved (juce::ValueTree& p, juce::ValueTree& c, int) override
            { if (isAnalysis (p) || c.hasType (ids::VocalAnalysis)) revision = ++clock; }
            void valueTreeChildOrderChanged (juce::ValueTree& p, int, int) override
            { if (isAnalysis (p) || p == source) revision = ++clock; }
        };

        struct Entry
        {
            Request request;
            vocal_background::Work<Result> work;
            Result result;
            bool finished = false;
        };
        juce::ValueTree project;
        juce::uint64 revisionClock = 0;
        std::map<juce::String, std::unique_ptr<SourceRevision>> sources;
        std::map<juce::String, std::unique_ptr<Entry>> entries;

    public:
        bool suspended = false; // scoped export preparation; UI publication remains paused
        void clear() { entries.clear(); sources.clear(); project = {}; }
        void invalidateSource (const juce::String& id)
        {
            sources.erase (id);
            for (auto it = entries.begin(); it != entries.end();)
                if (it->second->request.sourceId == id) it = entries.erase (it); else ++it;
        }

        void synchronise (const ProjectModel& model)
        {
            if (project != model.state) { clear(); project = model.state; }
            std::set<juce::String> seen, seenSources;
            for (auto track : model.tracks())
                for (auto clip : track.getChildWithName (ids::Clips))
                {
                    if (! requiresRender (clip)) continue;
                    const auto id = clip[ids::id].toString();
                    const auto sourceId = clip[ids::contentRef].toString();
                    const auto source = model.getSourceById (sourceId);
                    auto& stamp = sources[sourceId];
                    if (stamp == nullptr || stamp->source != source)
                        stamp = std::make_unique<SourceRevision> (source, revisionClock);
                    seen.insert (id); seenSources.insert (sourceId);
                    const auto edits = clip.getChildWithName (ids::VocalPitchEdits);
                    const auto file = juce::File (source[ids::file].toString());
                    const auto modified = file.getLastModificationTime();
                    const auto bytes = file.getSize();
                    const auto warp = model.clipWarpMap (clip, source);
                    const auto start = model.clipOffsetSeconds (clip);
                    const bool unsupported = warp.needsWarp || model.clipLoopLengthSeconds (clip) > 0;
                    juce::ValueTree identity ("VocalRenderKey");
                    identity.setProperty ("source", sourceId, nullptr);
                    identity.setProperty ("file", file.getFullPathName(), nullptr);
                    identity.setProperty ("modified", modified.toMilliseconds(), nullptr);
                    identity.setProperty ("bytes", bytes, nullptr);
                    identity.setProperty ("analysisRevision", (juce::int64) stamp->revision, nullptr);
                    identity.setProperty ("start", start, nullptr);
                    identity.setProperty ("length", warp.sourceSpanSeconds, nullptr);
                    identity.setProperty ("unsupported", unsupported, nullptr);
                    identity.addChild (edits.createCopy(), -1, nullptr);
                    const auto key = identity.toXmlString();
                    auto& entry = entries[id];
                    if (entry != nullptr && entry->request.key == key)
                    {
                        entry->request.label = clip[ids::name].toString();
                        continue;
                    }
                    entry = std::make_unique<Entry>(); // cancels the previous ticket, no join
                    auto& r = entry->request;
                    r.clipId = id; r.sourceId = sourceId; r.key = key;
                    r.label = clip[ids::name].toString();
                    r.start = start; r.length = warp.sourceSpanSeconds;
                    r.fingerprint = edits[ids::analysisFingerprint].toString();
                    r.media = { file, modified, bytes, source.getChildWithName (ids::VocalAnalysis).createCopy() };
                    r.clip = juce::ValueTree (ids::Clip);
                    r.clip.setProperty (ids::id, id, nullptr);
                    r.clip.setProperty (ids::contentRef, sourceId, nullptr);
                    r.clip.addChild (edits.createCopy(), -1, nullptr);
                    if (unsupported) r.error = "Consolidate warped or looped audio before applying vocal corrections.";
                    else if (! source.hasType (ids::Source) || source[ids::type].toString() != "audio")
                        r.error = "A corrected vocal clip is missing its audio source.";
                }
            for (auto it = entries.begin(); it != entries.end();)
                if (seen.count (it->first) == 0) it = entries.erase (it); else ++it;
            for (auto it = sources.begin(); it != sources.end();)
                if (seenSources.count (it->first) == 0) it = sources.erase (it); else ++it;
            pump();
        }

        bool poll (const ProjectModel& model)
        {
            if (suspended) return false;
            bool complete = false;
            for (const auto& item : entries) complete |= item.second->work.done();
            if (! complete) { pump(); return false; }
            synchronise (model); // reject changed media/model before consuming any completed ticket
            for (auto& item : entries)
            {
                auto& e = *item.second;
                if (! e.work.done()) continue;
                const auto error = e.work.error();
                auto result = e.work.take();
                // Shared preparation/audition pool saturation is transient.
                if (error.contains ("workers are busy")) { e.work.clear(); continue; }
                e.result = result != nullptr ? std::move (*result) : Result { {}, error };
                if (e.result.sample == nullptr && e.result.error.isEmpty()) e.result.error = "Vocal rendering failed.";
                e.finished = true;
            }
            pump();
            return true;
        }

        std::shared_ptr<const LoadedSample> sampleFor (const juce::String& id) const
        {
            const auto found = entries.find (id);
            return found == entries.end() ? nullptr : found->second->result.sample;
        }
        bool ready() const
        {
            for (const auto& item : entries) if (item.second->result.sample == nullptr) return false;
            return true;
        }
        juce::String status() const
        {
            int pending = 0; float progress = 0;
            for (const auto& item : entries)
            {
                const auto& e = *item.second;
                if (e.finished && e.result.error.isNotEmpty())
                    return "Vocal clip is silent: \"" + e.request.label + "\" - " + e.result.error;
                if (e.result.sample == nullptr) { ++pending; progress += e.work.progress(); }
            }
            return pending == 0 ? juce::String() : "Preparing corrected vocals: " + juce::String (pending)
                + " pending (" + juce::String ((int) (100 * progress / (float) pending)) + "%). Pending clips are silent.";
        }

        std::vector<Request> pendingForExport()
        {
            std::vector<Request> requests;
            for (auto& item : entries)
                if (item.second->result.sample == nullptr)
                {
                    item.second->work.clear();
                    item.second->finished = false;
                    requests.push_back (item.second->request);
                }
            return requests;
        }
        bool acceptExport (const ProjectModel& model, const std::vector<Request>& requests, BatchResult batch)
        {
            synchronise (model);
            if (batch.error.isNotEmpty() || batch.results.size() != requests.size()) return false;
            for (size_t i = 0; i < requests.size(); ++i)
            {
                const auto it = entries.find (requests[i].clipId);
                if (it == entries.end() || it->second->request.key != requests[i].key
                    || batch.results[i].sample == nullptr || ! requests[i].media.mediaUnchanged()) return false;
            }
            for (size_t i = 0; i < requests.size(); ++i)
            {
                auto& entry = *entries.at (requests[i].clipId);
                entry.work.clear(); entry.result = std::move (batch.results[i]); entry.finished = true;
            }
            return ready();
        }

    private:
        void pump()
        {
            if (suspended) return;
            int active = 0;
            for (const auto& item : entries) active += item.second->work.active() ? 1 : 0;
            for (auto& item : entries)
            {
                auto& e = *item.second;
                if (active >= 2) break;
                if (e.finished || e.work.active()) continue;
                e.work.start ([request = e.request] (auto& context) { return render (request, context); });
                ++active;
            }
        }
    };
}
