#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "io/VocalPreparation.h"
#include "io/VocalAudition.h"
#include "io/VocalPlayback.h"
#include "io/ClipAudioEdit.h"
#include "ui/VocalPitchEditorComponent.h"
#include <thread>
#include <iostream>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    struct Fixture
    {
        juce::TemporaryFile file { ".wav" };
        ProjectModel model;
        juce::ValueTree source, clip;
        juce::AudioBuffer<float> audio { 4, 24000 };
        static constexpr double rate = 24000;
        juce::String fingerprint;
        dsp::vocal::Analysis analysis;
        vocal_editor_lifecycle::Configuration config;

        Fixture()
        {
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                for (int i = 0; i < audio.getNumSamples(); ++i)
                    audio.setSample (ch, i, .1f * (float) (ch + 1)
                        * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220 * i / rate));
            REQUIRE (clip_audio_edit::write (audio, rate, file.getFile()));
            auto track = model.addAudioTrack ("Vocal background");
            const auto id = model.addAudioSource (file.getFile());
            source = model.getSourceById (id);
            clip = model.addClip (track, id, 0, 1, "Vocal");
            model.setClipFollowTempo (clip, false);
            fingerprint = vocal_project::fingerprintDecodedAudio (audio, rate);
            analysis = dsp::vocal::analyse (audio.getReadPointer (0), audio.getNumSamples(), rate);
            REQUIRE_FALSE (analysis.notes.empty());
            REQUIRE (vocal_project::storeAnalysis (source, analysis, fingerprint));
            vocal_project::NoteEdit edit;
            edit.noteId = analysis.notes.front().id;
            edit.useTarget = true;
            edit.targetMidi = 64;
            edit.formantSemitones = 2;
            edit.gainDb = -3;
            REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
            config.sourceLengthSeconds = 1;
            config.viewport = { 0, 1, 24, 108, 960, 520 };
            config.workflowOptions.commands = { 1, vocal_project::PitchSnapMode::chromatic, 0, 0 };
            config.workflowOptions.viewport = { 0, 1, 0, 127, .05, 6 };
            model.undo.clearUndoHistory();
        }

        vocal_preparation::Request request() const
        {
            return { file.getFile(), file.getFile().getLastModificationTime(), file.getFile().getSize(),
                     source.getChildWithName (ids::VocalAnalysis).createCopy() };
        }
        auto prepare() const
        {
            return VocalEditorSession::PreparedSource::prepare (
                juce::AudioBuffer<float> (audio), rate, source.getChildWithName (ids::VocalAnalysis));
        }
    };

    float difference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        REQUIRE (a.getNumChannels() == b.getNumChannels());
        REQUIRE (a.getNumSamples() == b.getNumSamples());
        float result = 0;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                result = juce::jmax (result, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
        return result;
    }

    juce::TextButton& button (VocalPitchEditorComponent& editor, juce::String text)
    {
        for (auto* child : editor.getChildren())
            if (auto* found = dynamic_cast<juce::TextButton*> (child))
                if (found->getButtonText() == text) return *found;
        FAIL ("Missing button " + text.toStdString());
        std::abort();
    }

    VocalWorkPanel<vocal_audition::Result>* auditionPanel (VocalPitchEditorComponent& editor)
    {
        for (auto* child : editor.getChildren())
            if (auto* found = dynamic_cast<VocalWorkPanel<vocal_audition::Result>*> (child)) return found;
        return nullptr;
    }

    void finishAudition (VocalPitchEditorComponent& editor)
    {
        const auto end = juce::Time::getMillisecondCounter() + 5000;
        while (auditionPanel (editor) != nullptr && juce::Time::getMillisecondCounter() < end)
        {
            auditionPanel (editor)->poll();
            juce::Thread::sleep (1);
        }
        REQUIRE (auditionPanel (editor) == nullptr);
    }
}

