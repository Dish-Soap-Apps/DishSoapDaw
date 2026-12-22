// Permanent release-safety regressions, run by EngineTests on every platform.
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "ui/PianoRollEditor.h"
#include "io/TakeRecorder.h"
#include "io/ProjectMedia.h"
#include "io/ProjectBackups.h"
#include "io/ProjectVersions.h"
#include "core/AudioDeviceStartup.h"

using namespace dishsoap;

namespace
{
    struct EditorFixture
    {
        juce::ScopedJuceInitialiser_GUI initialise;
        ProjectModel model;
        juce::ValueTree track = model.addMidiTrack ("Audit track");
        juce::String sourceId = model.addMidiSource();
        juce::ValueTree source = model.getSourceById (sourceId);
        juce::ValueTree clip = model.addClip (track, sourceId, 0.0, 4.0, "Audit A");
        PianoRollEditor editor { model };

        EditorFixture()
        {
            model.setBpm (120.0);
            editor.setSize (800, 500);
            editor.setClip (clip);
        }

        // Where things are on screen, asked of the editor so these tests
        // follow its zoom and row height rather than assuming them.
        float x (double seconds) const   { return editor.xForSeconds (seconds); }
        float row() const                { return editor.rowCentreY (72); }
        // A drag written for the 160 px-per-second zoom these tests were first
        // measured at, as the same stretch of time at today's zoom.
        float px (float pixelsAt160) const   { return pixelsAt160 * editor.pixelsPerSecond() / 160.0f; }
    };

    juce::MouseEvent mouse (juce::Component& component, float x, float y, bool dragged,
                           int modifiers = 0)
    {
        auto time = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), { x, y },
                 juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | modifiers),
                 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component,
                 time, { 136.0f, 474.0f }, time, 1, dragged };
    }

    struct FixtureFolder
    {
        juce::File root = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("dishsoap-release-audit-" + juce::Uuid().toString());
        FixtureFolder() { REQUIRE (root.createDirectory().wasOk()); }
        ~FixtureFolder() { root.deleteRecursively(); }
        juce::File wav (const juce::String& relativePath, float sample)
        {
            auto file = root.getChildFile (relativePath);
            TakeRecorder recorder;
            REQUIRE (recorder.start (file, 48000.0, 1, 16));
            juce::AudioBuffer<float> audio (1, 480);
            for (int i = 0; i < audio.getNumSamples(); ++i)
                audio.setSample (0, i, sample);
            recorder.append (audio, audio.getNumSamples());
            return recorder.finish();
        }
    };
}

TEST_CASE ("Piano roll snaps both note edges and moves to the visible grid", "[midi-snap]")
{
    for (bool dumpster : { false, true })
        for (double divisor : { 2.0, 4.0, 6.0, 8.0 / 1.5 })
            for (double swing : { 0.0, 0.75 })
            {
                EditorFixture f;
                if (dumpster)
                    f.editor.setClip (f.model.addLauncherSlotRaw (
                        f.track[ids::id], 0, f.sourceId, "Snap test", 4));
                f.editor.setGridDivisor (divisor); f.editor.setGridSwing (swing);
                const double step = music::gridStepSeconds (120, divisor);
                const double start = 2 * step, end = 6 * step;
                auto note = f.model.addNote (f.source, 72, start, end - start, .8f);
                const auto original = f.source.createCopy();
                const float delta = (float) (step * .82 * f.editor.pixelsPerSecond());
                for (int operation = 0; operation < 3; ++operation)
                {
                    CAPTURE (dumpster, divisor, swing, operation);
                    // Just inside the right edge, just inside the left edge, and
                    // past the left grip (the middle of a note moves it).
                    const float x = f.x (operation == 0 ? end : start)
                        + (operation == 0 ? -2.0f : operation == 1 ? 2.0f : 14.0f);
                    f.editor.mouseDown (mouse (f.editor, x, f.row(), false));
                    f.editor.mouseDrag (mouse (f.editor, x + delta * .5f, f.row(), true));
                    f.editor.mouseDrag (mouse (f.editor, x + delta, f.row(), true));
                    f.editor.mouseUp (mouse (f.editor, x + delta, f.row(), true));
                    const double expected = music::snapToSwungGrid (
                        (operation == 0 ? end : start) + .82 * step, step, swing);
                    if (operation == 0)
                    {
                        CHECK (f.model.noteStartSeconds (note) == Catch::Approx (start));
                        CHECK (f.model.noteStartSeconds (note) + f.model.noteLengthSeconds (note)
                               == Catch::Approx (expected).margin (1.0e-6));
                    }
                    else
                    {
                        CHECK (f.model.noteStartSeconds (note) == Catch::Approx (expected).margin (1.0e-6));
                        CHECK (f.model.noteLengthSeconds (note)
                               == Catch::Approx (operation == 1 ? end - expected : end - start).margin (1.0e-6));
                    }
                    f.model.undo.beginNewTransaction();
                    REQUIRE (f.model.undo.undo());
                    CHECK (f.source.isEquivalentTo (original));
                }
            }
}

TEST_CASE ("Pencil drawing keeps starts and ends on the grid including tiny drags", "[midi-snap]")
{
    for (double swing : { 0.0, 0.75 }) for (int cell : { 0, 1 })
    {
        EditorFixture f; f.editor.setGridSwing (swing);
        const double step = .125;
        const double start = music::swungSlotTime (cell, step, swing);
        const double end = music::swungSlotTime (cell + 1, step, swing);
        const float x = f.x (start + .01);
        f.editor.mouseDown (mouse (f.editor, x, f.row(), false));
        auto notes = ProjectModel::getNotes (f.source);
        REQUIRE (notes.getNumChildren() == 1);
        auto note = notes.getChild (0);
        CHECK (f.model.noteStartSeconds (note) == Catch::Approx (start));
        CHECK (f.model.noteLengthSeconds (note) == Catch::Approx (end - start));
        f.editor.mouseDrag (mouse (f.editor, x + f.px (2), f.row(), true));
        CHECK (f.model.noteLengthSeconds (note) == Catch::Approx (end - start));
        f.editor.mouseDrag (mouse (f.editor, x + f.px (38), f.row(), true));
        const double expectedEnd = music::snapToSwungGrid (end + 38.0 / 160, step, swing);
        CHECK (f.model.noteStartSeconds (note) + f.model.noteLengthSeconds (note)
               == Catch::Approx (expectedEnd));
        f.editor.mouseUp (mouse (f.editor, x + f.px (38), f.row(), true));
        f.model.undo.beginNewTransaction();
        REQUIRE (f.model.undo.undo()); CHECK (notes.getNumChildren() == 0);
        REQUIRE (f.model.undo.redo()); CHECK (notes.getNumChildren() == 1);
        CHECK (f.model.noteLengthSeconds (note) == Catch::Approx (expectedEnd - start));
    }
}

