#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "../src/audio/AudioEditorComponent.h"
#include "../src/audio/AudioPaste.h"
#include "../src/audio/EditHistory.h"
#include "io/OfflineRender.h"
#include <thread>

using namespace dishsoap;
using Catch::Approx;

namespace
{
    juce::AudioBuffer<float> tone (int frames, double rate, double frequency)
    {
        juce::AudioBuffer<float> audio (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            const float value = .2f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * frequency * i / rate);
            audio.setSample (0, i, value);
            audio.setSample (1, i, -value);
        }
        return audio;
    }
    float difference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
    {
        REQUIRE (a.getNumChannels() == b.getNumChannels());
        REQUIRE (a.getNumSamples() == b.getNumSamples());
        float result = 0;
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                result = std::max (result, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
        return result;
    }
    bool writeFixture (const juce::AudioBuffer<float>& audio, double rate, const juce::File& file)
    {
        audio_document::Encoding encoding;
        encoding.format = audio_document::Format::wav;
        encoding.bits = 32;
        encoding.floatingPoint = true;
        return audio_document::write (audio, rate, file, encoding);
    }

    juce::Button* toolbarButton (AudioEditorComponent& editor, const juce::String& title)
    {
        for (auto* child : editor.getChildren())
            if (child->getTitle() == title)
                return dynamic_cast<juce::Button*> (child);
        return nullptr;
    }

    void activateToolbar (AudioEditorComponent& editor, const juce::String& title,
                          bool throughAccessibility = true)
    {
        auto* button = toolbarButton (editor, title);
        REQUIRE (button != nullptr);
        REQUIRE (button->isEnabled());
        if (throughAccessibility)
        {
            auto* accessibility = button->getAccessibilityHandler();
            REQUIRE (accessibility != nullptr);
            REQUIRE (accessibility->getActions().invoke (juce::AccessibilityActionType::press));
        }
        else
        {
            // JUCE does not expose an accessibility handler without a peer.
            REQUIRE (static_cast<bool> (button->onClick));
            button->onClick();
        }
        juce::MessageManager::getInstance()->runDispatchLoopUntil (30);
    }
}

TEST_CASE ("Cleaner preview obeys exclusive selection ends including the final sample", "[app-safety][cleaner-workflow]")
{
    BufferPlayer player (false);
    player.prepareForDevice (48000);
    auto audio = std::make_shared<juce::AudioBuffer<float>> (1, 10);
    for (int i = 0; i < 10; ++i) audio->setSample (0, i, (float) (i + 1));
    juce::AudioBuffer<float> output (2, 12);
    output.clear(); output.applyGain (0.0f);
    REQUIRE (player.play (audio, 48000, .2, .5));
    player.render (output, 2, 7);
    CHECK_FALSE (player.isPlaying());
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 12; ++i)
            CHECK (output.getSample (ch, i) == Approx (i >= 2 && i < 5 ? i + 1 : 0));
    REQUIRE (player.play (audio, 48000, .9));
    player.render (output, 0, 12);
    CHECK (output.getSample (0, 0) == 10.0f);
    CHECK (output.getSample (0, 1) == 0.0f);
    CHECK_FALSE (player.isPlaying());
    auto one = std::make_shared<juce::AudioBuffer<float>> (1, 1);
    one->setSample (0, 0, .25f);
    REQUIRE (player.play (one, 48000, 0));
    player.render (output, 0, 12);
    CHECK (output.getSample (0, 0) == .25f);
    CHECK_FALSE (player.isPlaying());
    CHECK_FALSE (player.play (audio, 48000, .5, .5));
    CHECK_FALSE (player.isPlaying());
    CHECK_FALSE (player.play (audio, 0, 0));
    REQUIRE (player.play (audio, 48000, 0));
    player.prepareForDevice (44100);
    player.render (output, 0, 12);
    CHECK_FALSE (player.isPlaying());
    CHECK (output.getMagnitude (0, 12) == 0.0f);
}