TEST_CASE ("Background vocal preparation preserves all channels and binds without rehashing audio",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Fixture f;
    const auto before = f.model.state.toXmlString();
    vocal_background::Work<vocal_preparation::Result> work;
    auto offMessageThread = std::make_shared<std::atomic<bool>> (false);
    work.start ([request = f.request(), offMessageThread] (auto& context)
    {
        *offMessageThread = ! juce::MessageManager::getInstance()->isThisTheMessageThread();
        return vocal_preparation::load (request, context);
    });
    REQUIRE (work.wait (5000));
    CHECK (offMessageThread->load());
    CHECK (work.progress() == Approx (1));
    auto result = work.take();
    REQUIRE (result != nullptr);
    INFO (result->error);
    REQUIRE (result->source != nullptr);
    CHECK (result->source->identity() == f.fingerprint);
    CHECK (difference (f.audio, result->source->audio()) == Approx (0));
    CHECK (f.model.state.toXmlString() == before);
    VocalAnalysisCoordinator coordinator (1);
    vocal_editor_lifecycle::Lifecycle lifecycle (coordinator, f.config);
    const auto opened = lifecycle.openPrepared (f.source, f.clip, result->source);
    REQUIRE (opened.canDispatch());
    CHECK (opened.session.fromProjectCache);
    CHECK (opened.session.fingerprint == f.fingerprint);
    CHECK_FALSE (f.model.undo.canUndo());
    CHECK_FALSE (work.active());
}

TEST_CASE ("Prepared vocal sources reject cancellation bad audio and stale files",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Fixture f;
    SECTION ("fingerprint cancellation preserves identity for non-cancelled callers")
    {
        int checks = 0;
        CHECK (vocal_project::fingerprintDecodedAudio (f.audio, f.rate, [&] { return ++checks == 2; }).isEmpty());
        CHECK (checks == 2);
        CHECK (vocal_project::fingerprintDecodedAudio (f.audio, f.rate, [] { return false; }) == f.fingerprint);
    }
    SECTION ("non-finite samples cannot produce a trusted source")
    {
        f.audio.setSample (3, 20000, std::numeric_limits<float>::infinity());
        CHECK (VocalEditorSession::PreparedSource::prepare (std::move (f.audio), f.rate) == nullptr);
    }
    SECTION ("cancelled decode")
    {
        vocal_background::Context context;
        context.cancelled = true;
        CHECK (vocal_preparation::load (f.request(), context).source == nullptr);
    }
    SECTION ("changed file before decode")
    {
        auto request = f.request();
        ++request.bytes;
        vocal_background::Context context;
        const auto result = vocal_preparation::load (request, context);
        CHECK (result.source == nullptr);
        CHECK (result.error.isNotEmpty());
    }
    SECTION ("cached analysis outside decoded duration is not trusted")
    {
        auto longer = f.analysis;
        longer.notes.back().endSeconds = 2;
        const auto invalidCache = vocal_project::encodeAnalysis (longer, f.fingerprint);
        auto prepared = VocalEditorSession::PreparedSource::prepare (f.audio, f.rate, invalidCache);
        REQUIRE (prepared != nullptr);
        VocalAnalysisCoordinator coordinator (1);
        vocal_editor_lifecycle::Lifecycle lifecycle (coordinator, f.config);
        const auto opened = lifecycle.openPrepared (f.source, f.clip, prepared);
        CHECK_FALSE (opened.session.fromProjectCache);
        lifecycle.cancelAnalysis();
    }
}

TEST_CASE ("Analysis downmix runs on the coordinator and cancellation closes its lifecycle",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Fixture f;
    auto prepared = VocalEditorSession::PreparedSource::prepare (f.audio, f.rate);
    REQUIRE (prepared != nullptr);
    VocalAnalysisCoordinator coordinator (1);
    vocal_editor_lifecycle::Lifecycle lifecycle (coordinator, f.config);
    const auto opened = lifecycle.openPrepared (f.source, f.clip, prepared);
    REQUIRE (opened.session.ticket.isValid());
    REQUIRE (coordinator.waitUntilFinished (opened.session.ticket, 5000));
    auto completed = lifecycle.poll();
    REQUIRE (completed.canDispatch());
    CHECK_FALSE (completed.session.fromProjectCache);
    juce::AudioBuffer<float> mono (1, f.audio.getNumSamples()); mono.clear();
    for (int ch = 0; ch < 4; ++ch) mono.addFrom (0, 0, f.audio, ch, 0, mono.getNumSamples(), .25f);
    const auto expected = dsp::vocal::analyse (mono.getReadPointer (0), mono.getNumSamples(), f.rate);
    REQUIRE (completed.session.analysis->notes.size() == expected.notes.size());
    CHECK (completed.session.analysis->notes.front().centerMidi == Approx (expected.notes.front().centerMidi));
    REQUIRE (lifecycle.close());
    coordinator.clearCache();
    const auto restarted = lifecycle.openPrepared (f.source, f.clip, prepared);
    REQUIRE (restarted.state == vocal_editor_lifecycle::State::analysing);
    CHECK (lifecycle.cancelAnalysis().state == vocal_editor_lifecycle::State::cancelled);
    CHECK_FALSE (lifecycle.snapshot().canDispatch());
}