TEST_CASE ("Piano roll velocity shows while it is set, takes typed values and never goes silent", "[midi-velocity]")
{
    EditorFixture f;
    auto soft = f.model.addNote (f.source, 72, .5, .5, 64.0f / 127.0f);
    auto hard = f.model.addNote (f.source, 72, 1.5, .5, 102.0f / 127.0f);
    const auto midi = [] (const juce::ValueTree& n) { return (int) std::lround ((float) n[ids::velocity] * 127.0f); };

    // Typed values: whole numbers only, held to 1-127.
    CHECK (PianoRollEditor::parseVelocity ("87") == 87);
    CHECK (PianoRollEditor::parseVelocity (" 64 ") == 64);
    CHECK (PianoRollEditor::parseVelocity ("0") == 1);
    CHECK (PianoRollEditor::parseVelocity ("200") == 127);
    for (const auto* bad : { "", "abc", "-5", "12.5", "9 9" })
        CHECK (PianoRollEditor::parseVelocity (bad) == -1);

    // The selection's shared value, and setting it as one undo step.
    CHECK (f.editor.selectionVelocity() == -1);   // nothing selected
    f.editor.selectAll();
    CHECK (f.editor.selectionVelocity() == -1);   // 64 and 102 differ
    f.editor.setSelectionVelocity (100);
    CHECK (midi (soft) == 100);
    CHECK (midi (hard) == 100);
    CHECK (f.editor.selectionVelocity() == 100);
    f.model.undo.beginNewTransaction();
    REQUIRE (f.model.undo.undo());
    CHECK (midi (soft) == 64);
    CHECK (midi (hard) == 102);
    REQUIRE (f.model.undo.redo());
    CHECK (f.editor.velocityDragText().isEmpty());

    // Shift-drag on a selected note: the number shows from the press, and
    // says how far every selected note moved.
    const float x = f.x (.5) + 8.0f;
    f.editor.mouseDown (mouse (f.editor, x, f.row(), false, juce::ModifierKeys::shiftModifier));
    CHECK (f.editor.velocityDragText() == "Velocity 100  (2 notes, +0)");
    f.editor.mouseDrag (mouse (f.editor, x, f.row() - 24.0f, true, juce::ModifierKeys::shiftModifier));
    const int raised = midi (soft);
    CHECK (raised > 100);
    CHECK (midi (hard) == raised);
    CHECK (f.editor.velocityDragText()
           == "Velocity " + juce::String (raised) + "  (2 notes, +" + juce::String (raised - 100) + ")");
    // Far down: the quietest is 1, never 0 (a note-off).
    f.editor.mouseDrag (mouse (f.editor, x, f.row() + 400.0f, true, juce::ModifierKeys::shiftModifier));
    CHECK (midi (soft) == 1);
    CHECK (f.editor.velocityDragText().startsWith ("Velocity 1  "));
    f.editor.mouseUp (mouse (f.editor, x, f.row() + 400.0f, true, juce::ModifierKeys::shiftModifier));
    CHECK (f.editor.velocityDragText().isEmpty());

    // The velocity lane says the value under the pointer, and its bottom is
    // also 1 rather than 0.
    REQUIRE (f.editor.velocityLaneHeight() > 0.0f);
    const float laneTop = f.editor.velocityLaneTop();
    const float laneX = f.x (1.5) + 2.0f;
    f.editor.mouseDown (mouse (f.editor, laneX, laneTop + f.editor.velocityLaneHeight() * .5f, false));
    CHECK (midi (hard) == 64);
    CHECK (f.editor.velocityDragText() == "Velocity 64");
    f.editor.mouseDrag (mouse (f.editor, laneX, laneTop + f.editor.velocityLaneHeight() + 40.0f, true));
    CHECK (midi (hard) == 1);
    CHECK (f.editor.velocityDragText() == "Velocity 1");
    f.editor.mouseUp (mouse (f.editor, laneX, laneTop + f.editor.velocityLaneHeight() + 40.0f, true));
    CHECK (f.editor.velocityDragText().isEmpty());
}

TEST_CASE ("Piano roll Snap off and momentary Alt preserve free note editing", "[midi-snap]")
{
    for (bool alt : { false, true }) for (int operation = 0; operation < 3; ++operation)
    {
        EditorFixture f;
        f.editor.setSnapEnabled (alt); f.editor.setGridSwing (.75);
        auto note = f.model.addNote (f.source, 72, .5, .5, .8f);
        const float x = operation == 0 ? f.x (1.0) - 2 : operation == 1 ? f.x (.5) + 2 : f.x (.5) + 24;
        f.editor.mouseDown (mouse (f.editor, x, f.row(), false));
        const int modifiers = alt ? juce::ModifierKeys::altModifier : 0;
        f.editor.mouseDrag (mouse (f.editor, x + f.px (13), f.row(), true, modifiers));
        f.editor.mouseUp (mouse (f.editor, x + f.px (13), f.row(), true, modifiers));
        const double delta = 13.0 / 160;
        CHECK (f.model.noteStartSeconds (note) == Catch::Approx (operation == 0 ? .5 : .5 + delta));
        CHECK (f.model.noteLengthSeconds (note)
               == Catch::Approx (operation == 0 ? .5 + delta : operation == 1 ? .5 - delta : .5));
        CHECK (ProjectModel::getNotes (f.source).getNumChildren() == 1);
    }
}

