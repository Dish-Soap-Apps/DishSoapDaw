#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "io/ClipAudioEdit.h"
#include "io/SamplerSlices.h"
#include "ui/VocalPitchEditorComponent.h"
#include "../src/audio/AudioEditorComponent.h"
#include <thread>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    struct EditFixture
    {
        juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getNonexistentChildFile ("dishsoap-clip-edit-safety", {}, false);
        juce::File file = root.getChildFile ("original.wav");
        ProjectModel model;
        SampleCache cache;
        juce::ValueTree source, clip;
        juce::AudioBuffer<float> audio;
        static constexpr double rate = 24000.0;

        explicit EditFixture (double seconds = 2.0) : audio (2, (int) (seconds * rate))
        {
            for (int i = 0; i < audio.getNumSamples(); ++i)
            {
                const float value = .2f * (float) std::sin (
                    2.0 * juce::MathConstants<double>::pi * 220.0 * i / rate);
                audio.setSample (0, i, value);
                audio.setSample (1, i, -value * .5f);
            }
            REQUIRE (clip_audio_edit::write (audio, rate, file));
            const auto track = model.addAudioTrack ("Clip safety");
            const auto id = model.addAudioSource (file);
            source = model.getSourceById (id);
            clip = model.addClip (track, id, 0.0, seconds, "Edited vocal");
            model.setClipFollowTempo (clip, false);
        }
        ~EditFixture() { root.deleteRecursively(); }

        auto loaded() { return cache.getOrLoad (source[ids::id].toString(), file); }
        juce::String addVocalEdit (bool split = false)
        {
            auto analysis = dsp::vocal::analyse (audio.getReadPointer (0), audio.getNumSamples(), rate);
            REQUIRE_FALSE (analysis.notes.empty());
            const auto fingerprint = vocal_project::fingerprintDecodedAudio (audio, rate);
            REQUIRE (vocal_project::storeAnalysis (source, analysis, fingerprint));
            vocal_project::NoteEdit edit;
            edit.noteId = analysis.notes.front().id;
            edit.useTarget = true;
            edit.targetMidi = analysis.notes.front().centerMidi + 7.0f;
            edit.gainDb = -3.0f;
            REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
            if (split)
                REQUIRE (vocal_project::splitClipNote (clip, fingerprint, analysis,
                    edit.noteId, 1.0, nullptr) > 0);
            return fingerprint;
        }
    };

    float maximumDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        REQUIRE (a.getNumChannels() == b.getNumChannels());
        REQUIRE (a.getNumSamples() == b.getNumSamples());
        float difference = 0.0f;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                difference = std::max (difference, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
        return difference;
    }
}