TEST_CASE ("Cleaner preview loops the exact range and retains fractional overshoot", "[app-safety][cleaner-workflow]")
{
    BufferPlayer player (false);
    player.prepareForDevice (44100);
    auto audio = std::make_shared<juce::AudioBuffer<float>> (1, 40);
    for (int i = 0; i < 40; ++i) audio->setSample (0, i, (float) i * .01f);
    REQUIRE (player.play (audio, 96000, .25, .425, true)); // frames [10, 17)
    juce::AudioBuffer<float> output (1, 100);
    player.render (output, 0, 13);
    player.render (output, 13, 87);
    const dsp::BandlimitedResampler expected (96000, 44100);
    for (int i = 0; i < 100; ++i)
        CHECK (output.getSample (0, i) == Approx (expected.read (audio->getReadPointer (0),
            10 + std::fmod (i * expected.ratio(), 7.0), 10, 17, true)).margin (1e-6));
    CHECK (player.isPlaying());
    CHECK (player.playhead01() >= .25);
    CHECK (player.playhead01() < .425);
    player.stop();
    player.render (output, 0, 100);
    CHECK (output.getMagnitude (0, 100) == 0.0f);
    CHECK (player.playhead01() == -1.0);
    REQUIRE (player.play (audio, 96000, .25, .275, true)); // one source frame
    player.render (output, 0, 100);
    CHECK (output.getRMSLevel (0, 0, 100) == Approx (.1).margin (1e-5));
}

TEST_CASE ("Cleaner monitoring rejects above-Nyquist tones and matches export conversion", "[app-safety][cleaner-workflow]")
{
    for (double frequency : { 440.0, 30000.0 })
    {
        CAPTURE (frequency);
        auto audio = std::make_shared<const juce::AudioBuffer<float>> (tone (96000, 96000, frequency));
        BufferPlayer player (false);
        player.prepareForDevice (48000);
        REQUIRE (player.play (audio, 96000, 0));
        juce::AudioBuffer<float> output (2, 48000);
        for (int first = 0; first < 48000; first += 257)
            player.render (output, first, std::min (257, 48000 - first));
        CHECK_FALSE (player.isPlaying());
        CHECK (difference (output, resampleBuffer (*audio, 96000, 48000)) < 1.0e-7f);
        const float rms = output.getRMSLevel (0, 1000, 46000);
        if (frequency < 1000) CHECK (rms == Approx (.141421).margin (.001));
        else CHECK (rms < .00002f);
        float phaseError = 0;
        for (int i = 0; i < 48000; ++i)
            phaseError = std::max (phaseError, std::abs (output.getSample (0, i) + output.getSample (1, i)));
        CHECK (phaseError == 0.0f);
    }
}

TEST_CASE ("Preview replacement never releases audio ownership on the callback thread", "[app-safety][cleaner-workflow]")
{
    const auto owner = std::this_thread::get_id();
    std::atomic<int> deleted { 0 }, wrongThread { 0 };
    {
        BufferPlayer player (false);
        player.prepareForDevice (48000);
        std::atomic<bool> running { true };
        std::thread callback ([&]
        {
            juce::AudioBuffer<float> output (2, 64);
            while (running.load()) player.render (output, 0, 64);
        });
        // No assertions while the joinable callback exists: always shut it down.
        bool allPlayed = true;
        for (int i = 0; i < 400; ++i)
        {
            auto audio = std::shared_ptr<juce::AudioBuffer<float>> (new juce::AudioBuffer<float> (1, 32),
                [&] (auto* buffer)
                {
                    if (std::this_thread::get_id() != owner) ++wrongThread;
                    ++deleted;
                    delete buffer;
                });
            audio->clear();
            allPlayed &= player.play (audio, 48000, 0, 1, true);
            if (i % 3 == 0) player.stop();
            player.collectGarbage();
        }
        running.store (false);
        callback.join();
        player.stop();
        player.collectGarbage();
        CHECK (allPlayed);
    }
    CHECK (deleted.load() == 400);
    CHECK (wrongThread.load() == 0);
}