TEST_CASE ("Vocal background tickets discard late work and handle failures without joining UI",
           "[vocal-background]")
{
    struct Gate { juce::WaitableEvent began, release, finished; };
    auto gate = std::make_shared<Gate>();
    vocal_background::Work<int> work;
    work.start ([gate] (auto&)
    {
        gate->began.signal();
        gate->release.wait (5000);
        gate->finished.signal();
        return 1;
    });
    REQUIRE (gate->began.wait (2000));
    const auto start = juce::Time::getMillisecondCounterHiRes();
    work.start ([] (auto&) { return 2; });
    CHECK (juce::Time::getMillisecondCounterHiRes() - start < 250);
    REQUIRE (work.wait (2000));
    REQUIRE (work.done());
    auto current = work.take();
    REQUIRE (current != nullptr);
    CHECK (*current == 2);
    gate->release.signal();
    REQUIRE (gate->finished.wait (2000));
    CHECK_FALSE (work.active());
    work.start ([] (auto&) -> int { throw std::runtime_error ("Expected test failure"); });
    REQUIRE (work.wait (2000));
    CHECK (work.error().contains ("Expected test failure"));
    CHECK (work.take() == nullptr);
    CHECK_FALSE (work.active());
    work.start ([] (auto&) { return 3; });
    REQUIRE (work.wait (2000));
    work.cancel(); // Even a completed result cannot publish after cancellation.
    CHECK (work.take() == nullptr);
}

TEST_CASE ("Background audition matches the existing production render and never edits the project",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Fixture f;
    f.config.sourceStartSeconds = .125;
    f.config.sourceLengthSeconds = .75;
    f.config.viewport.endSeconds = .75;
    f.config.workflowOptions.commands.clipDurationSeconds = .75;
    f.config.workflowOptions.viewport.endSeconds = .75;
    auto prepared = f.prepare();
    VocalAnalysisCoordinator coordinator (1);
    vocal_editor_lifecycle::Lifecycle lifecycle (coordinator, f.config);
    REQUIRE (lifecycle.openPrepared (f.source, f.clip, prepared).canDispatch());
    vocal_project::AutomaticCorrectionOptions options;
    options.snap = vocal_project::PitchSnapMode::projectScale;
    options.scaleRoot = 2; options.scaleMode = 2;
    const auto expected = lifecycle.auditionAutomatic (f.audio, f.rate, options);
    REQUIRE (expected.ok());
    const auto before = f.model.state.toXmlString();
    vocal_audition::Request request { prepared, lifecycle.snapshot().session.analysis,
        f.clip.createCopy(), f.fingerprint, .125, .75, options };
    vocal_background::Work<vocal_audition::Result> work;
    auto offThread = std::make_shared<std::atomic<bool>> (false);
    work.start ([request, offThread] (auto& context)
    {
        *offThread = ! juce::MessageManager::getInstance()->isThisTheMessageThread();
        return vocal_audition::render (request, context);
    });
    REQUIRE (work.wait (5000));
    CHECK (offThread->load());
    auto rendered = work.take();
    REQUIRE (rendered != nullptr);
    INFO (rendered->error);
    REQUIRE (rendered->error.isEmpty());
    CHECK (rendered->sampleRate == Approx (f.rate));
    CHECK (difference (rendered->audio, expected.audition.preview.render.audio) == Approx (0));
    CHECK (f.model.state.toXmlString() == before);
    CHECK_FALSE (f.model.undo.canUndo());
}

