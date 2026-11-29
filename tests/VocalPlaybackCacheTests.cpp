#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "io/VocalPlaybackCache.h"
#include "io/ClipAudioEdit.h"
#include "io/MixExporter.h"
#include "ui/VocalExportPreparation.h"
#include <iostream>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    struct VocalCacheFixture
    {
        juce::TemporaryFile file { ".wav" };
        ProjectModel model;
        juce::ValueTree source, clip;
        juce::AudioBuffer<float> audio { 2, 24000 };
        dsp::vocal::Analysis analysis;
        juce::String fingerprint;
        static constexpr double rate = 24000;
        VocalCacheFixture()
        {
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                const float sample = .2f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 225 * i / rate);
                audio.setSample (0, i, sample); audio.setSample (1, i, sample * .5f);
            }
            storeAudio();
            auto track = model.addAudioTrack ("Vocal");
            const auto id = model.addAudioSource (file.getFile());
            source = model.getSourceById (id);
            clip = model.addClip (track, id, 0, 1, "Vocal");
            model.setClipFollowTempo (clip, false);
            storeAnalysis();
            setGain (-3);
            model.undo.clearUndoHistory();
        }
        void storeAudio() { REQUIRE (clip_audio_edit::write (audio, rate, file.getFile())); }
        void storeAnalysis()
        {
            analysis = dsp::vocal::analyse (audio.getReadPointer (0), audio.getNumSamples(), rate);
            REQUIRE_FALSE (analysis.notes.empty());
            fingerprint = vocal_project::fingerprintDecodedAudio (audio, rate);
            REQUIRE (vocal_project::storeAnalysis (source, analysis, fingerprint));
        }
        void setGain (float gain)
        {
            vocal_project::NoteEdit edit;
            edit.noteId = analysis.notes.front().id;
            edit.useTarget = true; edit.targetMidi = 59; edit.formantSemitones = 2; edit.gainDb = gain;
            REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
        }
        juce::String id() const { return clip[ids::id].toString(); }
    };
    void finishCache (vocal_playback::Cache& cache, const ProjectModel& model)
    {
        const auto until = juce::Time::getMillisecondCounter() + 10000;
        while (! cache.ready() && juce::Time::getMillisecondCounter() < until)
        {
            cache.poll (model);
            if (cache.status().startsWith ("Vocal clip is silent:")) break;
            juce::Thread::sleep (1);
        }
    }
    float difference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        REQUIRE (a.getNumSamples() == b.getNumSamples()); REQUIRE (a.getNumChannels() == b.getNumChannels());
        float error = 0;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                error = juce::jmax (error, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
        return error;
    }
}

TEST_CASE ("Vocal playback uses accepted edits on a worker and shares exact windowed audio with export",
           "[vocal-cache]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f;
    f.model.setClipOffsetSeconds (f.clip, .125, nullptr);
    f.model.setClipLengthSeconds (f.clip, .75, nullptr);
    const auto before = f.model.state.toXmlString();
    vocal_playback::Cache cache;
    cache.synchronise (f.model);
    CHECK (cache.sampleFor (f.id()) == nullptr); // no synchronous/dry fallback
    CHECK_FALSE (cache.ready());
    finishCache (cache, f.model);
    INFO (cache.status()); REQUIRE (cache.ready());
    auto sample = cache.sampleFor (f.id()); REQUIRE (sample != nullptr);
    juce::AudioBuffer<float> window (2, 18000);
    for (int ch = 0; ch < 2; ++ch) window.copyFrom (ch, 0, f.audio, ch, 3000, 18000);
    dsp::vocal::RenderPlanOptions plan; plan.automaticEditing = false;
    const auto stored = vocal_project::decodeAnalysis (f.source.getChildWithName (ids::VocalAnalysis), f.fingerprint);
    REQUIRE (stored.ok());
    const auto expected = vocal_project::renderClipWindowNoteEdits (
        window, f.rate, f.clip, f.fingerprint, stored.analysis, .125, plan);
    REQUIRE (expected.rendered);
    CHECK (difference (sample->buffer, expected.audio) == Approx (0));
    CHECK (sample->sampleRate == Approx (f.rate));
    CHECK (cache.pendingForExport().empty());
    CHECK (f.model.state.toXmlString() == before);
    CHECK_FALSE (f.model.undo.canUndo());
}

