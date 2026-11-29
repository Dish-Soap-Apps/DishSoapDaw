#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "ui/VocalPitchEditorComponent.h"
#include "HitTargetTestSupport.h"
#include "model/ProjectModel.h"

using namespace dishsoap;
using Catch::Approx;

namespace
{
    struct ControlsFixture
    {
        ProjectModel model;
        juce::ValueTree source, clip;
        juce::AudioBuffer<float> audio { 1, 24000 };
        juce::String fingerprint;
        vocal_editor_lifecycle::Configuration config;
        dsp::vocal::Analysis analysis;
        static constexpr double rate = 24000;

        ControlsFixture()
        {
            for (int i = 0; i < audio.getNumSamples(); ++i)
                audio.setSample (0, i, .2f * (float) std::sin (
                    2.0 * juce::MathConstants<double>::pi * 220.0 * i / rate));
            const auto track = model.addAudioTrack ("Vocal controls");
            const auto id = model.addAudioSource (juce::File::getSpecialLocation (
                juce::File::tempDirectory).getChildFile ("vocal-controls-fixture.wav"));
            source = model.getSourceById (id);
            clip = model.addClip (track, id, 0, 1, "Vocal controls");
            analysis = dsp::vocal::analyse (audio.getReadPointer (0), audio.getNumSamples(), rate);
            REQUIRE (analysis.notes.size() == 1);
            fingerprint = vocal_project::fingerprintDecodedAudio (audio, rate);
            REQUIRE (vocal_project::storeAnalysis (source, analysis, fingerprint));
            const auto first = analysis.notes.front().id;
            const auto second = vocal_project::splitClipNote (clip, fingerprint, analysis, first, .5, nullptr);
            REQUIRE (second > 0);
            vocal_project::NoteEdit edit;
            edit.noteId = first; edit.useTarget = true; edit.targetMidi = 64; edit.gainDb = -3;
            REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
            edit.noteId = second; edit.targetMidi = 67; edit.gainDb = -6;
            REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
            config.sourceLengthSeconds = 1;
            config.viewport = { 0, 1, 48, 84, 960, 520 };
            config.selectedNoteIds = { first, second };
            config.focusedNoteId = first;
            config.workflowOptions.commands = { 1, vocal_project::PitchSnapMode::chromatic, 0, 1 };
            config.workflowOptions.viewport = { 0, 1, 0, 127, .05, 6 };
            model.undo.clearUndoHistory();
        }

        auto makeEditor()
        {
            auto editor = std::make_unique<VocalPitchEditorComponent> (
                model, source, clip, audio, rate, config);
            // No native peer: Label's focus assertions are expected in Debug;
            // these tests exercise editing callbacks, not OS keyboard focus.
            editor->setVisible (true);
            return editor;
        }
    };

    template <typename T>
    T& control (VocalPitchEditorComponent& editor, const juce::String& name)
    {
        for (auto* child : editor.getChildren())
            if (auto* typed = dynamic_cast<T*> (child))
                if (typed->getComponentID() == name || typed->getTitle() == name)
                    return *typed;
        FAIL ("Missing vocal control: " + name.toStdString());
        std::abort();
    }

    juce::TextButton& button (VocalPitchEditorComponent& editor, const juce::String& name)
    {
        for (auto* child : editor.getChildren())
            if (auto* typed = dynamic_cast<juce::TextButton*> (child))
                if (typed->getButtonText() == name) return *typed;
        FAIL ("Missing vocal button: " + name.toStdString());
        std::abort();
    }

    void beginNumber (juce::Label& label, const juce::String& number)
    {
        REQUIRE (label.isEnabled());
        label.showEditor();
        REQUIRE (label.getCurrentTextEditor() != nullptr);
        label.getCurrentTextEditor()->setText (number);
    }

    void enterNumber (juce::Label& label, const juce::String& number)
    {
        beginNumber (label, number);
        label.hideEditor (false);
    }

    bool samePixels (const juce::Image& a, const juce::Image& b)
    {
        if (a.getBounds() != b.getBounds()) return false;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) return false;
        return true;
    }
}