TEST_CASE ("Clipboard conversion retains time pitch channel content and unaffected samples", "[app-safety][cleaner-workflow]")
{
    const auto clipboard = tone (44100, 44100, 440);
    juce::AudioBuffer<float> destination (2, 200);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 200; ++i) destination.setSample (ch, i, .75f);
    const auto pasted = audio_paste::insert (destination, clipboard, 100, 44100, 48000);
    REQUIRE (pasted.getNumSamples() == 48200);
    for (int ch = 0; ch < 2; ++ch)
    {
        CHECK (pasted.getSample (ch, 99) == .75f);
        CHECK (pasted.getSample (ch, 48100) == .75f);
    }
    const auto converted = audioedit::extract (pasted, 100, 48000);
    CHECK (difference (converted, tone (48000, 48000, 440)) < .002f);
    // Preserve the right channel when pasting stereo into mono, not just left.
    juce::AudioBuffer<float> stereo (2, 32), mono (1, 10);
    stereo.clear(); mono.clear();
    for (int i = 0; i < 32; ++i) stereo.setSample (1, i, .8f);
    const auto downmix = audio_paste::insert (mono, stereo, 0, 48000, 48000);
    CHECK (downmix.getNumChannels() == 1);
    CHECK (downmix.getSample (0, 8) == Approx (.4f));
    const auto empty = audio_paste::insert ({}, stereo, 0, 48000, 48000);
    CHECK (empty.getNumChannels() == 2);
    CHECK (difference (empty, stereo) == 0.0f);
    CHECK_FALSE (audio_paste::valid (destination, clipboard, 0, 48000));
    CHECK_FALSE (audio_paste::valid (destination, clipboard, 48000, std::numeric_limits<double>::quiet_NaN()));
    CHECK (audio_paste::insert (destination, clipboard, 100, 0, 48000).getNumSamples() == 0);
}

TEST_CASE ("Saved history revisions survive undo redo branches and retention", "[app-safety][cleaner-workflow]")
{
    EditHistory history;
    juce::AudioBuffer<float> audio (1, 2); audio.clear();
    CHECK (history.isAtSavedState());
    history.push (audio); audio.setSample (0, 0, .1f);
    CHECK_FALSE (history.isAtSavedState());
    REQUIRE (history.undo (audio)); CHECK (history.isAtSavedState());
    REQUIRE (history.redo (audio)); CHECK_FALSE (history.isAtSavedState());
    history.markSaved(); CHECK (history.isAtSavedState());
    REQUIRE (history.undo (audio)); CHECK_FALSE (history.isAtSavedState());
    history.push (audio); audio.setSample (0, 0, .2f);
    CHECK_FALSE (history.isAtSavedState()); // Same depth as saved, different branch/revision.
    CHECK_FALSE (history.canRedo());
    for (int i = 0; i < 20; ++i) { history.push (audio); audio.setSample (0, 0, (float) i); }
    int undoCount = 0;
    while (history.undo (audio)) { ++undoCount; CHECK_FALSE (history.isAtSavedState()); }
    CHECK (undoCount == 10);
    history.clear(); CHECK (history.isAtSavedState());
    CHECK_FALSE (history.canUndo()); CHECK_FALSE (history.canRedo());
}