TEST_CASE ("Vocal playback cache survives unrelated clip and source presentation edits",
           "[vocal-cache]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f;
    vocal_playback::Cache cache; cache.synchronise (f.model); finishCache (cache, f.model);
    REQUIRE (cache.ready()); auto original = cache.sampleFor (f.id());
    SECTION ("rename") { f.clip.setProperty (ids::name, "New name", nullptr); }
    SECTION ("move") { f.model.setClipStartSeconds (f.clip, 12, nullptr); }
    SECTION ("gain and fades")
    {
        f.clip.setProperty (ids::gain, .4, nullptr); f.clip.setProperty (ids::fadeCurve, 2, nullptr);
        f.model.setClipFadeInSeconds (f.clip, .1, nullptr);
    }
    SECTION ("source label") { f.source.setProperty (ids::name, "New source label", nullptr); }
    cache.synchronise (f.model);
    CHECK (cache.ready()); CHECK (cache.sampleFor (f.id()) == original);
}

TEST_CASE ("Vocal render relevant mutations invalidate warm cache entries",
           "[vocal-cache]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f;
    vocal_playback::Cache cache; cache.synchronise (f.model); finishCache (cache, f.model);
    REQUIRE (cache.ready());
    SECTION ("accepted edit") { f.setGain (-8); }
    SECTION ("window length") { f.model.setClipLengthSeconds (f.clip, .5, nullptr); }
    SECTION ("window offset") { f.model.setClipOffsetSeconds (f.clip, .125, nullptr); }
    SECTION ("analysis content")
    { f.source.getChildWithName (ids::VocalAnalysis).setProperty ("testRevision", 1, nullptr); }
    SECTION ("analysis replaced")
    {
        const auto analysis = f.source.getChildWithName (ids::VocalAnalysis);
        const auto copy = analysis.createCopy(); f.source.removeChild (analysis, nullptr); f.source.addChild (copy, -1, nullptr);
    }
    SECTION ("external source file")
    { REQUIRE (f.file.getFile().setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::seconds (3))); }
    cache.synchronise (f.model);
    CHECK_FALSE (cache.ready()); CHECK (cache.sampleFor (f.id()) == nullptr);
}

TEST_CASE ("Cold vocal export preparation is cancellable and cannot accept stale batches",
           "[vocal-cache]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f;
    vocal_playback::Cache cache; cache.suspended = true; cache.synchronise (f.model);
    const auto requests = cache.pendingForExport(); REQUIRE (requests.size() == 1);
    vocal_background::Work<vocal_playback::BatchResult> work;
    auto offThread = std::make_shared<std::atomic<bool>> (false);
    work.start ([requests, offThread] (auto& context)
    {
        *offThread = ! juce::MessageManager::getInstance()->isThisTheMessageThread();
        return vocal_playback::renderBatch (requests, context);
    });
    REQUIRE (work.wait (5000)); CHECK (offThread->load());
    auto result = work.take(); REQUIRE (result != nullptr); REQUIRE (result->error.isEmpty());
    bool accept = false;
    SECTION ("unchanged") { accept = true; }
    SECTION ("unrelated rename") { f.clip.setProperty (ids::name, "Renamed", nullptr); accept = true; }
    SECTION ("edits changed") { f.setGain (-9); }
    SECTION ("project replaced") { f.model.state = f.model.state.createCopy(); }
    SECTION ("source replaced") { f.source.setProperty (ids::file, juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("missing-vocal-source.wav").getFullPathName(), nullptr); }
    SECTION ("file changed")
    { REQUIRE (f.file.getFile().setLastModificationTime (requests[0].media.modified + juce::RelativeTime::seconds (4))); }
    SECTION ("clip removed") { f.clip.getParent().removeChild (f.clip, nullptr); }
    CHECK (cache.acceptExport (f.model, requests, std::move (*result)) == accept);
    CHECK ((cache.sampleFor (f.id()) != nullptr) == accept);
    CHECK_FALSE (f.model.undo.canUndo());
}