TEST_CASE ("Cleanup and handoff print the production vocal window and preserve undo", "[app-safety][clip-edit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    EditFixture f;
    const auto fingerprint = f.addVocalEdit (true);
    f.model.setClipOffsetSeconds (f.clip, .25, nullptr);
    f.model.setClipLengthSeconds (f.clip, 1.5, nullptr);
    f.model.setClipGainDb (f.clip, -6.0f);
    f.model.setClipFades (f.clip, .05, .08, false);
    f.model.addClipAutomationPoint (f.clip, ids::gainDb.toString(), .1, -2.0f);
    f.model.addClipAutomationPoint (f.clip, ids::pan.toString(), .2, .4f);
    auto linked = f.model.addClip (f.clip.getParent().getParent(), f.source[ids::id].toString(), 3, 2, "Linked original");
    const auto originalClip = f.clip.createCopy();
    const auto originalSource = f.source.createCopy();
    const auto captured = clip_audio_edit::capture (f.model, f.clip);
    const auto loaded = f.loaded();
    REQUIRE (loaded != nullptr);
    const auto result = clip_audio_edit::render (captured, *loaded);
    INFO (result.error);
    REQUIRE (result.ok());
    const auto dryWindow = loaded->readRange (6000, 36000);
    const auto analysis = vocal_project::decodeAnalysis (
        f.source.getChildWithName (ids::VocalAnalysis), fingerprint);
    REQUIRE (analysis.ok());
    dsp::vocal::RenderPlanOptions options;
    options.automaticEditing = false;
    const auto expected = vocal_project::renderClipWindowNoteEdits (
        dryWindow, f.rate, f.clip, fingerprint, analysis.analysis, .25, options);
    REQUIRE (expected.rendered);
    CHECK (maximumDifference (result.audio, expected.audio) == 0.0f);
    CHECK (maximumDifference (result.audio, dryWindow) > .05f);
    CHECK (f.clip.isEquivalentTo (originalClip));

    const auto output = f.root.getChildFile ("printed.wav");
    REQUIRE (clip_audio_edit::write (result.audio, f.rate, output));
    f.model.undo.clearUndoHistory();
    const auto newId = clip_audio_edit::commit (f.model, f.clip, captured, output, 1.5, "Print vocal");
    REQUIRE (newId.isNotEmpty());
    CHECK (f.clip[ids::id] == originalClip[ids::id]);
    CHECK (f.clip[ids::gain] == originalClip[ids::gain]);
    CHECK (f.clip.getChildWithName (ids::Automation).isEquivalentTo (
        originalClip.getChildWithName (ids::Automation)));
    CHECK (f.model.clipFadeInSeconds (f.clip) == Approx (.05));
    CHECK (f.model.clipFadeOutSeconds (f.clip) == Approx (.08));
    CHECK (f.model.clipLengthSeconds (f.clip) == Approx (1.5));
    CHECK (f.model.clipOffsetSeconds (f.clip) == 0.0);
    CHECK_FALSE (f.clip.getChildWithName (ids::VocalPitchEdits).isValid());
    CHECK_FALSE (f.clip.getChildWithName (ids::VocalNoteStructure).isValid());
    CHECK (f.source.isEquivalentTo (originalSource));
    CHECK (linked[ids::contentRef] == originalSource[ids::id]);
    CHECK_FALSE (f.model.clipWarpMap (f.clip, f.model.getSourceById (newId)).needsWarp);
    REQUIRE (f.model.undo.undo());
    CHECK (f.clip.isEquivalentTo (originalClip));
    REQUIRE (f.model.undo.redo());
    CHECK (f.clip[ids::contentRef].toString() == newId);

    const auto printed = f.cache.getOrLoad (newId, output);
    REQUIRE (printed != nullptr);
    const auto secondPass = clip_audio_edit::render (clip_audio_edit::capture (f.model, f.clip), *printed);
    REQUIRE (secondPass.ok());
    CHECK (maximumDifference (secondPass.audio, result.audio) == 0.0f);
    {
        AudioEditorComponent cleaner (false);
        cleaner.requestOpen (output);
        REQUIRE (cleaner.keyPressed (juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0)));
        CHECK_FALSE (cleaner.hasUnsavedChanges());
    }
    f.cache.invalidate (newId);
    const auto returned = f.cache.getOrLoad (newId, output);
    REQUIRE (returned != nullptr);
    CHECK (maximumDifference (returned->buffer, result.audio) == 0.0f);
    const auto projectFile = f.root.getChildFile ("Session/Session.dishsoap");
    REQUIRE (projectFile.getParentDirectory().createDirectory());
    juce::StringArray warnings;
    REQUIRE (f.model.saveTo (projectFile, &warnings));
    CHECK (warnings.isEmpty());
    ProjectModel reopened;
    REQUIRE (reopened.loadFrom (projectFile));
    juce::ValueTree savedClip;
    for (auto track : reopened.tracks())
        for (auto clip : track.getChildWithName (ids::Clips))
            if (clip[ids::id] == originalClip[ids::id]) savedClip = clip;
    REQUIRE (savedClip.isValid());
    CHECK (savedClip[ids::contentRef].toString() == newId);
    CHECK_FALSE (savedClip.getChildWithName (ids::VocalPitchEdits).isValid());
    CHECK (reopened.getSourceById (originalSource[ids::id]).getChildWithName (ids::VocalAnalysis).isValid());
}