TEST_CASE ("Production vocal inspector edits only the requested controls and undoes as one gesture",
           "[vocal-controls]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    auto editor = f.makeEditor();
    int changes = 0;
    editor->onProjectChanged = [&] { ++changes; };
    auto& gain = control<juce::Label> (*editor, "Gain (dB)");
    CHECK (gain.getText() == "Mixed");
    const auto before = f.clip.toXmlString();
    enterNumber (gain, "-4.25");
    REQUIRE (changes == 1);
    auto edits = vocal_project::clipEdits (f.clip, f.fingerprint);
    REQUIRE (edits.edits.size() == 2);
    for (const auto& edit : edits.edits) CHECK (edit.gainDb == Approx (-4.25));
    CHECK (edits.edits[0].targetMidi == Approx (64));
    CHECK (edits.edits[1].targetMidi == Approx (67));
    CHECK (gain.getText() == "-4.25");
    const auto after = f.clip.toXmlString();
    button (*editor, "Undo").onClick();
    CHECK (f.clip.toXmlString() == before);
    CHECK_FALSE (f.model.undo.canUndo());
    CHECK (gain.getText() == "Mixed");
    button (*editor, "Redo").onClick();
    CHECK (f.clip.toXmlString() == after);

    enterNumber (control<juce::Label> (*editor, "Center (%)"), "37.25");
    enterNumber (control<juce::Label> (*editor, "Drift (%)"), "150.5");
    enterNumber (control<juce::Label> (*editor, "Modulation (%)"), "42.5");
    enterNumber (control<juce::Label> (*editor, "Formant (st)"), "-2.75");
    enterNumber (control<juce::Label> (*editor, "Transition (%)"), "80.25");
    edits = vocal_project::clipEdits (f.clip, f.fingerprint);
    for (const auto& edit : edits.edits)
    {
        CHECK (edit.pitchCenter == Approx (.3725));
        CHECK (edit.drift == Approx (1.505));
        CHECK (edit.modulation == Approx (.425));
        CHECK (edit.formantSemitones == Approx (-2.75));
        CHECK (edit.transition == Approx (.8025));
        CHECK (edit.gainDb == Approx (-4.25));
    }
    const auto allChanged = f.clip.toXmlString();
    button (*editor, "Reset selected").onClick();
    CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).edits.empty());
    button (*editor, "Undo").onClick();
    CHECK (f.clip.toXmlString() == allChanged);
}

TEST_CASE ("Production vocal Before After preserves editing and reopens bypassed saved clips",
           "[vocal-controls][vocal-bypass]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    auto editor = f.makeEditor();
    enterNumber (control<juce::Label> (*editor, "Gain (dB)"), "-4.25");
    const auto corrected = f.clip.toXmlString();
    button (*editor, "Before / After").onClick();
    REQUIRE_FALSE (vocal_project::clipEdits (f.clip, f.fingerprint).enabled);
    REQUIRE (button (*editor, "Before / After").isEnabled());
    CHECK (control<juce::Label> (*editor, "Gain (dB)").getText() == "-4.25");
    CHECK (button (*editor, "Undo").isEnabled());
    const auto bypassed = f.clip.toXmlString();
    button (*editor, "Undo").onClick();
    CHECK (f.clip.toXmlString() == corrected);
    button (*editor, "Redo").onClick();
    CHECK (f.clip.toXmlString() == bypassed);
    REQUIRE (button (*editor, "Before / After").isEnabled());

    // Persist and reopen the very state that previously disabled the whole UI.
    editor.reset();
    const auto xml = juce::parseXML (bypassed);
    REQUIRE (xml != nullptr);
    auto parent = f.clip.getParent();
    const auto clipIndex = parent.indexOf (f.clip);
    parent.removeChild (f.clip, nullptr);
    f.clip = juce::ValueTree::fromXml (*xml);
    parent.addChild (f.clip, clipIndex, nullptr);
    f.model.undo.clearUndoHistory();
    editor = f.makeEditor();
    REQUIRE (button (*editor, "Before / After").isEnabled());
    enterNumber (control<juce::Label> (*editor, "Gain (dB)"), "-8");
    CHECK_FALSE (vocal_project::clipEdits (f.clip, f.fingerprint).enabled);
    const auto render = vocal_project::resolveClipWindowRenderState (
        f.clip, f.fingerprint, f.analysis, 0, 1);
    REQUIRE (render.ok());
    CHECK (render.bypassed);
    CHECK (render.edits.empty()); // Original playback must still bypass corrections.
    button (*editor, "Before / After").onClick();
    REQUIRE (vocal_project::clipEdits (f.clip, f.fingerprint).enabled);
    CHECK (control<juce::Label> (*editor, "Gain (dB)").getText() == "-8.00");
    button (*editor, "Before / After").onClick();
    button (*editor, "Reset selected").onClick();
    CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).edits.empty());
    CHECK (control<juce::Label> (*editor, "Gain (dB)").isEnabled());
    button (*editor, "Undo").onClick();
    CHECK_FALSE (vocal_project::clipEdits (f.clip, f.fingerprint).enabled);
    CHECK (button (*editor, "Before / After").isEnabled());
}