TEST_CASE ("Vocal batch cancellation and invalid source never publish partial or dry results",
           "[vocal-cache]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f;
    vocal_playback::Cache cache; cache.suspended = true; cache.synchronise (f.model);
    auto requests = cache.pendingForExport();
    vocal_background::Context context;
    bool cancelled = false;
    SECTION ("cancel before work") { context.cancelled = true; cancelled = true; }
    SECTION ("cancel during processing")
    {
        context.parentProgress = [&] (float p) { if (p > .4f) context.cancelled = true; };
        cancelled = true;
    }
    SECTION ("missing source") { requests[0].media.bytes += 1; }
    SECTION ("stale fingerprint") { requests[0].fingerprint = "stale"; }
    SECTION ("bad window") { requests[0].start = 1.0e300; }
    SECTION ("batch fails after one success")
    { requests.push_back (requests.front()); requests.back().error = "Injected later failure"; }
    const auto batch = vocal_playback::renderBatch (requests, context);
    CHECK (batch.results.empty());
    CHECK ((cancelled ? context.shouldCancel() : batch.error.isNotEmpty()));
    CHECK_FALSE (cache.ready());
}

TEST_CASE ("Vocal cache cancels superseded removed and bypassed clips without publishing old audio",
           "[vocal-cache]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f; vocal_playback::Cache cache;
    cache.synchronise (f.model);
    SECTION ("rapid edits")
    {
        for (int i = 0; i < 12; ++i) { f.setGain ((float) (-4 - i)); cache.synchronise (f.model); }
        finishCache (cache, f.model); INFO (cache.status()); REQUIRE (cache.ready());
        dsp::vocal::RenderPlanOptions plan; plan.automaticEditing = false;
        const auto stored = vocal_project::decodeAnalysis (f.source.getChildWithName (ids::VocalAnalysis), f.fingerprint);
        REQUIRE (stored.ok());
        const auto expected = vocal_project::renderClipWindowNoteEdits (
            f.audio, f.rate, f.clip, f.fingerprint, stored.analysis, 0, plan);
        CHECK (difference (cache.sampleFor (f.id())->buffer, expected.audio) == Approx (0));
    }
    SECTION ("bypassed")
    {
        f.clip.getChildWithName (ids::VocalPitchEdits).setProperty (ids::enabled, false, nullptr);
        cache.synchronise (f.model); CHECK (cache.ready()); CHECK (cache.sampleFor (f.id()) == nullptr);
    }
    SECTION ("project closed")
    { cache.clear(); CHECK (cache.ready()); CHECK (cache.sampleFor (f.id()) == nullptr); }
}

TEST_CASE ("Unsupported or stale vocal states remain explicit export requirements and silent playback errors",
           "[vocal-cache]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f;
    SECTION ("looped") { f.model.setClipLoopLengthSeconds (f.clip, .5); }
    SECTION ("warped") { f.model.setClipStretchRatio (f.clip, 2); }
    SECTION ("missing source") { f.source.getParent().removeChild (f.source, nullptr); }
    SECTION ("missing analysis")
    { f.source.removeChild (f.source.getChildWithName (ids::VocalAnalysis), nullptr); }
    vocal_playback::Cache cache; cache.synchronise (f.model); finishCache (cache, f.model);
    CHECK_FALSE (cache.ready()); CHECK (cache.sampleFor (f.id()) == nullptr);
    CHECK (cache.status().startsWith ("Vocal clip is silent:"));
    CHECK (cache.status().contains ("\"Vocal\""));
    CHECK (cache.pendingForExport().size() == 1);
}

TEST_CASE ("Offline vocal readiness guard preserves export destinations even if preflight is bypassed",
           "[.vocal-cache-native]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::TemporaryFile output { ".wav" };
    REQUIRE (output.getFile().replaceWithText ("Existing destination must survive"));
    PlaybackEngine engine; engine.prepare (24000, 256);
    auto state = std::make_unique<EngineState>(); state->vocalRendersReady = false;
    state->tracks.emplace_back(); engine.setState (std::move (state));
    SECTION ("mix")
    {
        MixExportJob job (engine, 24000, 256, .1, output.getFile(), false);
        job.run(); CHECK (job.didFail());
    }
    SECTION ("stems")
    {
        StemExportJob job (engine, 24000, 256, .1, { { 0, output.getFile() } }, [] (int, bool) {});
        job.run(); CHECK (job.didFail());
    }
    SECTION ("queue")
    {
        ExportQueueTask task; task.id = 1; task.destination = output.getFile(); task.contentSeconds = .1;
        ExportQueueJob job (engine, 24000, 256, { task }, [] (int, bool) {});
        job.run(); REQUIRE (job.getResults().size() == 1);
        CHECK (job.getResults().front().failed);
    }
    CHECK (engine.didOfflineSourceFail()); CHECK (engine.didOfflineRenderFail());
    CHECK_FALSE (engine.didOfflinePluginFail());
    CHECK (output.getFile().loadFileAsString() == "Existing destination must survive");
    auto ready = std::make_unique<EngineState>(); engine.setState (std::move (ready));
    const auto rendered = renderProject (engine, 24000, 256, .01, false);
    CHECK (rendered.getNumSamples() == 240); CHECK_FALSE (engine.didOfflineRenderFail());
}