TEST_CASE ("Elastic cleanup reads the source span and does not double stretch the copy", "[app-safety][clip-edit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (int mode : { 0, 3 })
    {
        CAPTURE (mode);
        EditFixture f;
        f.model.setClipOffsetSeconds (f.clip, .25, nullptr);
        f.model.setClipLengthSeconds (f.clip, 1.0, nullptr);
        f.model.setClipStretchRatio (f.clip, 2.0);
        f.model.setClipStretchMode (f.clip, mode);
        const auto captured = clip_audio_edit::capture (f.model, f.clip);
        REQUIRE (captured.warp.needsWarp);
        CHECK (captured.warp.sourceSpanSeconds == Approx (.5));
        const auto loaded = f.loaded();
        REQUIRE (loaded != nullptr);
        const auto result = clip_audio_edit::render (captured, *loaded);
        INFO (result.error);
        REQUIRE (result.ok());
        const auto expected = dsp::renderTimeMap (loaded->readRange (6000, 12000), f.rate,
            { { 0, 0 }, { .5, 1 } }, dsp::stretchModeFromIndex (mode));
        CHECK (maximumDifference (result.audio, expected) == 0.0f);
        CHECK (result.audio.getNumSamples() == 24000);
        const auto out = f.root.getChildFile ("elastic.wav");
        REQUIRE (clip_audio_edit::write (result.audio, f.rate, out));
        const auto id = clip_audio_edit::commit (f.model, f.clip, captured, out, 1.0, "Print elastic");
        REQUIRE (id.isNotEmpty());
        CHECK_FALSE (ProjectModel::getClipFollowTempo (f.clip));
        CHECK (ProjectModel::getClipStretchRatio (f.clip) == 1.0);
        const auto printed = f.cache.getOrLoad (id, out);
        REQUIRE (printed != nullptr);
        const auto again = clip_audio_edit::render (clip_audio_edit::capture (f.model, f.clip), *printed);
        REQUIRE (again.ok());
        CHECK (maximumDifference (again.audio, result.audio) == 0.0f);
    }
}

TEST_CASE ("Offline editing follows non-linear source markers", "[app-safety][clip-edit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    EditFixture f;
    f.model.setClipFollowTempo (f.clip, true);
    f.model.addWarpMarker (f.source, .5, 1.5, 120);
    f.model.setClipOffsetSeconds (f.clip, .1, nullptr);
    f.model.setClipLengthSeconds (f.clip, 1.0, nullptr);
    f.model.setClipStretchMode (f.clip, 3);
    const auto captured = clip_audio_edit::capture (f.model, f.clip);
    REQUIRE (captured.warp.needsWarp);
    REQUIRE (captured.warp.points.size() >= 3);
    CHECK (captured.warp.sourceSpanSeconds == Approx (.8));
    const auto source = f.loaded();
    REQUIRE (source != nullptr);
    const auto result = clip_audio_edit::render (captured, *source);
    INFO (result.error);
    REQUIRE (result.ok());
    const auto expected = dsp::renderTimeMap (source->readRange (2400, 19200), f.rate,
        { { 0, 0 }, { .4, .6 }, { .8, 1 } }, dsp::StretchMode::tape);
    CHECK (maximumDifference (result.audio, expected) < .00001f);
}

TEST_CASE ("Selected cleanup never expands a tiny or empty range", "[app-safety][clip-edit]")
{
    juce::AudioBuffer<float> audio (2, 100);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 100; ++i) audio.setSample (ch, i, .25f);
    const auto invert = [] (juce::AudioBuffer<float> b, double) { b.applyGain (-1.0f); return b; };
    const auto result = clip_audio_edit::withinSelection (invert, .25, .26) (audio, 48000);
    REQUIRE (result.getNumSamples() == 100);
    int changed = 0;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 100; ++i)
            if (result.getSample (ch, i) != audio.getSample (ch, i)) ++changed;
    CHECK (changed == 2);
    CHECK (result.getSample (0, 25) == -.25f);
    CHECK (clip_audio_edit::withinSelection (invert, .25, .25) (audio, 48000).getNumSamples() == 0);
    CHECK (clip_audio_edit::withinSelection (invert, .25001, .25002) (audio, 48000).getNumSamples() == 0);
    const auto badLength = [] (juce::AudioBuffer<float>, double) { return juce::AudioBuffer<float> (2, 1); };
    CHECK (clip_audio_edit::withinSelection (badLength, .25, .50) (audio, 48000).getNumSamples() == 0);
}