TEST_CASE ("Piano roll resize limits keep grid alignment and a positive duration", "[midi-snap]")
{
    for (bool left : { false, true })
    {
        EditorFixture f;
        auto note = f.model.addNote (f.source, 72, .5, .5, .8f);
        const float x = left ? f.x (.5) + 2 : f.x (1.0) - 2;
        const float movedX = left ? x + f.px (150) : x - f.px (150);
        f.editor.mouseDown (mouse (f.editor, x, f.row(), false));
        f.editor.mouseDrag (mouse (f.editor, movedX, f.row(), true));
        f.editor.mouseUp (mouse (f.editor, movedX, f.row(), true));
        CHECK (f.model.noteStartSeconds (note) == Catch::Approx (left ? .875 : .5));
        CHECK (f.model.noteLengthSeconds (note) == Catch::Approx (.125));
    }
}

TEST_CASE ("Piano roll snaps multi-clip edits in visible coordinates", "[midi-snap]")
{
    EditorFixture f;
    auto otherId = f.model.addMidiSource();
    auto otherSource = f.model.getSourceById (otherId);
    auto otherClip = f.model.addClip (f.track, otherId, .31, 4, "Offset layer");
    auto note = f.model.addNote (otherSource, 72, .5, .5, .8f);
    f.editor.setClips (f.clip, { f.clip, otherClip });
    REQUIRE (f.editor.isMultiClipEditing());
    const float x = f.x (1.31) - 2;
    f.editor.mouseDown (mouse (f.editor, x, f.row(), false));
    f.editor.mouseDrag (mouse (f.editor, x + f.px (13), f.row(), true));
    f.editor.mouseUp (mouse (f.editor, x + f.px (13), f.row(), true));
    CHECK (f.model.noteStartSeconds (note) == Catch::Approx (.5));
    CHECK (f.model.noteLengthSeconds (note) == Catch::Approx (1.375 - .31 - .5));
}

TEST_CASE ("Piano roll aligns an off-grid note end and preserves the edit through save", "[midi-snap]")
{
    EditorFixture f;
    auto note = f.model.addNote (f.source, 72, .53, .38, .8f);
    const float x = f.x (.91) - 2;
    f.editor.mouseDown (mouse (f.editor, x, f.row(), false));
    f.editor.mouseDrag (mouse (f.editor, x + f.px (13), f.row(), true));
    f.editor.mouseUp (mouse (f.editor, x + f.px (13), f.row(), true));
    CHECK (f.model.noteStartSeconds (note) == Catch::Approx (.53));
    CHECK (f.model.noteLengthSeconds (note) == Catch::Approx (.47));
    FixtureFolder folder;
    const auto file = folder.root.getChildFile ("Snapped notes.dishsoap");
    REQUIRE (f.model.saveTo (file));
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    auto notes = ProjectModel::getNotes (loaded.getSourceById (f.sourceId));
    REQUIRE (notes.getNumChildren() == 1);
    CHECK (loaded.noteStartSeconds (notes.getChild (0)) == Catch::Approx (.53));
    CHECK (loaded.noteLengthSeconds (notes.getChild (0)) == Catch::Approx (.47));
}

TEST_CASE ("Piano roll swung group moves keep earlier layers and relative spacing", "[midi-snap]")
{
    EditorFixture f;
    f.clip.setProperty (ids::start, 8.0, nullptr); // active owner begins at four seconds
    auto otherId = f.model.addMidiSource();
    auto otherSource = f.model.getSourceById (otherId);
    auto otherClip = f.model.addClip (f.track, otherId, 0, 4, "Earlier layer");
    auto note = f.model.addNote (otherSource, 72, 1, .5, .8f);
    auto second = f.model.addNote (otherSource, 74, 1.41, .3, .6f);
    f.editor.setClips (f.clip, { f.clip, otherClip });
    f.editor.setGridSwing (.75); f.editor.selectAll();
    const float x = f.x (-3.0) + 14;   // past the left grip: the middle moves the notes
    f.editor.mouseDown (mouse (f.editor, x, f.row(), false));
    f.editor.mouseDrag (mouse (f.editor, x + f.px (16.4f), f.row(), true));
    f.editor.mouseUp (mouse (f.editor, x + f.px (16.4f), f.row(), true));
    CHECK (f.model.noteStartSeconds (note) == Catch::Approx (1.15625));
    CHECK (f.model.noteStartSeconds (second) - f.model.noteStartSeconds (note) == Catch::Approx (.41));
    CHECK (f.model.noteLengthSeconds (note) == Catch::Approx (.5));
    CHECK (f.model.noteLengthSeconds (second) == Catch::Approx (.3));
}

namespace
{
    struct DiskFault { bool write = false, seek = false; };
    struct FaultStream : juce::FileOutputStream
    {
        FaultStream (const juce::File& file, DiskFault& faultToUse)
            : juce::FileOutputStream (file, 0), fault (faultToUse) {}
        bool write (const void* bytes, size_t size) override
        { return ! fault.write && juce::FileOutputStream::write (bytes, size); }
        bool setPosition (juce::int64 position) override
        { return ! fault.seek && juce::FileOutputStream::setPosition (position); }
        DiskFault& fault;
    };
}