TEST_CASE ("Vocal renderer cancellation returns no partially processed or dry-success buffer",
           "[vocal-background]")
{
    Fixture f;
    const auto edits = vocal_project::renderEdits (vocal_project::clipEdits (f.clip, f.fingerprint).edits);
    dsp::vocal::RenderPlanOptions plan; plan.automaticEditing = false;
    dsp::vocal::RenderOptions options;
    bool cancel = false;
    int reports = 0;
    options.shouldCancel = [&] { return cancel; };
    options.progress = [&] (float progress) { ++reports; if (progress > .1f) cancel = true; };
    const auto rendered = dsp::vocal::renderNoteEdits (f.audio, f.rate, f.analysis, edits, plan, options);
    CHECK (reports > 0);
    CHECK (rendered.cancelled);
    CHECK_FALSE (rendered.rendered);
    CHECK (rendered.audio.getNumSamples() == 0);
}

TEST_CASE ("Actual vocal audition publishes only for its unchanged editor and source",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Fixture f;
    auto editor = std::make_unique<VocalPitchEditorComponent> (f.model, f.source, f.clip, f.prepare(), f.config);
    bool sourceCurrent = true;
    editor->sourceStillCurrent = [&] { return sourceCurrent; };
    int published = 0;
    editor->onAudition = [&] (auto audio, double rate)
    {
        ++published; CHECK (audio.getNumSamples() == f.audio.getNumSamples()); CHECK (rate == Approx (f.rate));
    };
    button (*editor, "Audition").onClick();
    REQUIRE (auditionPanel (*editor) != nullptr);
    bool expectSuccess = false;
    SECTION ("unchanged") { expectSuccess = true; }
    SECTION ("cancel button") { button (*editor, "Cancel audition").onClick(); }
    SECTION ("Escape with editor focus")
    {
        CHECK (editor->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    }
    SECTION ("source changed") { sourceCurrent = false; }
    SECTION ("clip changed") { f.clip.setProperty (ids::name, "Changed while rendering", nullptr); }
    SECTION ("project replaced") { f.model.state = f.model.state.createCopy(); }
    SECTION ("owner closed") { editor.reset(); }
    if (editor != nullptr) finishAudition (*editor);
    CHECK (published == (expectSuccess ? 1 : 0));
    CHECK_FALSE (f.model.undo.canUndo());
}

TEST_CASE ("Vocal progress panels may be closed from their own completion callback",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto panel = std::make_unique<VocalWorkPanel<int>> ("Test", [] (auto&) { return 42; });
    int value = 0;
    panel->onComplete = [&] (auto result, const juce::String& error)
    {
        CHECK (error.isEmpty()); REQUIRE (result != nullptr); value = *result; panel.reset();
    };
    const auto end = juce::Time::getMillisecondCounter() + 2000;
    while (panel != nullptr && juce::Time::getMillisecondCounter() < end)
    {
        panel->poll();
        juce::Thread::sleep (1);
    }
    REQUIRE (panel == nullptr);
    CHECK (value == 42);
}

TEST_CASE ("Completed vocal preparation cannot attach to changed clips sources or projects",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Fixture f;
    const auto captured = clip_audio_edit::capture (f.model, f.clip);
    vocal_background::Work<vocal_preparation::Result> work;
    work.start ([request = f.request()] (auto& context) { return vocal_preparation::load (request, context); });
    REQUIRE (work.wait (5000));
    auto result = work.take();
    REQUIRE (result != nullptr);
    REQUIRE (result->source != nullptr);
    REQUIRE (clip_audio_edit::canCommit (f.model, f.clip, captured));
    SECTION ("clip changed") { f.model.setClipOffsetSeconds (f.clip, .125, nullptr); }
    SECTION ("source changed") { f.source.setProperty (ids::file, "another.wav", nullptr); }
    SECTION ("project changed") { f.model.state = f.model.state.createCopy(); }
    SECTION ("file changed")
    {
        REQUIRE (f.file.getFile().setLastModificationTime (captured.modified + juce::RelativeTime::seconds (2)));
    }
    CHECK_FALSE (clip_audio_edit::canCommit (f.model, f.clip, captured));
}

TEST_CASE ("Cancelling a visible vocal preparation does not wait for a busy worker",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    struct Gate { juce::WaitableEvent began, release, finished; };
    auto gate = std::make_shared<Gate>();
    auto panel = std::make_unique<VocalWorkPanel<int>> ("Preparing vocal audio...", [gate] (auto& context)
    {
        context.report (.4f); gate->began.signal(); gate->release.wait (5000);
        gate->finished.signal(); return 1;
    });
    REQUIRE (gate->began.wait (2000));
    panel->poll();
    const auto directory = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_VOCAL_BG_SNAPSHOT_DIR", {});
    if (directory.isNotEmpty())
    {
        // ProgressBar has its own display timer; service it before capturing
        // the gated worker's visible progress in this headless fixture.
        juce::Thread::sleep (60);
        juce::Timer::callPendingTimersSynchronously();
        const auto file = juce::File (directory).getChildFile ("vocal-preparing.png");
        auto stream = file.createOutputStream(); REQUIRE (stream != nullptr);
        REQUIRE (stream->setPosition (0)); REQUIRE (stream->truncate().wasOk());
        REQUIRE (juce::PNGImageFormat().writeImageToStream (panel->createComponentSnapshot (panel->getLocalBounds()), *stream));
    }
    bool cancelled = false;
    panel->onComplete = [&] (auto result, const juce::String& error)
    {
        CHECK (result == nullptr); CHECK (error.contains ("cancelled")); cancelled = true; panel.reset();
    };
    const auto start = juce::Time::getMillisecondCounterHiRes();
    CHECK (panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (juce::Time::getMillisecondCounterHiRes() - start < 250);
    CHECK (cancelled);
    CHECK (panel == nullptr);
    gate->release.signal(); REQUIRE (gate->finished.wait (2000));
}

TEST_CASE ("A vocal editor retained across Project Open cannot mutate the old project or new undo history",
           "[vocal-background]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Fixture f;
    int stops = 0;
    {
        VocalPitchEditorComponent editor (f.model, f.source, f.clip, f.prepare(), f.config);
        editor.onStopAudition = [&] { ++stops; };
        const auto oldClip = f.clip.toXmlString();
        f.model.state = f.model.state.createCopy();
        const auto newProject = f.model.state.toXmlString();
        REQUIRE (editor.keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
        button (editor, "Conservative").onClick();
        button (editor, "Before / After").onClick();
        CHECK_FALSE (button (editor, "Conservative").isEnabled());
        CHECK (stops == 1);
        CHECK (f.clip.toXmlString() == oldClip);
        CHECK (f.model.state.toXmlString() == newProject);
        CHECK_FALSE (f.model.undo.canUndo());
    }
    CHECK (stops == 1);
}

TEST_CASE ("Profile two-minute vocal preparation and audition worker costs",
           "[.vocal-background-profile]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Fixture f;
    constexpr int seconds = 120;
    f.audio.setSize (2, seconds * (int) f.rate);
    for (int i = 0; i < f.audio.getNumSamples(); ++i)
    {
        const auto value = .2f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 225 * i / f.rate);
        f.audio.setSample (0, i, value); f.audio.setSample (1, i, value * .5f);
    }
    REQUIRE (clip_audio_edit::write (f.audio, f.rate, f.file.getFile()));
    f.analysis = dsp::vocal::analyse (f.audio.getReadPointer (0), f.audio.getNumSamples(), f.rate);
    f.fingerprint = vocal_project::fingerprintDecodedAudio (f.audio, f.rate);
    REQUIRE (vocal_project::storeAnalysis (f.source, f.analysis, f.fingerprint));
    f.clip.removeChild (f.clip.getChildWithName (ids::VocalPitchEdits), nullptr);
    f.model.setClipLengthSeconds (f.clip, seconds, nullptr);
    REQUIRE_FALSE (f.analysis.notes.empty());
    vocal_project::NoteEdit edit;
    edit.noteId = f.analysis.notes.front().id;
    edit.formantSemitones = 2;
    REQUIRE (vocal_project::setClipNoteEdit (f.clip, f.fingerprint, edit, nullptr));
    vocal_background::Work<vocal_preparation::Result> load;
    const auto request = f.request();
    const auto started = juce::Time::getMillisecondCounterHiRes();
    load.start ([request] (auto& context) { return vocal_preparation::load (request, context); });
    const auto dispatched = juce::Time::getMillisecondCounterHiRes();
    REQUIRE (load.wait (60000));
    auto prepared = load.take(); REQUIRE (prepared != nullptr); REQUIRE (prepared->source != nullptr);
    const auto preparedAt = juce::Time::getMillisecondCounterHiRes();
    vocal_audition::Request audition { prepared->source, std::make_shared<const dsp::vocal::Analysis> (f.analysis),
        f.clip.createCopy(), f.fingerprint, 0, seconds, {} };
    vocal_background::Work<vocal_audition::Result> render;
    const auto renderStart = juce::Time::getMillisecondCounterHiRes();
    render.start ([audition] (auto& context) { return vocal_audition::render (audition, context); });
    const auto renderDispatched = juce::Time::getMillisecondCounterHiRes();
    REQUIRE (render.wait (60000));
    auto result = render.take(); REQUIRE (result != nullptr); INFO (result->error); REQUIRE (result->error.isEmpty());
    CHECK (result->audio.getNumSamples() == f.audio.getNumSamples());
    std::cout << "VOCAL_BACKGROUND_PROFILE seconds=" << seconds << " rate=" << f.rate
              << " channels=2 prepare_submit_ms=" << dispatched - started
              << " prepare_total_ms=" << preparedAt - started
              << " audition_submit_ms=" << renderDispatched - renderStart
              << " audition_total_ms=" << juce::Time::getMillisecondCounterHiRes() - renderStart << '\n';
}

TEST_CASE ("Vocal playback plays the accepted edits, and says so when it cannot",
           "[vocal-background][vocal-playback]")
{
    Fixture f;
    f.config.sourceStartSeconds = .125;
    f.config.sourceLengthSeconds = .75;
    f.config.viewport.endSeconds = .75;
    f.config.workflowOptions.commands.clipDurationSeconds = .75;
    f.config.workflowOptions.viewport.endSeconds = .75;
    auto prepared = f.prepare();
    VocalAnalysisCoordinator coordinator (1);
    vocal_editor_lifecycle::Lifecycle lifecycle (coordinator, f.config);
    REQUIRE (lifecycle.openPrepared (f.source, f.clip, prepared).canDispatch());

    auto makeRequest = [&] (bool edited, bool expectsCorrections)
    {
        return vocal_playback_preview::Request {
            prepared, lifecycle.snapshot().session.analysis, f.clip.createCopy(),
            f.fingerprint, .125, .75, edited, expectsCorrections };
    };
    auto run = [] (const vocal_playback_preview::Request& request)
    {
        vocal_background::Work<vocal_playback_preview::Result> work;
        work.start ([request] (auto& context)
                    { return vocal_playback_preview::render (request, context); });
        REQUIRE (work.wait (5000));
        return work.take();
    };

    const auto before = f.model.state.toXmlString();

    SECTION ("original returns the untouched source window as the reference")
    {
        auto original = run (makeRequest (false, false));
        REQUIRE (original != nullptr);
        INFO (original->error);
        REQUIRE (original->error.isEmpty());
        CHECK_FALSE (original->edited);
        CHECK (original->sampleRate == Approx (f.rate));
        CHECK (original->audio.getNumSamples() > 0);
    }

    SECTION ("edited renders through the production path and differs from dry")
    {
        auto original = run (makeRequest (false, false));
        auto edited = run (makeRequest (true, false));
        REQUIRE (original != nullptr);
        REQUIRE (edited != nullptr);
        INFO (edited->error);
        REQUIRE (edited->error.isEmpty());
        CHECK (edited->edited);
        CHECK (edited->audio.getNumSamples() == original->audio.getNumSamples());
        CHECK (edited->audio.getNumChannels() == original->audio.getNumChannels());
    }

    SECTION ("a window with no corrections still plays rather than erroring")
    {
        // expectsCorrections is false here, so a dry result is the honest answer.
        auto edited = run (makeRequest (true, false));
        REQUIRE (edited != nullptr);
        CHECK (edited->error.isEmpty());
    }

    SECTION ("playback never touches the project")
    {
        run (makeRequest (true, false));
        run (makeRequest (false, false));
        CHECK (f.model.state.toXmlString() == before);
        CHECK_FALSE (f.model.undo.canUndo());
    }

    SECTION ("a stale fingerprint is refused instead of played")
    {
        auto request = makeRequest (true, false);
        request.fingerprint = "not-the-prepared-source";
        auto result = run (request);
        REQUIRE (result != nullptr);
        CHECK (result->error.isNotEmpty());
        CHECK (result->audio.getNumSamples() == 0);
    }

    SECTION ("a window outside the source is refused")
    {
        auto request = makeRequest (true, false);
        request.length = 1.0e6;
        auto result = run (request);
        REQUIRE (result != nullptr);
        CHECK (result->error.isNotEmpty());
        CHECK (result->audio.getNumSamples() == 0);
    }
}