TEST_CASE ("Long streamed recordings hand off only their selected source window", "[app-safety][clip-edit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    EditFixture f (61.0);
    const auto loaded = f.loaded();
    REQUIRE (loaded != nullptr);
    REQUIRE (loaded->isStreamed());
    CHECK (loaded->buffer.getNumSamples() == 0);
    f.model.setClipOffsetSeconds (f.clip, 59.75, nullptr);
    f.model.setClipLengthSeconds (f.clip, .5, nullptr);
    const auto captured = clip_audio_edit::capture (f.model, f.clip);
    const auto result = clip_audio_edit::render (captured, *loaded);
    INFO (result.error);
    REQUIRE (result.ok());
    CHECK (result.audio.getNumSamples() == 12000);
    juce::AudioBuffer<float> expected (2, 12000);
    for (int ch = 0; ch < 2; ++ch)
        expected.copyFrom (ch, 0, f.audio, ch, 1434000, 12000);
    CHECK (maximumDifference (result.audio, expected) == 0.0f);
    CHECK (loaded->buffer.getNumSamples() == 0);
    const auto out = f.root.getChildFile ("streamed-copy.wav");
    REQUIRE (clip_audio_edit::write (result.audio, f.rate, out));
    REQUIRE (clip_audio_edit::commit (f.model, f.clip, captured, out, .5, "External edit").isNotEmpty());
    CHECK (f.model.clipOffsetSeconds (f.clip) == 0.0);
    CHECK (f.file.existsAsFile());

    bool readOK = true;
    REQUIRE (f.file.deleteFile());
    loaded->readRange (0, 32, &readOK);
    CHECK_FALSE (readOK); // A missing stream must not masquerade as valid silence.
    CHECK_FALSE (clip_audio_edit::render (captured, *loaded).ok());
}

TEST_CASE ("Offline copies fail closed for stale vocal edits and unsupported clip combinations", "[app-safety][clip-edit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    EditFixture f;
    const auto fingerprint = f.addVocalEdit();
    const auto loaded = f.loaded();
    REQUIRE (loaded != nullptr);
    SECTION ("stale analysis")
    {
        f.source.getChildWithName (ids::VocalAnalysis).setProperty (ids::analysisFingerprint, "stale", nullptr);
    }
    SECTION ("stale decoded samples")
    {
        auto changed = std::make_shared<LoadedSample>();
        changed->buffer = f.audio;
        changed->buffer.setSample (0, 12000, .6f);
        changed->sampleRate = f.rate;
        const auto captured = clip_audio_edit::capture (f.model, f.clip);
        CHECK_FALSE (clip_audio_edit::render (captured, *changed).ok());
        CHECK (f.clip.isEquivalentTo (captured.clip));
        return;
    }
    SECTION ("file replaced after resident caching")
    {
        auto replacement = f.audio;
        replacement.setSample (0, 12000, .6f);
        REQUIRE (clip_audio_edit::write (replacement, f.rate, f.file));
        // Snapshot is captured AFTER replacement. A checked read still must not
        // use the old cached audio and falsely validate the original fingerprint.
    }
    SECTION ("vocal plus warp") { f.model.setClipStretchRatio (f.clip, 2.0); }
    SECTION ("loop") { f.model.setClipLoopEnabled (f.clip, true); }
    SECTION ("out of source bounds") { f.model.setClipOffsetSeconds (f.clip, 1.5, nullptr); }
    const auto captured = clip_audio_edit::capture (f.model, f.clip);
    const auto result = clip_audio_edit::render (captured, *loaded);
    CHECK_FALSE (result.ok());
    CHECK (result.error.isNotEmpty());
    CHECK (f.clip.isEquivalentTo (captured.clip));
    CHECK (f.clip.getChildWithName (ids::VocalPitchEdits)[ids::analysisFingerprint].toString() == fingerprint);
}