TEST_CASE ("Vocal export preparation monitor cancellation does not wait for DSP",
           "[.vocal-cache-native]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f; vocal_playback::Cache cache; cache.suspended = true; cache.synchronise (f.model);
    VocalExportPreparation job (cache.pendingForExport());
    job.signalThreadShouldExit();
    const auto start = juce::Time::getMillisecondCounterHiRes();
    job.run();
    CHECK (juce::Time::getMillisecondCounterHiRes() - start < 250);
    CHECK (job.work.take() == nullptr);
    CHECK_FALSE (cache.ready());
}

TEST_CASE ("Offline engine refuses incomplete vocal sources and clears failure on a new valid pass",
           "[vocal-cache]")
{
    PlaybackEngine engine; engine.prepare (24000, 256);
    auto state = std::make_unique<EngineState>(); state->vocalRendersReady = false;
    engine.setState (std::move (state));
    CHECK (renderProject (engine, 24000, 256, .1, true).getNumSamples() == 0);
    CHECK (engine.didOfflineSourceFail()); CHECK (engine.didOfflineRenderFail());
    CHECK_FALSE (engine.didOfflinePluginFail());
    auto ready = std::make_unique<EngineState>(); engine.setState (std::move (ready));
    CHECK (renderProject (engine, 24000, 256, .01, false).getNumSamples() == 240);
    CHECK_FALSE (engine.didOfflineRenderFail());
}

TEST_CASE ("Profile warm vocal playback cache for two minute sources and repeated unrelated edits",
           "[.vocal-cache-profile]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    VocalCacheFixture f;
    f.audio.setSize (2, 120 * (int) f.rate);
    for (int i = 0; i < f.audio.getNumSamples(); ++i)
    {
        const float sample = .2f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 225 * i / f.rate);
        f.audio.setSample (0, i, sample); f.audio.setSample (1, i, sample * .5f);
    }
    f.storeAudio(); f.storeAnalysis(); f.setGain (-6);
    f.model.setClipLengthSeconds (f.clip, 120, nullptr);
    vocal_playback::Cache cache;
    const auto initial = juce::Time::getMillisecondCounterHiRes(); cache.synchronise (f.model);
    const double submitMs = juce::Time::getMillisecondCounterHiRes() - initial;
    finishCache (cache, f.model); REQUIRE (cache.ready());
    const auto sample = cache.sampleFor (f.id()); double maximum = 0, total = 0;
    for (int i = 0; i < 100; ++i)
    {
        f.clip.setProperty (ids::name, "Renamed " + juce::String (i), nullptr);
        f.model.setClipStartSeconds (f.clip, (double) i, nullptr);
        const auto start = juce::Time::getMillisecondCounterHiRes(); cache.synchronise (f.model);
        const auto elapsed = juce::Time::getMillisecondCounterHiRes() - start;
        total += elapsed; maximum = juce::jmax (maximum, elapsed);
        REQUIRE (cache.sampleFor (f.id()) == sample);
    }
    double editTotal = 0, editMaximum = 0;
    for (int i = 0; i < 20; ++i)
    {
        f.setGain ((float) (-7 - i));
        const auto start = juce::Time::getMillisecondCounterHiRes(); cache.synchronise (f.model);
        const auto elapsed = juce::Time::getMillisecondCounterHiRes() - start;
        editTotal += elapsed; editMaximum = juce::jmax (editMaximum, elapsed);
        REQUIRE (cache.sampleFor (f.id()) == nullptr);
    }
    finishCache (cache, f.model); REQUIRE (cache.ready());
    std::cout << "VOCAL_CACHE_PROFILE seconds=120 initial_submit_ms=" << submitMs
              << " warm_100_mean_ms=" << total / 100 << " warm_max_ms=" << maximum
              << " edits_20_mean_submit_ms=" << editTotal / 20 << " edits_max_submit_ms=" << editMaximum << '\n';
}