TEST_CASE ("Actual cleaner paste Save Undo and document tabs track their own saved state", "[app-safety][cleaner-workflow]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::TemporaryFile first (".wav"), second (".wav");
    REQUIRE (writeFixture (tone (4800, 48000, 100), 48000, first.getFile()));
    REQUIRE (writeFixture (tone (4800, 48000, 200), 48000, second.getFile()));
    AudioEditorComponent editor (false);
    const auto undo = juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0);
    const auto redo = juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0);
    const auto save = juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0);
    editor.requestOpen (first.getFile());
    CHECK_FALSE (editor.hasUnsavedChanges());
    const auto copied = tone (44100, 44100, 440);
    REQUIRE (editor.pasteAudio (copied, 44100));
    CHECK (editor.hasUnsavedChanges());
    REQUIRE (editor.keyPressed (undo)); CHECK_FALSE (editor.hasUnsavedChanges());
    REQUIRE (editor.keyPressed (redo)); CHECK (editor.hasUnsavedChanges());
    REQUIRE (editor.keyPressed (save)); CHECK_FALSE (editor.hasUnsavedChanges());
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (first.getFile()));
    REQUIRE (reader != nullptr);
    CHECK (reader->lengthInSamples == 52800);
    CHECK (reader->sampleRate == 48000);
    CHECK (reader->usesFloatingPointData);
    REQUIRE (editor.keyPressed (undo)); CHECK (editor.hasUnsavedChanges());
    REQUIRE (editor.keyPressed (redo)); CHECK_FALSE (editor.hasUnsavedChanges());
    REQUIRE (editor.keyPressed (undo));
    REQUIRE (editor.pasteAudio (tone (441, 44100, 330), 44100));
    CHECK (editor.hasUnsavedChanges());
    editor.requestOpen (second.getFile());
    REQUIRE (editor.pasteAudio (tone (441, 44100, 220), 44100));
    REQUIRE (editor.keyPressed (undo));
    CHECK (editor.hasUnsavedChanges()); // Only the first tab remains dirty.
    editor.requestOpen (first.getFile());
    REQUIRE (editor.keyPressed (save)); CHECK_FALSE (editor.hasUnsavedChanges());
    editor.requestOpen (second.getFile());
    REQUIRE (editor.keyPressed (redo)); CHECK (editor.hasUnsavedChanges());
    REQUIRE (editor.keyPressed (save)); CHECK_FALSE (editor.hasUnsavedChanges());
    CHECK_FALSE (editor.pasteAudio (copied, 0));
    CHECK_FALSE (editor.hasUnsavedChanges());
    auto invalid = tone (32, 48000, 100);
    invalid.setSample (0, 10, std::numeric_limits<float>::quiet_NaN());
    CHECK_FALSE (editor.pasteAudio (invalid, 48000));
    CHECK_FALSE (editor.hasUnsavedChanges());
}

TEST_CASE ("Cleaner toolbar callbacks also work without a native peer", "[app-safety][cleaner-workflow]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    AudioEditorComponent editor (false);
    REQUIRE (editor.getPeer() == nullptr);
    REQUIRE (editor.pasteAudio (tone (441, 44100, 440), 44100));
    REQUIRE (editor.hasUnsavedChanges());
    activateToolbar (editor, "Undo edit", false);
    CHECK_FALSE (editor.hasUnsavedChanges());
    activateToolbar (editor, "Redo edit", false);
    CHECK (editor.hasUnsavedChanges());
    auto* saveAs = toolbarButton (editor, "Save audio as");
    REQUIRE (saveAs != nullptr);
    CHECK (saveAs->getTooltip().contains ("AIFF"));
}

// Explicit opt-in: requires a real desktop (or Xvfb), never an audio device.
// Native Save/Close dialog and popup restoration were also checked in the app.
TEST_CASE ("Cleaner accessible toolbar restores absent keyboard focus without stealing child focus",
           "[.cleaner-native-focus]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    AudioEditorComponent editor (false);
    REQUIRE (editor.pasteAudio (tone (441, 44100, 440), 44100));
    editor.addToDesktop (juce::ComponentPeer::windowIsTemporary);
    editor.setVisible (true);
    editor.toFront (true);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (30);
    REQUIRE (editor.getPeer() != nullptr);
    juce::Component::unfocusAllComponents();
    REQUIRE_FALSE (editor.hasKeyboardFocus (true));
    activateToolbar (editor, "Undo edit");
    CHECK_FALSE (editor.hasUnsavedChanges());
    CHECK (editor.hasKeyboardFocus (true));

    // Use a control that remains enabled after Redo. The Redo button itself
    // becomes disabled when history is exhausted and correctly relinquishes focus.
    auto* open = toolbarButton (editor, "Open audio");
    REQUIRE (open != nullptr);
    open->grabKeyboardFocus();
    REQUIRE (open->hasKeyboardFocus (false));
    activateToolbar (editor, "Redo edit");
    CHECK (editor.hasUnsavedChanges());
    CHECK (open->hasKeyboardFocus (false));
}