TEST_CASE ("Completed offline renders cannot overwrite changes made while they were running", "[app-safety][clip-edit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    EditFixture f;
    const auto captured = clip_audio_edit::capture (f.model, f.clip);
    const auto out = f.root.getChildFile ("finished.wav");
    REQUIRE (clip_audio_edit::write (f.audio, f.rate, out));
    SECTION ("clip changed") { f.model.setClipGainDb (f.clip, -3.0f); }
    SECTION ("tempo changed") { f.model.addTempoPoint (1, 95, false); }
    SECTION ("source changed") { f.source.setProperty (ids::name, "Replacement", nullptr); }
    SECTION ("project replaced") { f.model.state = f.model.state.createCopy(); }
    const auto before = f.model.state.toXmlString();
    f.model.undo.clearUndoHistory();
    CHECK_FALSE (clip_audio_edit::canCommit (f.model, f.clip, captured));
    CHECK (clip_audio_edit::commit (f.model, f.clip, captured, out, 2.0, "Should not commit").isEmpty());
    CHECK (f.model.state.toXmlString() == before);
    CHECK_FALSE (f.model.undo.canUndo());
}

TEST_CASE ("Internal float copies retain precision and headroom", "[app-safety][clip-edit]")
{
    const juce::TemporaryFile file (".wav");
    juce::AudioBuffer<float> audio (2, 64);
    for (int i = 0; i < 64; ++i)
    {
        audio.setSample (0, i, 1.25f + i * .0000001f);
        audio.setSample (1, i, -.000000001f * i);
    }
    REQUIRE (clip_audio_edit::write (audio, 48000, file.getFile()));
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file.getFile()));
    REQUIRE (reader != nullptr);
    CHECK (reader->usesFloatingPointData);
    CHECK (reader->bitsPerSample == 32);
    juce::AudioBuffer<float> decoded (2, 64);
    REQUIRE (reader->read (&decoded, 0, 64, 0, true, true));
    CHECK (maximumDifference (audio, decoded) == 0.0f);
}

TEST_CASE ("The actual vocal editor routes Save without splitting selected notes", "[app-safety][vocal-shortcuts]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    EditFixture f;
    f.addVocalEdit();
    vocal_editor_lifecycle::Configuration config;
    config.sourceLengthSeconds = 2.0;
    config.viewport = { 0, 2, 24, 108, 960, 520 };
    config.workflowOptions.commands.clipDurationSeconds = 2.0;
    config.workflowOptions.viewport = { 0, 2, 0, 127, .05, 6 };
    VocalPitchEditorComponent editor (f.model, f.source, f.clip, f.audio, f.rate, config);
    int saves = 0;
    editor.onSave = [&] { ++saves; };
    REQUIRE (editor.keyPressed (juce::KeyPress (juce::KeyPress::tabKey)));
    const auto before = f.clip.toXmlString();
    for (int modifiers : { (int) juce::ModifierKeys::commandModifier,
                          juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier })
    {
        REQUIRE (editor.keyPressed (juce::KeyPress ('s', modifiers, 0)));
        CHECK (f.clip.toXmlString() == before);
    }
    CHECK (saves == 2);
    for (int code : { 's', 'j', 'b', 'f' })
        for (int modifiers : { (int) juce::ModifierKeys::altModifier,
                              juce::ModifierKeys::commandModifier | juce::ModifierKeys::altModifier })
        {
            CAPTURE (code, modifiers);
            CHECK_FALSE (editor.keyPressed (juce::KeyPress (code, modifiers, 0)));
            CHECK (f.clip.toXmlString() == before);
        }
    REQUIRE (editor.keyPressed (juce::KeyPress ('s', 0, 0)));
    CHECK (f.clip.toXmlString() != before); // Fixture is genuinely ready and S still splits.
    CHECK (saves == 2);
}