TEST_CASE ("Vocal editor can reopen a bypassed clip window with no local corrections",
           "[vocal-controls][vocal-bypass]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    REQUIRE (vocal_project::removeClipNoteEdit (
        f.clip, f.fingerprint, f.config.selectedNoteIds.back(), nullptr));
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        f.clip, f.fingerprint, false, nullptr));
    f.config.sourceStartSeconds = .5;
    f.config.sourceLengthSeconds = .5;
    f.config.viewport.endSeconds = .5;
    f.config.selectedNoteIds.erase (f.config.selectedNoteIds.begin());
    f.config.focusedNoteId = f.config.selectedNoteIds.front();
    auto editor = f.makeEditor();
    REQUIRE (button (*editor, "Before / After").isEnabled());
    REQUIRE (control<juce::Label> (*editor, "Gain (dB)").isEnabled());
    button (*editor, "Before / After").onClick();
    CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).enabled);
    CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).edits.size() == 1);
}

TEST_CASE ("Vocal note clicks release drag ownership without movement or an undo entry",
           "[vocal-controls][vocal-click]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for (bool bypassed : { false, true })
    {
        CAPTURE (bypassed);
        ControlsFixture f;
        REQUIRE (vocal_project::setClipVocalEditsEnabled (
            f.clip, f.fingerprint, ! bypassed, nullptr));
        f.config.selectedNoteIds.clear();
        f.config.focusedNoteId = 0;
        VocalAnalysisCoordinator coordinator (1);
        vocal_editor_lifecycle::Lifecycle lifecycle (coordinator, f.config);
        REQUIRE (lifecycle.open (f.source, f.clip, f.audio, f.rate).canDispatch());
        const auto before = f.clip.toXmlString();
        for (double jitter : { 0.0, 0.01 })
        {
            CAPTURE (jitter);
            const auto frame = lifecycle.runtime()->state().frame();
            const auto bounds = frame.snapshot.layout.notes.front().bounds;
            const double x = bounds.x + bounds.width * .5;
            const double y = bounds.y + bounds.height * .5;
            vocal_editor_pointer::Gesture pointer;
            REQUIRE (lifecycle.dispatchPointerBegin (pointer.begin (frame, x, y)).ok());
            REQUIRE (lifecycle.runtime()->state().liveGestureActive());
            if (jitter != 0.0)
                REQUIRE (lifecycle.dispatchPointerUpdate (pointer.update (
                    lifecycle.runtime()->state().frame(), x + jitter, y, 1.0, .125),
                    &f.model.undo).ok());
            const auto released = lifecycle.dispatchPointerFinish (pointer.finish (
                lifecycle.runtime()->state().frame(), x + jitter, y), &f.model.undo);
            INFO (released.transition.error);
            REQUIRE (released.ok());
            CHECK_FALSE (lifecycle.runtime()->state().liveGestureActive());
            CHECK (lifecycle.snapshot().canDispatch());
            CHECK (f.clip.toXmlString() == before);
            CHECK_FALSE (f.model.undo.canUndo());
        }
        const auto pitch = lifecycle.executeCommand (
            vocal_editor_keyboard::Command::pitchUp, &f.model.undo);
        REQUIRE (pitch.ok());
        CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).edits.front().targetMidi == Approx (65));
        REQUIRE (lifecycle.undo (f.model.undo).ok());
        CHECK (f.clip.toXmlString() == before);
    }
}