TEST_CASE ("Release audit: controller drag follows more than one mouse event", "[release-audit]")
{
    EditorFixture f;
    f.editor.setSnapEnabled (false);
    f.editor.mouseDown (mouse (f.editor, f.x (0.5), 474.0f, false));
    auto lane = ProjectModel::getControllerLane (f.source, "cc1");
    REQUIRE (lane.getNumChildren() == 1);
    auto point = lane.getChild (0);
    f.editor.mouseDrag (mouse (f.editor, f.x (1.0), 462.0f, true));
    REQUIRE (f.model.pointTimeSeconds (point) == Catch::Approx (1.0));
    f.editor.mouseDrag (mouse (f.editor, f.x (2.0), 456.0f, true));
    CHECK (f.model.pointTimeSeconds (point) == Catch::Approx (2.0));
    CHECK ((float) point[ids::value] == Catch::Approx (40.0f / 44.0f));
    f.editor.mouseUp (mouse (f.editor, f.x (2.0), 456.0f, true));
    f.model.undo.beginNewTransaction();
    REQUIRE (f.model.undo.undo());
    CHECK (lane.getNumChildren() == 0);
    REQUIRE (f.model.undo.redo());
    CHECK (f.model.pointTimeSeconds (point) == Catch::Approx (2.0));
    f.editor.mouseDown (mouse (f.editor, f.x (2.0), 456.0f, false));
    f.editor.mouseDrag (mouse (f.editor, f.x (1.0), 462.0f, true));
    f.editor.mouseDrag (mouse (f.editor, f.x (0.5), 474.0f, true));
    CHECK (f.model.pointTimeSeconds (point) == Catch::Approx (0.5));
    f.model.removeAutomationPoint (point);
    f.editor.mouseDrag (mouse (f.editor, f.x (2.0), 456.0f, true));
    CHECK (lane.getNumChildren() == 0);
}

TEST_CASE ("Release audit: copied MIDI preserves beat spacing after tempo change", "[release-audit]")
{
    EditorFixture f;
    f.model.addNoteBeats (f.source, 60, 0.0, 0.25, 0.8f);
    f.model.addNoteBeats (f.source, 64, 1.0, 0.25, 0.8f);
    f.editor.selectAll();
    f.editor.copySelection();
    f.model.setBpm (60.0);
    f.editor.pasteClipboard();
    auto notes = ProjectModel::getNotes (f.source);
    REQUIRE (notes.getNumChildren() == 4);
    CHECK ((double) notes.getChild (3)[ids::start] == Catch::Approx (1.0));
    CHECK ((double) notes.getChild (3)[ids::length] == Catch::Approx (0.25));
}

TEST_CASE ("Release audit: paste in place uses the current clip", "[release-audit]")
{
    EditorFixture f;
    f.model.addNoteBeats (f.source, 60, 1.0, 0.25, 0.8f);
    f.editor.selectAll();
    f.editor.copySelection();
    auto destinationId = f.model.addMidiSource();
    auto destination = f.model.getSourceById (destinationId);
    auto otherClip = f.model.addClip (f.track, destinationId, 4.0, 4.0, "Audit B");
    f.editor.setClip (otherClip);
    f.editor.pasteClipboardInPlace();
    CHECK (ProjectModel::getNotes (f.source).getNumChildren() == 1);
    CHECK (ProjectModel::getNotes (destination).getNumChildren() == 1);
}

TEST_CASE ("Release audit: deleting a multi-edit clip removes its editable layer", "[release-audit]")
{
    EditorFixture f;
    f.model.addNoteBeats (f.source, 60, 0.0, 0.25, 0.8f);
    auto otherId = f.model.addMidiSource();
    auto otherSource = f.model.getSourceById (otherId);
    auto otherNote = f.model.addNoteBeats (otherSource, 64, 0.0, 0.25, 0.8f);
    auto otherClip = f.model.addClip (f.track, otherId, 0.0, 4.0, "Audit B");
    f.model.addClip (f.track, otherId, 12.0, 4.0, "Surviving linked B");
    f.editor.setClips (f.clip, { f.clip, otherClip });
    REQUIRE (f.editor.multiClipCount() == 2);
    f.editor.selectAll();
    f.model.removeClip (otherClip);
    f.editor.transposeSelection (1);
    CHECK (f.editor.multiClipCount() == 1);
    CHECK ((int) otherNote[ids::note] == 64);
}