TEST_CASE ("The background cleanup pipeline prints before processing and fails without a file", "[app-safety][clip-edit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    EditFixture f;
    f.addVocalEdit();
    const auto captured = clip_audio_edit::capture (f.model, f.clip);
    const auto source = f.loaded();
    REQUIRE (source != nullptr);
    const auto expected = clip_audio_edit::render (captured, *source);
    REQUIRE (expected.ok());
    const auto out = f.root.getChildFile ("processed.wav");
    bool invalidResult = false;
    SECTION ("valid polarity edit") {}
    SECTION ("non-finite operation output") { invalidResult = true; }
    bool ranOffMessageThread = false;
    clip_audio_edit::Rendered result;
    std::thread worker ([&]
    {
        result = clip_audio_edit::process (captured, *source,
            [&] (juce::AudioBuffer<float> input, double)
        {
            ranOffMessageThread = ! juce::MessageManager::getInstance()->isThisTheMessageThread();
            input.applyGain (-1.0f);
            if (invalidResult) input.setSample (0, 0, std::numeric_limits<float>::quiet_NaN());
            return input;
            }, out);
    });
    worker.join();
    CHECK (ranOffMessageThread);
    CHECK (f.clip.isEquivalentTo (captured.clip));
    if (invalidResult)
    {
        CHECK_FALSE (result.ok());
        CHECK (result.error.isNotEmpty());
        CHECK_FALSE (out.existsAsFile());
    }
    else
    {
        REQUIRE (result.ok());
        CHECK (out.existsAsFile());
        result.audio.applyGain (-1.0f);
        CHECK (maximumDifference (result.audio, expected.audio) == 0.0f);
    }
}

TEST_CASE ("Send to sampler cuts a stretched clip as it sounds, not its source file", "[clip-edit][sampler]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    EditFixture f;
    // A tone that rises from silence to 0.8 over the 2 s source, so a slice's
    // level shows where in the source it came from.
    const int n = f.audio.getNumSamples();
    for (int i = 0; i < n; ++i)
    {
        const float value = 0.8f * (float) i / (float) n
                          * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * i / f.rate);
        f.audio.setSample (0, i, value);
        f.audio.setSample (1, i, value);
    }
    REQUIRE (clip_audio_edit::write (f.audio, f.rate, f.file));

    // Played at half speed: the clip's 2 s hold the source's first second.
    f.model.setClipStretchRatio (f.clip, 2.0);
    const auto loaded = f.loaded();
    REQUIRE (loaded != nullptr);
    const auto rendered = clip_audio_edit::render (clip_audio_edit::capture (f.model, f.clip), *loaded);
    INFO (rendered.error);
    REQUIRE (rendered.ok());
    REQUIRE (rendered.audio.getNumSamples() == Approx (2.0 * f.rate).margin (2));

    const auto plan = sliceplan::make (2.0, { 1.0 }, 36, 92);
    REQUIRE (plan.segments.size() == 2);
    const auto state = sampler_slices::makeState (rendered.audio, f.rate, plan.segments, "Loop");
    REQUIRE (state != nullptr);
    auto* zones = state->getChildByName ("Zones");
    REQUIRE (zones != nullptr);
    REQUIRE (zones->getNumChildElements() == 2);
    auto* second = zones->getChildElement (1);
    CHECK (second->getStringAttribute ("name") == "Loop 2");
    CHECK (second->getIntAttribute ("keyLow") == 37);
    CHECK (second->getIntAttribute ("root") == 37);

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto decoded = decodeAudioBase64 (formats, second->getAllSubText());
    REQUIRE (decoded.buffer != nullptr);
    CHECK (decoded.sampleRate == f.rate);
    REQUIRE (decoded.buffer->getNumSamples() == (int) f.rate);

    // The zone is exactly the rendered clip's second half...
    const int half = (int) f.rate;
    float difference = 0.0f;
    for (int i = 0; i < half; ++i)
        difference = std::max (difference, std::abs (decoded.buffer->getSample (0, i)
                                                     - rendered.audio.getSample (0, half + i)));
    CHECK (difference < 1.0e-6f);
    // ...which is source 0.5-1 s (peak about 0.4), not source 1-2 s (about 0.8),
    // where reading the file at the clip's offset would have landed.
    const float zonePeak = decoded.buffer->getMagnitude (0, 0, half);
    const float wrongPeak = loaded->readRange (half, half).getMagnitude (0, 0, half);
    CHECK (zonePeak == Approx (0.4f).margin (0.08f));
    CHECK (wrongPeak > 0.7f);

    // A plan longer than the audio is refused rather than padded.
    const auto tooLong = sliceplan::make (3.0, { 2.5 }, 36, 92);
    CHECK (sampler_slices::makeState (rendered.audio, f.rate, tooLong.segments, "Loop") == nullptr);
}