TEST_CASE ("Production vocal numerical editing rejects invalid or stale input and Save commits typing",
           "[vocal-controls]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    auto editor = f.makeEditor();
    auto& gain = control<juce::Label> (*editor, "Gain (dB)");
    const auto before = f.clip.toXmlString();
    for (const auto* invalid : { "", "nan", "inf", "-61", "25", "1oops" })
    {
        CAPTURE (invalid);
        enterNumber (gain, invalid);
        CHECK (f.clip.toXmlString() == before);
        CHECK_FALSE (f.model.undo.canUndo());
        CHECK (gain.getText() == "Mixed");
    }
    beginNumber (gain, "-2");
    gain.hideEditor (true); // Same path used by Escape.
    CHECK (f.clip.toXmlString() == before);
    beginNumber (gain, "-2");
    auto changed = vocal_project::clipEdits (f.clip, f.fingerprint).edits.front();
    changed.modulation = .5f;
    REQUIRE (vocal_project::setClipNoteEdit (f.clip, f.fingerprint, changed, nullptr));
    const auto externalEdit = f.clip.toXmlString();
    gain.hideEditor (false);
    CHECK (f.clip.toXmlString() == externalEdit);
    CHECK_FALSE (f.model.undo.canUndo());
    beginNumber (gain, "-7.125");
    int saves = 0;
    editor->onSave = [&]
    {
        ++saves;
        for (const auto& edit : vocal_project::clipEdits (f.clip, f.fingerprint).edits)
            CHECK (edit.gainDb == Approx (-7.125));
    };
    CHECK (editor->keyPressed (juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0)));
    CHECK (saves == 1);
    CHECK_FALSE (gain.isBeingEdited());
}