TEST_CASE ("Release audit: recording does not report unwritten audio as captured", "[release-audit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::TemporaryFile temporary (".wav");
    DiskFault fault;
    TakeRecorder recorder ([&] (const juce::File& file) { return std::make_unique<FaultStream> (file, fault); });
    REQUIRE (recorder.start (temporary.getFile(), 48000.0, 1, 16));
    juce::AudioBuffer<float> audio (1, 48000);
    for (int i = 0; i < audio.getNumSamples(); ++i)
        audio.setSample (0, i, 0.25f);

    SECTION ("failed audio block is not counted and later writes are rejected")
    {
        REQUIRE (recorder.append (audio, 128));
        fault.write = true;
        CHECK_FALSE (recorder.append (audio, audio.getNumSamples()));
        CHECK (recorder.hasError());
        CHECK (recorder.getSamplesWritten() == 128);
        fault.write = false;
        CHECK_FALSE (recorder.append (audio, 128));
        CHECK (recorder.finish().existsAsFile());
        CHECK (recorder.hasError());
    }
    SECTION ("header seek failure at close is reported")
    {
        REQUIRE (recorder.append (audio, audio.getNumSamples()));
        fault.seek = true;
        CHECK (recorder.finish().existsAsFile());
        CHECK (recorder.hasError());
    }
    SECTION ("header write failure at close is reported")
    {
        REQUIRE (recorder.append (audio, audio.getNumSamples()));
        fault.write = true;
        CHECK (recorder.finish().existsAsFile());
        CHECK (recorder.hasError());
    }
    SECTION ("healthy take preserves its samples and cannot be overwritten")
    {
        REQUIRE (recorder.append (audio, audio.getNumSamples()));
        auto file = recorder.finish();
        REQUIRE_FALSE (recorder.hasError());
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (file.createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        CHECK (reader->lengthInSamples == audio.getNumSamples());
        CHECK_FALSE (recorder.start (file, 48000.0, 1, 16));
        CHECK (file.getSize() > 96000);
    }
}

TEST_CASE ("Release audit: ambiguous missing-media names are not silently merged", "[release-audit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    FixtureFolder folder;
    folder.wav ("relocated/Pack A/loop.wav", 0.25f);
    folder.wav ("relocated/Pack B/loop.wav", -0.25f);
    ProjectModel model;
    auto firstId = model.addAudioSource (folder.root.getChildFile ("missing/Pack A/loop.wav"));
    auto secondId = model.addAudioSource (folder.root.getChildFile ("missing/Pack B/loop.wav"));
    const auto relinked = model.relinkMissingAudio (folder.root.getChildFile ("relocated"));
    // Either resolve the identities or leave ambiguity for the user to choose.
    const auto firstPath = model.getSourceById (firstId)[ids::file].toString();
    const auto secondPath = model.getSourceById (secondId)[ids::file].toString();
    CAPTURE (relinked.size(), firstPath, secondPath);
    CHECK (firstPath != secondPath);
    CHECK (relinked.isEmpty());
    CHECK (model.relinkMissingAudio (folder.root.getChildFile ("relocated/Pack A")).isEmpty());
    REQUIRE (model.relinkMissingAudioFile (firstId, folder.root.getChildFile ("relocated/Pack A/loop.wav")));
    REQUIRE (model.relinkMissingAudioFile (secondId, folder.root.getChildFile ("relocated/Pack B/loop.wav")));
    CHECK (model.getSourceById (firstId)[ids::file] != model.getSourceById (secondId)[ids::file]);
    model.undo.beginNewTransaction();
    REQUIRE (model.undo.undo());
    CHECK (model.getSourceById (secondId)[ids::file].toString() == secondPath);
}

TEST_CASE ("Release audit: media cleanup must not break an available undo", "[release-audit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    FixtureFolder folder;
    auto audio = folder.wav ("Audio/take.wav", 0.25f);
    auto project = folder.root.getChildFile ("Audit.dishsoap");
    ProjectModel model;
    project_media::SessionReferences session (model.state);
    auto sourceId = model.addAudioSource (audio);
    auto track = model.addAudioTrack ("Audio audit");
    auto clip = model.addClip (track, sourceId, 0.0, 0.01, "Take");
    REQUIRE (model.saveTo (project));
    model.undo.beginNewTransaction ("Delete take");
    model.removeClip (clip);
    const auto references = session.files();
    const auto unused = project_media::findUnused (project, references);
    REQUIRE (unused.empty());
    const auto archived = project_media::archiveUnused (project, unused);
    REQUIRE (archived.moved == 0);
    model.undo.beginNewTransaction();
    REQUIRE (model.undo.undo());
    REQUIRE (model.getSourceById (sourceId).isValid());
    CHECK (model.missingAudioFiles().isEmpty());
    ProjectModel reopened;
    REQUIRE (reopened.loadFrom (project));
    CHECK (reopened.missingAudioFiles().isEmpty());

    // A live recorder has no model Source yet, so the same live-only reference
    // check also classifies its open WAV as unused on macOS.
    auto liveAudio = folder.root.getChildFile ("Recordings/live.wav");
    TakeRecorder liveRecorder;
    REQUIRE (liveRecorder.start (liveAudio, 48000.0, 1, 16));
    session.protect (liveRecorder.getOutputFile());
    const auto liveUnused = project_media::findUnused (project, session.files());
    REQUIRE (liveUnused.empty());
    REQUIRE (project_media::archiveUnused (project, liveUnused).moved == 0);
    juce::AudioBuffer<float> liveBuffer (1, 480);
    liveBuffer.clear();
    liveRecorder.append (liveBuffer, liveBuffer.getNumSamples());
    const auto finishedRecording = liveRecorder.finish();
    CHECK (finishedRecording.existsAsFile());
}

TEST_CASE ("MIDI clipboard preserves multiple owners only in its original editing context", "[release-audit]")
{
    EditorFixture f;
    auto original = f.model.addNoteBeats (f.source, 60, 2.0, 0.25, 0.8f);
    f.model.setNoteChannel (original, 4);
    f.model.setNoteRatchet (original, 3);
    auto otherId = f.model.addMidiSource();
    auto otherSource = f.model.getSourceById (otherId);
    f.model.addNoteBeats (otherSource, 64, 1.0, 0.5, 0.6f);
    auto other = f.model.addClip (f.track, otherId, 1.0, 4.0, "Other");
    f.editor.setClips (f.clip, { f.clip, other });
    f.editor.selectAll();
    f.editor.copySelection();
    f.model.setBpm (60.0);
    f.editor.pasteClipboardInPlace();
    REQUIRE (ProjectModel::getNotes (f.source).getNumChildren() == 2);
    REQUIRE (ProjectModel::getNotes (otherSource).getNumChildren() == 2);
    CHECK ((double) ProjectModel::getNotes (f.source).getChild (1)[ids::start] == Catch::Approx (2.0));
    CHECK ((double) ProjectModel::getNotes (otherSource).getChild (1)[ids::start] == Catch::Approx (1.0));
    CHECK (ProjectModel::getNoteChannel (ProjectModel::getNotes (f.source).getChild (1)) == 4);
    auto destinationId = f.model.addMidiSource();
    auto destination = f.model.getSourceById (destinationId);
    auto destinationClip = f.model.addClip (f.track, destinationId, 4.0, 4.0, "Destination");
    f.editor.setClip (destinationClip);
    f.editor.pasteClipboardInPlace();
    REQUIRE (ProjectModel::getNotes (destination).getNumChildren() == 2);
    for (const auto note : ProjectModel::getNotes (destination))
        CHECK ((double) note[ids::start] == Catch::Approx ((int) note[ids::note] == 60 ? 2.0 : 3.0));
    CHECK (ProjectModel::getNotes (f.source).getNumChildren() == 2);
    CHECK (ProjectModel::getNotes (otherSource).getNumChildren() == 2);
    const juce::TemporaryFile saved (".dishsoap");
    REQUIRE (f.model.saveSnapshotTo (saved.getFile()));
    ProjectModel reloaded;
    REQUIRE (reloaded.loadFrom (saved.getFile()));
    CHECK (ProjectModel::getNotes (reloaded.getSourceById (destinationId)).isEquivalentTo (
        ProjectModel::getNotes (destination)));
}

TEST_CASE ("Relinking repeated references to one original remains unambiguous", "[release-audit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    FixtureFolder folder;
    auto found = folder.wav ("found/kick.wav", 0.25f);
    ProjectModel model;
    const auto missing = folder.root.getChildFile ("missing/kick.wav");
    auto first = model.addAudioSource (missing);
    auto duplicate = model.getSourceById (first).createCopy();
    const auto second = ProjectModel::newId();
    duplicate.setProperty (ids::id, second, nullptr);
    model.sources().addChild (duplicate, -1, nullptr); // legacy projects can contain separate same-path Sources
    juce::StringArray ambiguous;
    CHECK (model.relinkMissingAudio (found.getParentDirectory(), &ambiguous).size() == 2);
    CHECK (ambiguous.isEmpty());
    CHECK (model.getSourceById (first)[ids::file].toString() == found.getFullPathName());
    CHECK (model.getSourceById (second)[ids::file].toString() == found.getFullPathName());
}

TEST_CASE ("Cleanup protects saved history and undo-only media and fails closed", "[release-audit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    FixtureFolder folder;
    const auto audio = folder.wav ("Audio/used.wav", 0.2f);
    const auto unused = folder.wav ("Audio/unused.wav", 0.1f);
    const auto project = folder.root.getChildFile ("Project.dishsoap");
    ProjectModel model;
    project_media::SessionReferences session (model.state);
    auto source = model.addAudioSource (audio);
    auto track = model.addAudioTrack ("Audio");
    auto clip = model.addClip (track, source, 0, 1, "Audio");
    REQUIRE (model.saveTo (project));
    SECTION ("on-disk project is protected without any in-memory references")
    {
        const auto found = project_media::findUnused (project, {});
        REQUIRE (found.size() == 1);
        CHECK (found[0] == unused);
    }
    SECTION ("undo-only references survive a save without the deleted source")
    {
        model.undo.beginNewTransaction();
        model.removeClip (clip);
        REQUIRE (model.saveTo (project));
        const auto found = project_media::findUnused (project, session.files());
        REQUIRE (found.size() == 1);
        CHECK (found[0] == unused);
        REQUIRE (model.undo.undo());
        CHECK (model.missingAudioFiles().isEmpty());
    }
    SECTION ("backup and version remain protected after current project drops source")
    {
        SECTION ("incremental backup") { REQUIRE (project_backups::create (project).existsAsFile()); }
        SECTION ("named version") { REQUIRE (project_versions::create (project, model.state, "Keep").existsAsFile()); }
        SECTION ("autosave") { REQUIRE (model.saveSnapshotTo (project.withFileExtension ("autosave"))); }
        model.removeClip (clip);
        REQUIRE (model.saveTo (project));
        const auto found = project_media::findUnused (project, {});
        REQUIRE (found.size() == 1);
        CHECK (found[0] == unused);
    }
    SECTION ("unreadable history prevents cleanup")
    {
        const auto bad = folder.root.getChildFile ("Versions/broken.dishsoap");
        REQUIRE (bad.getParentDirectory().createDirectory());
        REQUIRE (bad.replaceWithText ("broken"));
        juce::StringArray unreadable;
        CHECK (project_media::findUnused (project, {}, &unreadable).empty());
        CHECK (unreadable.contains (bad.getFullPathName()));
        CHECK (unused.existsAsFile());
    }
}

TEST_CASE ("MIDI editor discards selected notes from a replaced source", "[release-audit]")
{
    EditorFixture f;
    auto original = f.model.addNoteBeats (f.source, 60, 1.0, 0.25, 0.8f);
    f.editor.selectAll();
    f.editor.copySelection();
    const auto replacementId = f.model.addMidiSource();
    const auto replacement = f.model.getSourceById (replacementId);
    f.clip.setProperty (ids::contentRef, replacementId, &f.model.undo);
    CHECK_FALSE (f.editor.hasNoteSelection());
    f.editor.transposeSelection (1);
    CHECK ((int) original[ids::note] == 60);
    f.editor.pasteClipboardInPlace();
    REQUIRE (ProjectModel::getNotes (replacement).getNumChildren() == 1);
    CHECK ((double) ProjectModel::getNotes (replacement).getChild (0)[ids::start] == Catch::Approx (1.0));
    CHECK (ProjectModel::getNotes (f.source).getNumChildren() == 1);
}

TEST_CASE ("A recording header failure cannot start a take", "[release-audit]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::TemporaryFile temporary (".wav");
    DiskFault fault;
    fault.write = true;
    TakeRecorder recorder ([&] (const juce::File& file) { return std::make_unique<FaultStream> (file, fault); });
    CHECK_FALSE (recorder.start (temporary.getFile(), 48000.0, 2, 24));
    CHECK (recorder.hasError());
    CHECK_FALSE (recorder.isActive());
    CHECK (recorder.getSamplesWritten() == 0);
}

namespace
{
    struct FakeDeviceConfig
    {
        bool failWithInput = false;
        int maxOutputs = 16;
        juce::StringArray outputNames { "Fake Default Output" };
        juce::StringArray inputNames { "Fake Default Input" };
        juce::StringArray failOutputNames;
        int defaultOutputIndex = 0;
        int defaultInputIndex = 0;
    };

    class FakeAudioIODevice final : public juce::AudioIODevice
    {
    public:
        FakeAudioIODevice (juce::String name, juce::String type,
                           juce::String inName, juce::String outName,
                           const FakeDeviceConfig& cfg)
            : AudioIODevice (std::move (name), std::move (type)),
              inputName (std::move (inName)),
              outputName (std::move (outName)),
              config (cfg) {}

        juce::StringArray getOutputChannelNames() override
        {
            juce::StringArray names;
            for (int i = 0; i < config.maxOutputs; ++i)
                names.add ("Out " + juce::String (i + 1));
            return names;
        }
        juce::StringArray getInputChannelNames() override { return { "In 1", "In 2" }; }
        juce::Array<double> getAvailableSampleRates() override { return { 48000.0 }; }
        juce::Array<int> getAvailableBufferSizes() override { return { 512 }; }
        int getDefaultBufferSize() override { return 512; }

        juce::String open (const juce::BigInteger& inputs,
                           const juce::BigInteger& outputs,
                           double sampleRate,
                           int bufferSizeSamples) override
        {
            const bool hasInput = inputName.isNotEmpty() && ! inputs.isZero();
            if (hasInput && config.failWithInput)
            {
                lastError = "No such file or directory";
                return lastError;
            }
            if (outputName.isNotEmpty() && config.failOutputNames.contains (outputName))
            {
                lastError = "Device busy";
                return lastError;
            }
            if (outputs.countNumberOfSetBits() > config.maxOutputs)
            {
                lastError = "Invalid channel count";
                return lastError;
            }

            activeInputs = hasInput ? inputs : juce::BigInteger();
            activeOutputs = outputName.isNotEmpty() ? outputs : juce::BigInteger();
            currentRate = sampleRate;
            currentBuffer = bufferSizeSamples;
            opened = true;
            lastError.clear();
            return {};
        }

        void close() override { opened = false; playing = false; }
        bool isOpen() override { return opened; }
        void start (juce::AudioIODeviceCallback*) override { playing = true; }
        void stop() override { playing = false; }
        bool isPlaying() override { return playing; }
        juce::String getLastError() override { return lastError; }
        int getCurrentBufferSizeSamples() override { return currentBuffer; }
        double getCurrentSampleRate() override { return currentRate; }
        int getCurrentBitDepth() override { return 32; }
        juce::BigInteger getActiveOutputChannels() const override { return activeOutputs; }
        juce::BigInteger getActiveInputChannels() const override { return activeInputs; }
        int getOutputLatencyInSamples() override { return currentBuffer; }
        int getInputLatencyInSamples() override { return currentBuffer; }

    private:
        juce::String inputName, outputName, lastError;
        FakeDeviceConfig config;
        juce::BigInteger activeInputs, activeOutputs;
        double currentRate = 48000.0;
        int currentBuffer = 512;
        bool opened = false, playing = false;
    };

    class FakeAudioIODeviceType final : public juce::AudioIODeviceType
    {
    public:
        FakeAudioIODeviceType (juce::String typeName, FakeDeviceConfig cfg)
            : AudioIODeviceType (std::move (typeName)), config (std::move (cfg)) {}

        void scanForDevices() override {}
        juce::StringArray getDeviceNames (bool wantInputNames) const override
        {
            return wantInputNames ? config.inputNames : config.outputNames;
        }
        int getDefaultDeviceIndex (bool forInput) const override
        {
            return forInput ? config.defaultInputIndex : config.defaultOutputIndex;
        }
        int getIndexOfDevice (juce::AudioIODevice* d, bool asInput) const override
        {
            if (d == nullptr) return -1;
            return getDeviceNames (asInput).indexOf (d->getName());
        }
        bool hasSeparateInputsAndOutputs() const override { return true; }
        juce::AudioIODevice* createDevice (const juce::String& outName,
                                           const juce::String& inName) override
        {
            if (outName.isNotEmpty() && ! config.outputNames.contains (outName))
                return nullptr;
            if (inName.isNotEmpty() && ! config.inputNames.contains (inName))
                return nullptr;
            const auto name = outName.isNotEmpty() ? outName : inName;
            return new FakeAudioIODevice (name, getTypeName(), inName, outName, config);
        }

    private:
        FakeDeviceConfig config;
    };
}

TEST_CASE ("Audio startup rejects empty saved DEVICESETUP XML", "[audio-startup]")
{
    CHECK_FALSE (audio_startup::hasUsableSavedAudioDevice (nullptr));

    auto wrongTag = juce::XmlDocument::parse ("<OTHER audioOutputDeviceName=\"Speakers\"/>");
    CHECK_FALSE (audio_startup::hasUsableSavedAudioDevice (wrongTag.get()));

    auto emptySetup = juce::XmlDocument::parse (
        "<DEVICESETUP deviceType=\"ALSA\" audioOutputDeviceName=\"\" audioInputDeviceName=\"\">"
        "  <MIDIINPUT name=\"Midi Through Port-0\" identifier=\"14-0\"/>"
        "</DEVICESETUP>");
    CHECK_FALSE (audio_startup::hasUsableSavedAudioDevice (emptySetup.get()));

    auto outputOnly = juce::XmlDocument::parse (
        "<DEVICESETUP deviceType=\"ALSA\" audioOutputDeviceName=\"Default ALSA Output\" audioInputDeviceName=\"\"/>");
    CHECK (audio_startup::hasUsableSavedAudioDevice (outputOnly.get()));

    auto inputOnly = juce::XmlDocument::parse (
        "<DEVICESETUP deviceType=\"ALSA\" audioOutputDeviceName=\"\" audioInputDeviceName=\"Mic\"/>");
    CHECK (audio_startup::hasUsableSavedAudioDevice (inputOnly.get()));

    auto unified = juce::XmlDocument::parse (
        "<DEVICESETUP deviceType=\"CoreAudio\" audioDeviceName=\"Built-in\"/>");
    CHECK (audio_startup::hasUsableSavedAudioDevice (unified.get()));
}

TEST_CASE ("Audio startup falls back to output-only when capture open fails", "[audio-startup]")
{
    FakeDeviceConfig cfg;
    cfg.failWithInput = true;
    cfg.maxOutputs = 2;

    juce::AudioDeviceManager dm;
    dm.addAudioDeviceType (std::make_unique<FakeAudioIODeviceType> ("FakeALSA", cfg));
    CHECK_FALSE (audio_startup::shouldPersistAudioDeviceState (dm));

    const auto result = audio_startup::openStartupAudioDevice (dm, nullptr);
    CHECK (result.opened);
    CHECK (result.outputOnlyFallback);
    CHECK_FALSE (result.discardedEmptySavedState);
    REQUIRE (dm.getCurrentAudioDevice() != nullptr);
    CHECK (audio_startup::shouldPersistAudioDeviceState (dm));
    CHECK (dm.getCurrentAudioDevice()->getActiveOutputChannels().countNumberOfSetBits() == 2);
    CHECK (dm.getCurrentAudioDevice()->getActiveInputChannels().countNumberOfSetBits() == 0);
}

TEST_CASE ("Audio startup discards empty saved XML and opens a working device", "[audio-startup]")
{
    FakeDeviceConfig cfg;
    cfg.failWithInput = true;
    cfg.maxOutputs = 2;

    juce::AudioDeviceManager dm;
    dm.addAudioDeviceType (std::make_unique<FakeAudioIODeviceType> ("FakeALSA", cfg));

    auto emptySetup = juce::XmlDocument::parse (
        "<DEVICESETUP deviceType=\"FakeALSA\" audioOutputDeviceName=\"\" audioInputDeviceName=\"\"/>");
    const auto result = audio_startup::openStartupAudioDevice (dm, emptySetup.get());
    CHECK (result.opened);
    CHECK (result.discardedEmptySavedState);
    CHECK (result.outputOnlyFallback);
    REQUIRE (dm.getCurrentAudioDevice() != nullptr);
    auto persisted = dm.createStateXml();
    CHECK (audio_startup::hasUsableSavedAudioDevice (persisted.get()));
}

TEST_CASE ("Audio startup falls back from 16 outputs to stereo duplex on 2-channel hardware", "[audio-startup]")
{
    FakeDeviceConfig cfg;
    cfg.failWithInput = false;
    cfg.maxOutputs = 2;

    juce::AudioDeviceManager dm;
    dm.addAudioDeviceType (std::make_unique<FakeAudioIODeviceType> ("FakeALSA", cfg));

    const auto result = audio_startup::openStartupAudioDevice (dm, nullptr);
    CHECK (result.opened);
    CHECK_FALSE (result.outputOnlyFallback);
    REQUIRE (dm.getCurrentAudioDevice() != nullptr);
    CHECK (dm.getCurrentAudioDevice()->getActiveInputChannels().countNumberOfSetBits() == 2);
    CHECK (dm.getCurrentAudioDevice()->getActiveOutputChannels().countNumberOfSetBits() == 2);
}

TEST_CASE ("Audio startup recovers a saved duplex device by dropping failing input", "[audio-startup]")
{
    FakeDeviceConfig cfg;
    cfg.failWithInput = true;
    cfg.maxOutputs = 2;
    cfg.outputNames = { "Default Out", "Saved Speakers" };
    cfg.inputNames = { "Saved Mic" };

    juce::AudioDeviceManager dm;
    dm.addAudioDeviceType (std::make_unique<FakeAudioIODeviceType> ("FakeALSA", cfg));

    auto saved = juce::XmlDocument::parse (
        "<DEVICESETUP deviceType=\"FakeALSA\" audioOutputDeviceName=\"Saved Speakers\" audioInputDeviceName=\"Saved Mic\"/>");
    const auto result = audio_startup::openStartupAudioDevice (dm, saved.get());
    CHECK (result.opened);
    CHECK (result.usedSavedState);
    CHECK (result.outputOnlyFallback);
    REQUIRE (dm.getCurrentAudioDevice() != nullptr);
    CHECK (dm.getCurrentAudioDevice()->getName() == "Saved Speakers");
    CHECK (dm.getCurrentAudioDevice()->getActiveInputChannels().countNumberOfSetBits() == 0);
    CHECK (dm.getCurrentAudioDevice()->getActiveOutputChannels().countNumberOfSetBits() == 2);
}

TEST_CASE ("Audio startup skips low-priority virtual ALSA outputs during fallback", "[audio-startup]")
{
    FakeDeviceConfig cfg;
    cfg.failWithInput = true;
    cfg.maxOutputs = 2;
    cfg.outputNames = {
        "Broken Default",
        "Discard all samples (playback) or generate zero samples (capture)",
        "Rate Converter Plugin Using Libav/FFmpeg Library",
        "Real Speakers"
    };
    cfg.failOutputNames = { "Broken Default" };
    cfg.defaultOutputIndex = 0;

    juce::AudioDeviceManager dm;
    dm.addAudioDeviceType (std::make_unique<FakeAudioIODeviceType> ("FakeALSA", cfg));

    const auto result = audio_startup::openStartupAudioDevice (dm, nullptr);
    CHECK (result.opened);
    CHECK (result.outputOnlyFallback);
    REQUIRE (dm.getCurrentAudioDevice() != nullptr);
    CHECK (dm.getCurrentAudioDevice()->getName() == "Real Speakers");
}

TEST_CASE ("Audio startup opens real host audio device from empty saved XML", "[.live-audio]")
{
    juce::AudioDeviceManager dm;
    auto emptySetup = juce::XmlDocument::parse (
        "<DEVICESETUP deviceType=\"ALSA\" audioOutputDeviceName=\"\" audioInputDeviceName=\"\">"
        "  <MIDIINPUT name=\"Midi Through Port-0\" identifier=\"14-0\"/>"
        "</DEVICESETUP>");

    const auto startMs = juce::Time::getMillisecondCounterHiRes();
    const auto result = audio_startup::openStartupAudioDevice (dm, emptySetup.get());
    const auto elapsedMs = juce::Time::getMillisecondCounterHiRes() - startMs;

    INFO ("elapsedMs=" << elapsedMs
          << " opened=" << result.opened
          << " outputOnlyFallback=" << result.outputOnlyFallback
          << " discardedEmptySavedState=" << result.discardedEmptySavedState
          << " lastError=" << result.lastError.toStdString());
    if (auto* dev = dm.getCurrentAudioDevice())
        INFO ("opened device=" << dev->getTypeName().toStdString()
              << " / " << dev->getName().toStdString()
              << " outCh=" << dev->getActiveOutputChannels().countNumberOfSetBits()
              << " inCh=" << dev->getActiveInputChannels().countNumberOfSetBits());

    CHECK (result.discardedEmptySavedState);
    CHECK (result.opened);
    REQUIRE (dm.getCurrentAudioDevice() != nullptr);
    CHECK (dm.getCurrentAudioDevice()->getActiveOutputChannels().countNumberOfSetBits() >= 2);
    CHECK (elapsedMs < 2000.0);
    auto persisted = dm.createStateXml();
    CHECK (audio_startup::hasUsableSavedAudioDevice (persisted.get()));
}