TEST_CASE ("Production vocal selectors drive pitch edits and automatic correction without implicit edits",
           "[vocal-controls]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    f.config.selectedNoteIds.resize (1);
    auto editor = f.makeEditor();
    auto& snap = control<juce::ComboBox> (*editor, "Pitch snap");
    auto& root = control<juce::ComboBox> (*editor, "Key");
    auto& mode = control<juce::ComboBox> (*editor, "Scale");
    const auto before = f.clip.toXmlString();
    CHECK_FALSE (root.isEnabled());
    snap.setSelectedId (1, juce::sendNotificationSync);
    CHECK (f.clip.toXmlString() == before);
    CHECK_FALSE (f.model.undo.canUndo());
    CHECK (editor->keyPressed (juce::KeyPress (juce::KeyPress::upKey,
                                             juce::ModifierKeys::shiftModifier, 0)));
    auto edits = vocal_project::clipEdits (f.clip, f.fingerprint);
    CHECK (edits.edits.front().targetMidi == Approx (64.01).margin (.00001));
    CHECK (edits.edits.back().targetMidi == Approx (67));
    snap.setSelectedId (3, juce::sendNotificationSync);
    CHECK (root.isEnabled());
    root.setSelectedId (3, juce::sendNotificationSync); // D
    mode.setSelectedId (3, juce::sendNotificationSync); // natural minor
    const auto selectedOnly = f.clip.toXmlString();
    CHECK (editor->keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    edits = vocal_project::clipEdits (f.clip, f.fingerprint);
    CHECK (edits.edits.front().targetMidi == Approx (65));
    CHECK (edits.edits.back().targetMidi == Approx (67));
    button (*editor, "Undo").onClick();
    CHECK (f.clip.toXmlString() == selectedOnly);
    CHECK (snap.getSelectedId() == 3); // View preference is not an audio Undo entry.
    REQUIRE (button (*editor, "Conservative").isEnabled());
    button (*editor, "Conservative").onClick();
    edits = vocal_project::clipEdits (f.clip, f.fingerprint);
    for (const auto& edit : edits.edits)
        CHECK (music::isInScale ((int) std::lround (edit.targetMidi), 2, 2));
}

TEST_CASE ("Vocal scale grid survives navigation and refuses unsafe lifecycle changes",
           "[vocal-controls]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    VocalAnalysisCoordinator coordinator (1);
    vocal_editor_lifecycle::Lifecycle lifecycle (coordinator, f.config);
    REQUIRE (lifecycle.open (f.source, f.clip, f.audio, f.rate).canDispatch());
    REQUIRE (lifecycle.setPitchSnap (vocal_project::PitchSnapMode::projectScale, 2, 2).accepted);
    const auto checkGrid = [&]
    {
        for (const auto& row : lifecycle.runtime()->state().frame().snapshot.grid.pitchRows)
        {
            CHECK (row.inScale == music::isInScale (row.midi, 2, 2));
            CHECK (row.scaleRoot == (row.midi % 12 == 2));
        }
    };
    checkGrid();
    REQUIRE (lifecycle.zoomViewportTime (480, 2).ok());
    REQUIRE (lifecycle.zoomViewportPitch (260, 2).ok());
    REQUIRE (lifecycle.panViewport (100, 20).ok());
    checkGrid();
    REQUIRE (lifecycle.executeCommand (vocal_editor_keyboard::Command::pitchUp, &f.model.undo).ok());
    checkGrid();
    REQUIRE (lifecycle.undo (f.model.undo).ok());
    checkGrid();
    const auto options = lifecycle.runtime()->options().commands;
    CHECK_FALSE (lifecycle.setPitchSnap (vocal_project::PitchSnapMode::projectScale, 12, 2).ok());
    CHECK_FALSE (lifecycle.setPitchSnap (vocal_project::PitchSnapMode::projectScale, 2, 8).ok());
    CHECK (lifecycle.runtime()->options().commands.scaleRoot == options.scaleRoot);
    const auto& frame = lifecycle.runtime()->state().frame();
    const auto& note = frame.snapshot.layout.notes.front();
    vocal_editor_pointer::Gesture gesture;
    const auto began = gesture.begin (frame, note.bounds.x + note.bounds.width * .5,
                                     note.bounds.y + note.bounds.height * .5);
    REQUIRE (lifecycle.dispatchPointerBegin (began).ok());
    CHECK_FALSE (lifecycle.setPitchSnap (vocal_project::PitchSnapMode::none, 0, 0).ok());
    REQUIRE (lifecycle.abortPointer().ok());
    CHECK (lifecycle.runtime()->options().commands.scaleRoot == 2);
    REQUIRE (lifecycle.close());
    CHECK_FALSE (lifecycle.setPitchSnap (vocal_project::PitchSnapMode::none, 0, 0).ok());
}

TEST_CASE ("Vocal arrow tuning advances through whole-step and pentatonic gaps",
           "[vocal-controls]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    f.config.selectedNoteIds.resize (1);
    f.config.workflowOptions.commands.pitchSnap = vocal_project::PitchSnapMode::projectScale;
    auto editor = f.makeEditor();
    for (int target : { 65, 67, 69, 71, 72 })
    {
        REQUIRE (editor->keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
        CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).edits.front().targetMidi == Approx (target));
    }
    for (int target : { 71, 69, 67, 65, 64 })
    {
        REQUIRE (editor->keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
        CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).edits.front().targetMidi == Approx (target));
    }
    control<juce::ComboBox> (*editor, "Scale").setSelectedId (8, juce::sendNotificationSync);
    REQUIRE (editor->keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).edits.front().targetMidi == Approx (67));
    REQUIRE (editor->keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK (vocal_project::clipEdits (f.clip, f.fingerprint).edits.front().targetMidi == Approx (64));
}

TEST_CASE ("Vocal canvas wheel and zoom inputs visibly navigate without changing audio",
           "[vocal-controls]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    auto editor = f.makeEditor();
    const auto layout = vocal_pitch_component_layout::makeLayout (980, 620, 9, true);
    const juce::Rectangle<int> bounds (layout.canvas.x, layout.canvas.y,
                                      layout.canvas.width, layout.canvas.height);
    const auto capture = [&] { return editor->createComponentSnapshot (bounds); };
    const auto before = f.clip.toXmlString();
    button (*editor, "Full view").onClick();
    const auto full = capture();
    button (*editor, "Time +").onClick();
    CHECK_FALSE (samePixels (full, capture()));
    button (*editor, "Pitch +").onClick();
    for (const int modifier : { 0, (int) juce::ModifierKeys::shiftModifier,
                               (int) juce::ModifierKeys::commandModifier, (int) juce::ModifierKeys::altModifier })
    {
        const auto prior = capture();
        const auto point = bounds.getCentre().toFloat();
        juce::MouseEvent event (juce::Desktop::getInstance().getMainMouseSource(), point,
            juce::ModifierKeys (modifier), 0, 0, 0, 0, 0, editor.get(), editor.get(),
            juce::Time::getCurrentTime(), point, juce::Time::getCurrentTime(), 0, false);
        juce::MouseWheelDetails wheel;
        wheel.deltaY = .3f;
        editor->mouseWheelMove (event, wheel);
        CHECK_FALSE (samePixels (prior, capture()));
        CHECK (f.clip.toXmlString() == before);
        CHECK_FALSE (f.model.undo.canUndo());
    }
    CHECK (editor->keyPressed (juce::KeyPress (juce::KeyPress::homeKey)));
    CHECK (samePixels (full, capture()));
}

TEST_CASE ("Vocal inspector is disabled without selected notes and survives selection changes while typing",
           "[vocal-controls]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    f.config.selectedNoteIds.clear();
    f.config.focusedNoteId = 0;
    auto editor = f.makeEditor();
    auto& gain = control<juce::Label> (*editor, "Gain (dB)");
    CHECK_FALSE (gain.isEnabled());
    CHECK (gain.getText() == "--");
    CHECK_FALSE (button (*editor, "Reset selected").isEnabled());
    CHECK (editor->keyPressed (juce::KeyPress (juce::KeyPress::tabKey)));
    REQUIRE (gain.isEnabled());
    beginNumber (gain, "-2");
    const auto before = f.clip.toXmlString();
    CHECK (editor->keyPressed (juce::KeyPress (juce::KeyPress::tabKey)));
    gain.hideEditor (false);
    CHECK (f.clip.toXmlString() == before);
    CHECK_FALSE (f.model.undo.canUndo());
}

TEST_CASE ("Production vocal tools fit minimum size and navigation never edits project audio",
           "[vocal-controls]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ControlsFixture f;
    auto editor = f.makeEditor();
    const auto before = f.clip.toXmlString();
    for (const auto size : { juce::Point<int> (980, 620), juce::Point<int> (772, 440) })
    {
        editor->setSize (size.x, size.y);
        const auto layout = vocal_pitch_component_layout::makeLayout (size.x, size.y, 7, true);
        REQUIRE (layout.ok());
        CHECK (layout.canvas.width >= 500);
        CHECK (layout.canvas.height >= 190);
        for (auto* child : editor->getChildren())
            if (child->isVisible())
            {
                INFO (child->getTitle());
                CHECK_FALSE (child->getBounds().isEmpty());
                CHECK (editor->getLocalBounds().contains (child->getBounds()));
            }
        // Every button and menu is a full-size press target at both sizes.
        {
            std::vector<hit_target_test::SmallTarget> small;
            hit_target_test::collectSmallTargets (*editor, small);
            INFO (hit_target_test::summarise (small));
            CHECK (small.empty());
        }
        const auto recovery = vocal_pitch_component_layout::makeLayout (size.x, size.y, 8, true);
        REQUIRE (recovery.ok());
        CHECK (recovery.inspector.height >= 192);
        for (const auto* name : { "Time +", "Time -", "Pitch +", "Pitch -", "Earlier",
                                 "Later", "Higher", "Lower", "Fit selected", "Full view" })
        {
            REQUIRE (button (*editor, name).isEnabled());
            button (*editor, name).onClick();
            CHECK (f.clip.toXmlString() == before);
            CHECK_FALSE (f.model.undo.canUndo());
        }
        // Optional deterministic off-screen render for visual inspection, never a native/device claim.
        const auto directory = juce::SystemStats::getEnvironmentVariable ("DISHSOAP_VOCAL_UI_SNAPSHOT_DIR", {});
        if (directory.isNotEmpty())
        {
            button (*editor, "Fit selected").onClick();
            const auto file = juce::File (directory).getChildFile ("vocal-" + juce::String (size.x) + ".png");
            auto stream = file.createOutputStream();
            REQUIRE (stream != nullptr);
            REQUIRE (stream->setPosition (0));
            REQUIRE (stream->truncate().wasOk());
            const auto image = editor->createComponentSnapshot (editor->getLocalBounds());
            REQUIRE (juce::PNGImageFormat().writeImageToStream (image, *stream));
        }
    }
}
