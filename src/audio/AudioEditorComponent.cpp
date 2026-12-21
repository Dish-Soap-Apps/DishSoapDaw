#include "AudioEditorComponent.h"
#include "BatchProcessingPanel.h"
#include "OfflineSpectrogram.h"
#include "AudioPaste.h"
#include "core/SampleIO.h"
#include "core/AudioEditOps.h"
#include "dsp/NoiseReduce.h"
#include "dsp/NoiseReductionOperation.h"
#include "ui/ConfirmFileOverwrite.h"
#include "dsp/StretchRender.h"
#include "ui/theme/Tokens.h"

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;

    AudioEditorComponent::AudioEditorComponent (bool enableAudioOutput)
        : player (enableAudioOutput)
    {
        formats.registerBasicFormats();
        documents.push_back (std::make_unique<DocumentState>());

        tabs.setMinimumTabScaleFactor (0.45);
        tabs.onSelected = [this] (int index)
        {
            if (! rebuildingTabs)
                selectDocument (index);
        };
        addAndMakeVisible (tabs);

        addAndMakeVisible (wave);
        wave.setShowEnvelope (false);

        auto add = [this] (TextButton& b, std::function<void()> fn)
        {
            b.onClick = [this, action = std::move (fn)]
            {
                // Accessibility activation need not focus the button like a
                // mouse click does. Give popup menus a valid focus target to
                // restore, so Save/Undo/Redo still work after they close.
                if (getPeer() != nullptr && isShowing() && ! hasKeyboardFocus (true)
                    && ! isCurrentlyBlockedByAnotherModalComponent())
                    grabKeyboardFocus();
                action();
            };
            addAndMakeVisible (b);
        };
        add (openBtn,   [this] { openInteractive(); });
        add (closeBtn,  [this] { closeActiveDocument(); });
        add (saveBtn,   [this] { save(); });
        add (saveAsBtn, [this] { saveAsInteractive(); });
        add (playBtn,   [this] { togglePlay(); });
        spectralBtn.setClickingTogglesState (true);
        add (spectralBtn, [this] { setSpectralView (spectralBtn.getToggleState()); });
        add (editBtn,   [this] { showEditMenu(); });
        add (noiseBtn,  [this] { showNoiseMenu(); });
        add (batchBtn,  [this] { showBatchProcessing(); });
        add (undoBtn,   [this] { doUndo(); });
        add (redoBtn,   [this] { doRedo(); });
        loopBtn.setClickingTogglesState (true);
        addAndMakeVisible (loopBtn);

        openBtn.setTooltip   ("Open an audio file");
        closeBtn.setTooltip  ("Close the current file (Command-W)");
        saveBtn.setTooltip   ("Save the current audio file (Command-S)");
        saveAsBtn.setTooltip ("Save a new WAV, AIFF or FLAC copy");
        playBtn.setTooltip   ("Play or stop from the cursor (Space)");
        loopBtn.setTooltip   ("Loop the selection while playing");
        spectralBtn.setTooltip ("Show a non-destructive time-frequency view of the audio");
        editBtn.setTooltip   ("Open destructive editing tools");
        noiseBtn.setTooltip  ("Open noise cleanup and preview tools");
        batchBtn.setTooltip  ("Process an ordered edit/restoration chain across multiple files");
        undoBtn.setTooltip   ("Undo the last edit (Command-Z)");
        redoBtn.setTooltip   ("Redo the last edit (Command-Shift-Z)");

        openBtn.setTitle ("Open audio");
        closeBtn.setTitle ("Close current audio file");
        saveBtn.setTitle ("Save audio");
        saveAsBtn.setTitle ("Save audio as");
        playBtn.setTitle ("Play or stop audio");
        loopBtn.setTitle ("Loop selection");
        spectralBtn.setTitle ("Toggle spectral view");
        editBtn.setTitle ("Edit tools");
        noiseBtn.setTitle ("Noise tools");
        batchBtn.setTitle ("Batch process audio files");
        undoBtn.setTitle ("Undo edit");
        redoBtn.setTitle ("Redo edit");

        // Click places the play cursor; space plays from it (or the selection).
        wave.onCursorPlaced = [this] (double f) { doc().cursor01 = f; };
        wave.onSelectionChanged = [this] (double a, double b, bool valid)
        {
            auto& d = doc();
            d.selectionA = a;
            d.selectionB = b;
            d.hasSelection = valid;
        };
        wave.onViewChanged = [this] (double, double)
        {
            if (spectralBtn.getToggleState())
                requestSpectrogramRender();
        };
        setWantsKeyboardFocus (true);
        startTimerHz (30);

        addAndMakeVisible (info);
        info.setColour (Label::textColourId, c::dim);
        info.setFont (theme::type::mono (11.0f));
        info.setJustificationType (Justification::centredLeft);
        refreshInfo();

        addAndMakeVisible (status);
        setStatus ("Open an audio file (or drop one here) to start editing.", StatusBanner::Tone::info);
        refreshTabs();
        showActiveDocument();
        updateActionState();

        setSize (1100, 620);
    }

    AudioEditorComponent::~AudioEditorComponent()
    {
        ++spectrogramGeneration;
        spectrogramPool.removeAllJobs (true, -1);
    }

    AudioEditorComponent::DocumentState& AudioEditorComponent::doc()
    {
        jassert (isPositiveAndBelow (activeDocument, (int) documents.size()));
        return *documents[(size_t) activeDocument];
    }

    const AudioEditorComponent::DocumentState& AudioEditorComponent::doc() const
    {
        jassert (isPositiveAndBelow (activeDocument, (int) documents.size()));
        return *documents[(size_t) activeDocument];
    }

    int AudioEditorComponent::findDocument (const DocumentState* target, const Uuid& identity) const
    {
        for (int i = 0; i < (int) documents.size(); ++i)
            if (documents[(size_t) i].get() == target && documents[(size_t) i]->identity == identity)
                return i;
        return -1;
    }

    int AudioEditorComponent::findOpenFile (const File& file) const
    {
        for (int i = 0; i < (int) documents.size(); ++i)
            if (documents[(size_t) i]->file == file)
                return i;
        return -1;
    }

    bool AudioEditorComponent::isPlaceholder (const DocumentState& d) const
    {
        return d.file == File() && d.buffer.getNumSamples() == 0 && ! d.dirty;
    }

    void AudioEditorComponent::resetPlaybackUi()
    {
        player.stop();
        playBtn.setButtonText ("Play");
        playBtn.setToggleState (false, dontSendNotification);
        wave.setPlayhead01 (-1.0);
    }

    void AudioEditorComponent::selectDocument (int index)
    {
        if (! isPositiveAndBelow (index, (int) documents.size()) || index == activeDocument)
            return;

        resetPlaybackUi();
        activeDocument = index;
        showActiveDocument();
        setStatus ("Switched to " + (doc().file != File() ? doc().file.getFileName()
                                                       : String ("Untitled")),
                   StatusBanner::Tone::info);
    }

    void AudioEditorComponent::showActiveDocument()
    {
        auto& d = doc();
        resetPlaybackUi();
        wave.setSample (d.displayBuffer);
        wave.setCaptionSampleRate (d.sampleRate);
        wave.setCursor01 (d.cursor01);
        if (d.hasSelection)
            wave.setSelection (d.selectionA, d.selectionB);
        else
            wave.clearSelection();
        refreshInfo();
        refreshWindowTitle();
        updateActionState();
        repaint();
        if (spectralBtn.getToggleState())
            requestSpectrogramRender();
    }

    void AudioEditorComponent::refreshTabs()
    {
        const ScopedValueSetter<bool> rebuilding (rebuildingTabs, true);
        tabs.clearTabs();
        for (const auto& d : documents)
        {
            auto name = d->file != File() ? d->file.getFileName() : String ("Untitled");
            if (d->dirty)
                name += juce::String::fromUTF8 ("  •");
            tabs.addTab (name, c::surface2, -1);
        }
        tabs.setCurrentTabIndex (activeDocument, false);
    }

    void AudioEditorComponent::closeActiveDocument()
    {
        const int index = activeDocument;
        auto* target = documents[(size_t) index].get();
        const auto identity = target->identity;
        if (! target->dirty)
        {
            closeDocumentNow (index);
            return;
        }

        auto* alert = new AlertWindow ("Unsaved changes",
                                       "Save your edits to "
                                           + (target->file != File() ? target->file.getFileName()
                                                                    : String ("this file"))
                                           + " before closing its tab?",
                                       MessageBoxIconType::QuestionIcon);
        alert->addButton ("Save", 1);
        alert->addButton ("Don't Save", 2);
        alert->addButton ("Cancel", 0);
        applyAlertActionRole (*alert, "Save", ActionRole::primary);
        applyAlertActionRole (*alert, "Don't Save", ActionRole::danger);
        applyAlertActionRole (*alert, "Cancel", ActionRole::quiet);
        alert->enterModalState (true,
            ModalCallbackFunction::create (
                [safe = Component::SafePointer<AudioEditorComponent> (this), target, identity] (int result)
                {
                    if (safe == nullptr || result == 0)
                        return;
                    const int currentIndex = safe->findDocument (target, identity);
                    if (currentIndex < 0)
                        return;
                    if (result == 1 && ! audio_document::canOverwrite (target->encoding, target->file))
                    {
                        safe->selectDocument (currentIndex);
                        safe->saveAsInteractive ([safe, target, identity]
                        {
                            if (safe == nullptr) return;
                            const int savedIndex = safe->findDocument (target, identity);
                            if (savedIndex >= 0 && ! target->dirty) safe->closeDocumentNow (savedIndex);
                        });
                        return;
                    }
                    if (result == 1 && ! safe->saveDocument (currentIndex))
                    {
                        safe->selectDocument (currentIndex);
                        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                            "Save failed", "The tab was kept open because its file could not be written.");
                        return;
                    }
                    safe->closeDocumentNow (currentIndex);
                }),
            true);
    }

    void AudioEditorComponent::closeDocumentNow (int index)
    {
        if (! isPositiveAndBelow (index, (int) documents.size()))
            return;

        const auto closedName = documents[(size_t) index]->file != File()
            ? documents[(size_t) index]->file.getFileName() : String ("Untitled");
        resetPlaybackUi();
        documents.erase (documents.begin() + index);
        if (documents.empty())
            documents.push_back (std::make_unique<DocumentState>());
        activeDocument = jlimit (0, (int) documents.size() - 1, index);
        refreshTabs();
        showActiveDocument();
        setStatus ("Closed " + closedName + ".", StatusBanner::Tone::info);
    }

    // ── Playback ─────────────────────────────────────────────────────────────
    void AudioEditorComponent::togglePlay()
    {
        auto& d = doc();
        if (player.isPlaying())
        {
            player.stop();
            playBtn.setButtonText ("Play");
            playBtn.setToggleState (false, dontSendNotification);
            return;
        }
        if (d.buffer.getNumSamples() == 0)
            return;

        // Selection plays (looped when Loop is lit); otherwise from the cursor.
        auto snapshot = d.displayBuffer;
        if (wave.hasSelection())
            player.play (snapshot, d.sampleRate, wave.getSelStart01(), wave.getSelEnd01(),
                         loopBtn.getToggleState());
        else
            player.play (snapshot, d.sampleRate, d.cursor01);
        playBtn.setButtonText (player.isPlaying() ? "Stop" : "Play");
        playBtn.setToggleState (player.isPlaying(), dontSendNotification);
    }

    void AudioEditorComponent::timerCallback()
    {
        // Linux: keep the playback thread realtime (core/LinuxRealtime.h).
        audioThreadKeeper.tick();
        player.collectGarbage();
        wave.setPlayhead01 (player.playhead01());
        if (! player.isPlaying() && playBtn.getButtonText() == "Stop")
        {
            playBtn.setButtonText ("Play");   // reached the end on its own
            playBtn.setToggleState (false, dontSendNotification);
        }
    }

    bool AudioEditorComponent::keyPressed (const KeyPress& k)
    {
        if (k == KeyPress::spaceKey) { togglePlay(); return true; }
        if (k == KeyPress ('z', ModifierKeys::commandModifier, 0)) { doUndo(); return true; }
        if (k == KeyPress ('z', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0))
            { doRedo(); return true; }
        if (k == KeyPress ('s', ModifierKeys::commandModifier, 0))
        {
            if (saveBtn.isEnabled())
                save();
            return true;
        }
        if (k == KeyPress ('v', ModifierKeys::commandModifier, 0))
        {
            const auto copied = readAudioClipboard (formats);
            if (copied.buffer != nullptr) pasteAudio (*copied.buffer, copied.sampleRate);
            else setStatus ("The audio clipboard is empty.", StatusBanner::Tone::warning);
            return true;
        }
        if (k == KeyPress ('w', ModifierKeys::commandModifier, 0)) { closeActiveDocument(); return true; }
        return false;
    }

    // ── Editing core ─────────────────────────────────────────────────────────
    bool AudioEditorComponent::selRange (int& a, int& len) const
    {
        const auto& d = doc();
        if (! wave.hasSelection() || d.buffer.getNumSamples() == 0)
            return false;
        const int n = d.buffer.getNumSamples();
        a   = (int) (wave.getSelStart01() * n);
        len = juce::jlimit (0, n - a, (int) (wave.getSelEnd01() * n) - a);
        return len > 0;
    }

    AudioEditorComponent::EditOp AudioEditorComponent::selectionAware (EditOp fn)
    {
        int a = 0, len = 0;
        if (! selRange (a, len))
            return wave.hasSelection() ? EditOp ([] (auto, double) { return AudioBuffer<float>(); }) : fn;
        return [fn, a, len] (AudioBuffer<float> b, double rate)
        {
            auto part = fn (audioedit::extract (b, a, len), rate);
            if (part.getNumChannels() != b.getNumChannels() || part.getNumSamples() != len)
                return AudioBuffer<float>();
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                b.copyFrom (ch, a, part, juce::jmin (ch, part.getNumChannels() - 1), 0,
                            juce::jmin (len, part.getNumSamples()));
            return b;
        };
    }

    bool AudioEditorComponent::applyOp (const String& name, EditOp op, bool heavy)
    {
        auto* target = &doc();
        const auto identity = target->identity;
        const auto revision = target->history.revision();
        const auto rate = target->sampleRate;
        const auto safe = Component::SafePointer<AudioEditorComponent> (this);
        player.stop();
        AudioBuffer<float> result;
        String error;
        // Preserve the current document and its history until processing has
        // succeeded. A modal task can dispatch a tab switch/close in the meantime.
        if (heavy)
        {
            struct Task : ThreadWithProgressWindow
            {
                Task (AudioBuffer<float> in, double r, EditOp o)
                    : ThreadWithProgressWindow ("Processing audio...", true, false),
                      input (std::move (in)), rate (r), op (std::move (o)) {}
                void run() override
                {
                    setProgress (-1.0);
                    try { result = op (std::move (input), rate); }
                    catch (const std::exception&) { error = "Processing failed; the original audio was kept."; }
                }
                AudioBuffer<float> input, result;
                double rate;
                EditOp op;
                String error;
            };
            Task task (AudioBuffer<float> (target->buffer), rate, std::move (op));
            task.runThread();
            result = std::move (task.result);
            error = task.error;
        }
        else
        {
            try { result = op (AudioBuffer<float> (target->buffer), rate); }
            catch (const std::exception&) { error = "Processing failed; the original audio was kept."; }
        }
        if (safe == nullptr) return false;
        if (findDocument (target, identity) < 0 || &doc() != target || target->history.revision() != revision)
        {
            setStatus ("The document changed during processing; no edit was applied.", StatusBanner::Tone::warning);
            return false;
        }
        bool valid = result.getNumChannels() > 0;
        for (int ch = 0; ch < result.getNumChannels() && valid; ++ch)
            for (int i = 0; i < result.getNumSamples(); ++i)
                if (! std::isfinite (result.getSample (ch, i))) { valid = false; break; }
        if (error.isNotEmpty() || ! valid)
        {
            setStatus (error.isNotEmpty() ? error : "Processing produced invalid audio; nothing was changed.", StatusBanner::Tone::error);
            return false;
        }
        target->history.push (target->buffer);
        target->buffer = std::move (result);
        afterBufferChange();
        setStatus (name + " applied.", StatusBanner::Tone::success);
        return true;
    }

    void AudioEditorComponent::afterBufferChange()
    {
        auto& d = doc();
        d.displayBuffer = std::make_shared<const AudioBuffer<float>> (d.buffer);
        wave.setSample (d.displayBuffer);
        wave.clearSelection();
        setDirty (! d.history.isAtSavedState());
        refreshInfo();
        updateActionState();
        if (spectralBtn.getToggleState())
            requestSpectrogramRender();
    }

    void AudioEditorComponent::doUndo()
    {
        auto& d = doc();
        player.stop();
        if (d.history.undo (d.buffer)) { afterBufferChange(); setStatus ("Undo.", StatusBanner::Tone::info); }
        updateActionState();
    }

    void AudioEditorComponent::doRedo()
    {
        auto& d = doc();
        player.stop();
        if (d.history.redo (d.buffer)) { afterBufferChange(); setStatus ("Redo.", StatusBanner::Tone::info); }
        updateActionState();
    }

    bool AudioEditorComponent::pasteAudio (const AudioBuffer<float>& audio, double fromRate)
    {
        auto& d = doc();
        if (! audio_paste::valid (d.buffer, audio, fromRate, d.sampleRate))
        {
            setStatus ("Clipboard audio has an invalid rate or exceeds the safe paste size.", StatusBanner::Tone::warning);
            return false;
        }
        int first = 0, length = 0;
        const int at = selRange (first, length) ? first : jlimit (0, d.buffer.getNumSamples(),
            (int) std::llround (d.cursor01 * d.buffer.getNumSamples()));
        const auto clipboard = std::make_shared<const AudioBuffer<float>> (audio);
        const int inserted = (int) std::ceil (audio.getNumSamples() / (fromRate / d.sampleRate));
        // Small pastes are immediate; large conversions run behind the progress
        // window. Both use the exact same validated conversion/insert operation.
        const bool heavy = (double) audio.getNumSamples() * audio.getNumChannels() > 262144.0;
        if (! applyOp ("Paste", [at, clipboard, fromRate] (AudioBuffer<float> b, double toRate)
            { return audio_paste::insert (b, *clipboard, at, fromRate, toRate); }, heavy))
            return false;
        doc().cursor01 = (double) (at + inserted) / doc().buffer.getNumSamples();
        wave.setCursor01 (doc().cursor01);
        return true;
    }

    // ── Menus ────────────────────────────────────────────────────────────────
    void AudioEditorComponent::showEditMenu()
    {
        int selA = 0, selLen = 0;
        const bool sel = selRange (selA, selLen);
        const String suffix = sel ? " (selection)" : "";

        PopupMenu m;
        m.addItem (1,  "Reverse" + suffix);
        m.addItem (2,  "Normalize (peak -0.3 dB)" + suffix);
        m.addItem (3,  "Gain +3 dB" + suffix);
        m.addItem (4,  "Gain -3 dB" + suffix);
        m.addItem (5,  "Remove DC offset");
        m.addItem (6,  "Invert phase" + suffix);
        m.addItem (7,  "Silence selection", sel);
        m.addSeparator();
        m.addItem (8,  "Delete selection", sel);
        m.addItem (9,  "Trim to selection", sel);
        m.addSeparator();
        // Cut / Copy / Paste go through a WAV in the temp folder, so the
        // clipboard is shared with the DAW's clip editor - they are separate
        // processes, and an in-memory clipboard could never cross that line.
        m.addItem (13, "Cut selection", sel);
        m.addItem (14, "Copy selection", sel);
        m.addItem (15, "Paste at cursor", audioClipboardFile().existsAsFile());
        m.addItem (10, "Trim silence (-60 dB)");
        m.addSeparator();
        m.addItem (11, "De-click");
        m.addItem (12, "De-clip (rebuild peaks)");
        m.addSeparator();
        PopupMenu pitch, preservePitch, naturalPitch;
        const int semitones[] = { -12, -7, -5, -2, -1, 1, 2, 5, 7, 12 };
        for (int s : semitones)
        {
            const auto label = String (s > 0 ? "+" : "") + String (s) + " semitones";
            preservePitch.addItem (1000 + s + 24, label);
            naturalPitch.addItem  (1100 + s + 24, label);
        }
        pitch.addSubMenu ("Preserve formants (vocal)", preservePitch);
        pitch.addSubMenu ("Natural formants (creative)", naturalPitch);
        m.addSubMenu ("Pitch shift", pitch);

        PopupMenu stretch;
        const int pct[] = { 50, 75, 90, 110, 125, 150, 200 };
        const juce::String modeLabels[] = { juce::String::fromUTF8 ("Poly — balanced/full mix"), juce::String::fromUTF8 ("Beats — drums/transients"),
                                     juce::String::fromUTF8 ("Texture — pads/ambience"), juce::String::fromUTF8 ("Tape — varispeed") };
        for (int mode = 0; mode < 4; ++mode)
        {
            PopupMenu choices;
            for (int i = 0; i < 7; ++i)
                choices.addItem (2000 + mode * 10 + i, String (pct[i]) + "%");
            stretch.addSubMenu (modeLabels[mode], choices);
        }
        m.addSubMenu ("Time stretch", stretch);

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&editBtn),
            [this] (int r)
            {
                if (r == 0) return;
                if      (r == 1) applyOp ("Reverse",   selectionAware ([] (auto b, double) { audioedit::reverse (b);        return b; }));
                else if (r == 2) applyOp ("Normalize", selectionAware ([] (auto b, double) { audioedit::normalize (b);      return b; }));
                else if (r == 3) applyOp ("Gain",      selectionAware ([] (auto b, double) { b.applyGain (Decibels::decibelsToGain (3.0f));  return b; }));
                else if (r == 4) applyOp ("Gain",      selectionAware ([] (auto b, double) { b.applyGain (Decibels::decibelsToGain (-3.0f)); return b; }));
                else if (r == 5) applyOp ("DC offset", [] (auto b, double) { audioedit::removeDcOffset (b); return b; });
                else if (r == 6) applyOp ("Invert",    selectionAware ([] (auto b, double) { audioedit::invertPhase (b);    return b; }));
                else if (r == 7) applyOp ("Silence",   selectionAware ([] (auto b, double) { audioedit::silence (b, 0, b.getNumSamples()); return b; }));
                else if (r == 13 || r == 14)
                {
                    int a = 0, len = 0;
                    if (! selRange (a, len)) return;
                    auto& d = doc();
                    if (! writeAudioClipboard (audioedit::extract (d.buffer, a, len), d.sampleRate))
                    {
                        setStatus ("Could not write the audio clipboard.", StatusBanner::Tone::error);
                        return;
                    }
                    setStatus (String (r == 13 ? "Cut " : "Copied ")
                               + String (len / jmax (1.0, d.sampleRate), 2) + " s.",
                               StatusBanner::Tone::success);
                    if (r == 13)
                        applyOp ("Cut", [a, len] (AudioBuffer<float> b, double)
                                        { return audioedit::removeRange (b, a, len); });
                }
                else if (r == 15)
                {
                    auto clip = readAudioClipboard (formats);
                    if (clip.buffer == nullptr || clip.buffer->getNumSamples() <= 0)
                    {
                        setStatus ("The audio clipboard is empty.", StatusBanner::Tone::warning);
                        return;
                    }
                    pasteAudio (*clip.buffer, clip.sampleRate);
                }
                else if (r == 8 || r == 9)
                {
                    int a = 0, len = 0;
                    if (! selRange (a, len)) return;
                    const bool keep = r == 9;   // trim keeps the selection
                    applyOp (keep ? "Trim" : "Delete", [a, len, keep] (AudioBuffer<float> b, double)
                    {
                        // Delete now goes through the shared removeRange, so
                        // there is one gap-closing implementation rather than
                        // this one and the tested one drifting apart.
                        return keep ? audioedit::extract (b, a, len)
                                    : audioedit::removeRange (b, a, len);
                    });
                }
                else if (r == 10) applyOp ("Trim silence", [] (auto b, double) { return audioedit::trimSilence (b, -60.0f); });
                else if (r == 11) applyOp ("De-click", [] (auto b, double) { audioedit::deClick (b, 5.0f); return b; }, true);
                else if (r == 12) applyOp ("De-clip",  [] (auto b, double) { audioedit::deClip (b);        return b; }, true);
                else if ((r >= 1000 && r < 1050) || (r >= 1100 && r < 1150))
                {
                    const bool preserve = r < 1100;
                    const int semis = r - (preserve ? 1000 : 1100) - 24;
                    applyOp (preserve ? "Pitch shift (formants preserved)" : "Pitch shift",
                             [semis, preserve] (auto b, double rate)
                             { return dsp::renderPitchShift (b, rate, semis, preserve); }, true);
                }
                else if (r >= 2000 && r < 2040)
                {
                    const int modeIndex = (r - 2000) / 10;
                    const int choice = (r - 2000) % 10;
                    const int percentages[] = { 50, 75, 90, 110, 125, 150, 200 };
                    if (! juce::isPositiveAndBelow (choice, 7)) return;
                    const double factor = (double) percentages[choice] / 100.0;
                    const auto mode = dsp::stretchModeFromIndex (modeIndex);
                    applyOp (String (dsp::stretchModeName (mode)) + " stretch",
                             [factor, mode] (auto b, double rate)
                             { return dsp::renderStretch (b, rate, factor, 0.0, mode); }, true);
                }
            });
    }

    void AudioEditorComponent::showNoiseMenu()
    {
        int selA = 0, selLen = 0;
        const bool sel = selRange (selA, selLen);

        PopupMenu m;
        m.addSectionHeader ("Learn automatically (quietest stretch)");
        m.addItem (1, "Gentle"); m.addItem (2, "Medium"); m.addItem (3, "Strong");
        m.addSeparator();
        m.addSectionHeader ("Learn noise from selection, clean whole file");
        m.addItem (4, "Gentle", sel); m.addItem (5, "Medium", sel); m.addItem (6, "Strong", sel);
        m.addSeparator();
        m.addSectionHeader ("Clean the selection only (auto-learned)");
        m.addItem (7, "Gentle", sel); m.addItem (8, "Medium", sel); m.addItem (9, "Strong", sel);
        m.addSeparator();
        m.addItem (10, "Preview result (auto, Medium)");
        m.addItem (11, "Preview result (from selection, Medium)", sel);

        const int n = doc().buffer.getNumSamples();
        const double sA = n > 0 ? (double) selA / n : 0.0;
        const double sB = n > 0 ? (double) (selA + selLen) / n : 0.0;

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (&noiseBtn),
            [this, sA, sB] (int r)
            {
                if (r < 1 || r > 11) return;
                const bool preview = r >= 10;
                const int   mode = preview ? (r == 11 ? 1 : 0) : (r - 1) / 3;
                const int   step = preview ? 1 : (r - 1) % 3;
                const float amt  = step == 0 ? 0.8f : step == 1 ? 1.3f : 2.0f;

                audioedit::NoiseReductionOperation fn { mode, amt, sA, sB };
                if (const auto error = fn.error (doc().buffer.getNumSamples(), doc().sampleRate);
                    error.isNotEmpty())
                {
                    setStatus (error, StatusBanner::Tone::warning);
                    return;
                }

                if (preview) previewProcessed (fn);
                else         applyOp ("Noise reduction", fn, true);
            });
    }

    void AudioEditorComponent::showBatchProcessing()
    {
        std::vector<File> openFiles;
        openFiles.reserve (documents.size());
        for (const auto& document : documents)
            if (document->file.existsAsFile())
                openFiles.push_back (document->file);

        auto panel = std::make_unique<BatchProcessingPanel> (
            formats.getWildcardForAllFormats(), std::move (openFiles));
        auto* panelPtr = panel.get();
        panelPtr->onClose = [safe = Component::SafePointer<BatchProcessingPanel> (panelPtr)]
        {
            if (safe != nullptr)
                if (auto* dialog = safe->findParentComponentOfClass<DialogWindow>())
                    dialog->exitModalState (0);
        };

        DialogWindow::LaunchOptions options;
        options.dialogTitle = "Batch Processing";
        options.dialogBackgroundColour = c::bg;
        options.content.setOwned (panel.release());
        options.componentToCentreAround = this;
        options.escapeKeyTriggersCloseButton = true;
        options.useNativeTitleBar = true;
        options.resizable = true;
        options.useBottomRightCornerResizer = false;
        options.launchAsync();
    }

    void AudioEditorComponent::setSpectralView (bool enabled)
    {
        ++spectrogramGeneration;
        spectralBtn.setToggleState (enabled, dontSendNotification);
        wave.setDisplayMode (enabled ? WaveEditor::DisplayMode::spectrogram
                                     : WaveEditor::DisplayMode::waveform);
        if (enabled)
        {
            requestSpectrogramRender();
            setStatus ("Spectral view enabled. Audio and edits remain unchanged.",
                       StatusBanner::Tone::info);
        }
        else
        {
            wave.setSpectrogramLoading (false);
            setStatus ("Waveform view enabled.", StatusBanner::Tone::info);
        }
    }

    void AudioEditorComponent::requestSpectrogramRender()
    {
        if (! spectralBtn.getToggleState() || doc().displayBuffer == nullptr
            || doc().displayBuffer->getNumSamples() <= 0)
            return;

        const int generation = ++spectrogramGeneration;
        const auto source = doc().displayBuffer;
        const double sampleRate = doc().sampleRate;
        const double viewStart = wave.getViewStart01();
        const double viewEnd = wave.getViewEnd01();
        const int width = juce::jlimit (128, 2048, wave.getWidth());
        const int height = juce::jlimit (96, 768, wave.getHeight());
        const auto low = c::bg;
        const auto mid = c::accent;
        const auto high = c::accent2;
        const auto safe = Component::SafePointer<AudioEditorComponent> (this);
        wave.setSpectrogramLoading (true);

        spectrogramPool.addJob ([this, safe, source, sampleRate, width, height,
                                 viewStart, viewEnd, generation, low, mid, high]
        {
            auto rendered = renderOfflineSpectrogram (
                *source, sampleRate, width, height, viewStart, viewEnd,
                [this, generation]
                {
                    return spectrogramGeneration.load() != generation;
                });
            if (! rendered.isValid() || rendered.cancelled
                || spectrogramGeneration.load() != generation)
                return;

            Image image (Image::RGB, rendered.width, rendered.height, true);
            for (int y = 0; y < rendered.height; ++y)
                for (int x = 0; x < rendered.width; ++x)
                {
                    const float level = rendered.levelAt (x, y);
                    auto colour = low.interpolatedWith (mid, std::pow (level, 1.15f) * 0.78f);
                    colour = colour.interpolatedWith (high, level * level * 0.62f);
                    image.setPixelAt (x, y, colour);
                }

            MessageManager::callAsync ([safe, generation, completedImage = std::move (image),
                                        viewStart, viewEnd]() mutable
            {
                if (safe != nullptr)
                    safe->acceptSpectrogramRender (
                        generation, std::move (completedImage), viewStart, viewEnd);
            });
        });
    }

    void AudioEditorComponent::acceptSpectrogramRender (
        int generation, Image image, double viewStart, double viewEnd)
    {
        if (generation != spectrogramGeneration.load()
            || ! spectralBtn.getToggleState())
            return;
        wave.setSpectrogramImage (std::move (image), viewStart, viewEnd);
    }

    void AudioEditorComponent::previewProcessed (EditOp op)
    {
        auto& d = doc();
        if (d.buffer.getNumSamples() == 0)
            return;
        const auto safe = Component::SafePointer<AudioEditorComponent> (this);
        const auto* target = &d;
        const auto identity = target->identity;
        const auto revision = d.history.revision();
        const double rate = d.sampleRate;
        const double first = wave.hasSelection() ? wave.getSelStart01() : 0.0;
        const double end = wave.hasSelection() ? wave.getSelEnd01() : 1.0;
        const bool loop = wave.hasSelection() && loopBtn.getToggleState();
        player.stop();
        struct Task : ThreadWithProgressWindow
        {
            Task (AudioBuffer<float> in, double r, EditOp o)
                : ThreadWithProgressWindow ("Rendering preview...", true, false),
                  input (std::move (in)), rate (r), op (std::move (o)) {}
            void run() override
            {
                setProgress (-1.0);
                try { result = op (std::move (input), rate); }
                catch (const std::exception&) { failed = true; }
            }
            AudioBuffer<float> input, result;
            double rate;
            EditOp op;
            bool failed = false;
        };
        Task task (AudioBuffer<float> (d.buffer), d.sampleRate, std::move (op));
        task.runThread();
        if (safe == nullptr) return;
        if (findDocument (target, identity) < 0 || &doc() != target || target->history.revision() != revision
            || task.failed || task.result.getNumSamples() <= 0 || task.result.getNumChannels() <= 0)
        {
            setStatus ("Preview failed or the document changed; no audio was edited.", StatusBanner::Tone::warning);
            return;
        }
        if (! player.play (std::make_shared<const AudioBuffer<float>> (std::move (task.result)),
                          rate, first, end, loop))
        {
            setStatus ("The selected preview range is empty or unavailable.", StatusBanner::Tone::warning);
            return;
        }
        playBtn.setButtonText ("Stop");
        playBtn.setToggleState (true, dontSendNotification);
        setStatus ("Previewing processed audio (not applied).", StatusBanner::Tone::busy);
    }

    // ── Open / save ──────────────────────────────────────────────────────────
    void AudioEditorComponent::requestOpen (const File& file)
    {
        if (const int existing = findOpenFile (file); existing >= 0)
        {
            selectDocument (existing);
            setStatus (file.getFileName() + " is already open.", StatusBanner::Tone::info);
            return;
        }
        openFile (file);
    }

    void AudioEditorComponent::openFile (const File& file)
    {
        auto loaded = loadAudioFile (formats, file);
        if (loaded.buffer == nullptr || loaded.buffer->getNumSamples() == 0)
        {
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Open failed", "Couldn't read " + file.getFullPathName());
            return;
        }

        const bool replacePlaceholder = documents.size() == 1 && isPlaceholder (doc());
        if (! replacePlaceholder)
        {
            documents.push_back (std::make_unique<DocumentState>());
            activeDocument = (int) documents.size() - 1;
        }

        auto& d = doc();
        d.buffer = *loaded.buffer;
        d.sampleRate = loaded.sampleRate;
        d.file = file;
        std::unique_ptr<AudioFormatReader> encodingReader (formats.createReaderFor (file));
        d.encoding = encodingReader != nullptr ? audio_document::readEncoding (*encodingReader)
                                                : audio_document::Encoding();
        d.dirty = false;
        d.history.clear();
        d.cursor01 = 0.0;
        d.selectionA = d.selectionB = 0.0;
        d.hasSelection = false;
        d.displayBuffer = std::make_shared<const AudioBuffer<float>> (d.buffer);

        refreshTabs();
        showActiveDocument();
        setStatus ("Opened " + file.getFileName(), StatusBanner::Tone::success);
    }

    void AudioEditorComponent::openInteractive()
    {
        chooser = std::make_unique<FileChooser> ("Open audio file",
            File::getSpecialLocation (File::userMusicDirectory),
            formats.getWildcardForAllFormats());
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles
                                  | FileBrowserComponent::canSelectMultipleItems,
            [this] (const FileChooser& fc)
            {
                for (const auto& file : fc.getResults())
                    if (file.existsAsFile())
                        requestOpen (file);
            });
    }

    bool AudioEditorComponent::saveTo (const DocumentState& d, const File& file,
                                       const audio_document::Encoding& encoding)
    {
        return audio_document::write (d.buffer, d.sampleRate, file, encoding);
    }

    bool AudioEditorComponent::saveDocument (int index)
    {
        if (! isPositiveAndBelow (index, (int) documents.size()))
            return false;
        auto& d = *documents[(size_t) index];
        if (d.file == File())
            return false;
        if (! saveTo (d, d.file, d.encoding))
            return false;
        d.history.markSaved();
        d.dirty = false;
        refreshTabs();
        if (index == activeDocument)
        {
            refreshWindowTitle();
            updateActionState();
            setStatus ("Saved " + d.file.getFileName(), StatusBanner::Tone::success);
        }
        return true;
    }

    void AudioEditorComponent::save()
    {
        auto& d = doc();
        if (d.buffer.getNumSamples() <= 0)
            return;
        if (d.file == File() || ! audio_document::canOverwrite (d.encoding, d.file))
        {
            saveAsInteractive();
            return;
        }
        if (! saveDocument (activeDocument))
            AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                "Save failed", "Couldn't write " + d.file.getFullPathName());
    }

    void AudioEditorComponent::saveAsInteractive (std::function<void()> onSaved)
    {
        auto* target = &doc();
        const auto identity = target->identity;
        if (target->file != File() && ! audio_document::canOverwrite (target->encoding, target->file))
            setStatus ("This source encoding requires Save As. Choose WAV, AIFF or FLAC; the original stays unchanged.",
                       StatusBanner::Tone::warning);
        const auto suggestion = target->file != File()
            ? audio_document::canOverwrite (target->encoding, target->file)
                ? target->file : target->file.withFileExtension ("wav")
            : File::getSpecialLocation (File::userMusicDirectory).getChildFile ("Untitled.wav");
        chooser = std::make_unique<FileChooser> ("Save audio as",
            suggestion,
            "*.wav;*.aif;*.aiff;*.flac");
        chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles,
            [safe = Component::SafePointer<AudioEditorComponent> (this), target, identity, onSaved] (const FileChooser& fc)
            {
                if (safe == nullptr)
                    return;
                const int index = safe->findDocument (target, identity);
                if (index < 0)
                    return;
                const auto file = save_target::audio (fc.getResult());
                if (file == File())
                    return;
                const int alreadyOpen = safe->findOpenFile (file);
                if (alreadyOpen >= 0 && alreadyOpen != index)
                {
                    AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                        "File already open",
                        "Choose another name or close the existing " + file.getFileName() + " tab first.");
                    return;
                }
                confirmFileOverwrite (file, [safe, target, identity, file, onSaved]
                {
                    if (safe == nullptr) return;
                    const int targetIndex = safe->findDocument (target, identity);
                    if (targetIndex < 0) return;
                    const int openIndex = safe->findOpenFile (file);
                    if (openIndex >= 0 && openIndex != targetIndex) return;
                    const auto encoding = audio_document::saveAsEncoding (target->encoding, file);
                    if (safe->saveTo (*target, file, encoding))
                    {
                        target->file = file;
                        target->encoding = encoding;
                        target->history.markSaved();
                        target->dirty = false;
                        safe->refreshTabs();
                        if (targetIndex == safe->activeDocument)
                        {
                            safe->refreshInfo();
                            safe->refreshWindowTitle();
                            safe->updateActionState();
                            safe->setStatus ("Saved " + file.getFileName(), StatusBanner::Tone::success);
                        }
                        if (onSaved) onSaved();
                    }
                    else
                        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                            "Save failed", "Couldn't write " + file.getFullPathName());
                });
            });
    }

    // ── Dirty / quit ─────────────────────────────────────────────────────────
    void AudioEditorComponent::setDirty (bool d)
    {
        doc().dirty = d;
        refreshTabs();
        refreshWindowTitle();
    }

    bool AudioEditorComponent::hasUnsavedChanges() const
    {
        for (const auto& d : documents)
            if (d->dirty)
                return true;
        return false;
    }

    void AudioEditorComponent::refreshWindowTitle()
    {
        if (auto* w = dynamic_cast<DocumentWindow*> (getTopLevelComponent()))
        {
            const auto& d = doc();
            const auto name = d.file != File() ? d.file.getFileName() : String ("Untitled");
            const auto count = documents.size() > 1
                ? " (" + String ((int) documents.size()) + " files)" : String();
            w->setName (name + (d.dirty ? " *" : "") + count + " - Dish Soap Audio");
        }
    }

    void AudioEditorComponent::confirmQuit (std::function<void()> quitNow)
    {
        int dirtyCount = 0;
        StringArray dirtyNames;
        for (const auto& d : documents)
            if (d->dirty)
            {
                ++dirtyCount;
                dirtyNames.add (d->file != File() ? d->file.getFileName() : String ("Untitled"));
            }
        if (dirtyCount == 0)
        {
            quitNow();
            return;
        }

        auto* w = new AlertWindow ("Unsaved changes",
                                   "Save edits in " + String (dirtyCount) + " open "
                                       + (dirtyCount == 1 ? "file" : "files") + " before quitting?\n\n"
                                       + dirtyNames.joinIntoString (", "),
                                   MessageBoxIconType::QuestionIcon);
        w->addButton ("Save All", 1);
        w->addButton ("Don't Save", 2);
        w->addButton ("Cancel", 0);
        applyAlertActionRole (*w, "Save All", ActionRole::primary);
        applyAlertActionRole (*w, "Don't Save", ActionRole::danger);
        applyAlertActionRole (*w, "Cancel", ActionRole::quiet);
        w->enterModalState (true,
            ModalCallbackFunction::create (
                [safe = Component::SafePointer<AudioEditorComponent> (this), quitNow] (int r)
                {
                    if (safe == nullptr) return;
                    if (r == 1)
                    {
                        safe->saveAllAndQuit (quitNow);
                    }
                    else if (r == 2) quitNow();
                }),
            true);
    }

    void AudioEditorComponent::saveAllAndQuit (std::function<void()> quitNow)
    {
        for (int i = 0; i < (int) documents.size(); ++i)
        {
            auto& document = *documents[(size_t) i];
            if (! document.dirty) continue;
            if (! audio_document::canOverwrite (document.encoding, document.file))
            {
                selectDocument (i);
                saveAsInteractive ([safe = Component::SafePointer<AudioEditorComponent> (this), quitNow]
                {
                    if (safe != nullptr) safe->saveAllAndQuit (quitNow);
                });
                return; // cancellation leaves this and every remaining tab open
            }
            if (! saveDocument (i))
            {
                selectDocument (i);
                AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon,
                    "Save failed", "Quit was cancelled because " + document.file.getFileName()
                        + " could not be written.");
                return;
            }
        }
        if (quitNow) quitNow();
    }

    // ── Chrome ───────────────────────────────────────────────────────────────
    void AudioEditorComponent::refreshInfo()
    {
        const auto& d = doc();
        if (d.buffer.getNumSamples() == 0)
        {
            info.setText ("No audio loaded", dontSendNotification);
            return;
        }
        const double secs = d.buffer.getNumSamples() / d.sampleRate;
        info.setText (d.file.getFileName()
                          + "   " + String (secs, 2) + "s"
                          + "   " + String (d.sampleRate / 1000.0, 1) + "kHz"
                          + "   " + String (d.buffer.getNumChannels()) + "ch",
                      dontSendNotification);
    }

    void AudioEditorComponent::updateActionState()
    {
        const auto& d = doc();
        const bool hasAudio = d.buffer.getNumSamples() > 0;
        closeBtn.setEnabled (hasAudio || documents.size() > 1);
        saveBtn.setEnabled (hasAudio);
        saveAsBtn.setEnabled (hasAudio);
        playBtn.setEnabled (hasAudio);
        loopBtn.setEnabled (hasAudio);
        spectralBtn.setEnabled (hasAudio);
        editBtn.setEnabled (hasAudio);
        noiseBtn.setEnabled (hasAudio);
        batchBtn.setEnabled (true);
        undoBtn.setEnabled (d.history.canUndo());
        redoBtn.setEnabled (d.history.canRedo());
    }

    int AudioEditorComponent::toolbarHeight() const noexcept
    {
        return getWidth() >= 980 ? 60 : 100;
    }

    void AudioEditorComponent::setStatus (const String& text, StatusBanner::Tone tone)
    {
        status.setStatus (text, tone);
    }

    void AudioEditorComponent::paint (Graphics& g)
    {
        const int headerH = toolbarHeight();
        theme::chrome::studioBed (g, getLocalBounds().toFloat());
        theme::chrome::bar (g, getLocalBounds().removeFromTop (headerH).toFloat(), c::surface2);
        theme::chrome::bar (g, getLocalBounds().removeFromBottom (24).toFloat(), c::surface2);

        auto bay = [&g] (const char* caption, const Component& first, const Component& last)
        {
            auto bounds = first.getBounds().getUnion (last.getBounds());
            auto b = bounds.toFloat().expanded (5.0f, 4.0f).withTop ((float) bounds.getY() - 18.0f);
            g.setColour (c::bg.withAlpha (0.32f));
            g.fillRoundedRectangle (b, theme::radius::md);
            g.setColour (c::lineSoft);
            g.drawRoundedRectangle (b, theme::radius::md, 1.0f);
            g.setColour (c::dim);
            g.setFont (theme::type::meta());
            g.drawText (caption, bounds.getX(), bounds.getY() - 16,
                        bounds.getWidth(), 12, Justification::centredLeft, false);
        };
        bay ("FILE", openBtn, saveAsBtn);
        bay ("PLAYBACK", playBtn, loopBtn);
        bay ("VIEW", spectralBtn, spectralBtn);
        bay ("PROCESS", editBtn, batchBtn);
        bay ("HISTORY", undoBtn, redoBtn);

        if (! info.getBounds().isEmpty())
        {
            auto b = info.getBounds().toFloat().expanded (5.0f, 4.0f).withTop ((float) info.getY() - 18.0f);
            g.setColour (c::bg.withAlpha (0.22f));
            g.fillRoundedRectangle (b, theme::radius::md);
            g.setColour (c::lineSoft);
            g.drawRoundedRectangle (b, theme::radius::md, 1.0f);
            g.setColour (c::dim);
            g.setFont (theme::type::meta());
            g.drawText ("CURRENT FILE", info.getX(), info.getY() - 16,
                        info.getWidth(), 12, Justification::centredLeft, false);
        }

        g.setGradientFill ({ c::accent2.withAlpha (0.52f), 0.0f, (float) headerH,
                             c::accent.withAlpha (0.16f), (float) getWidth(), (float) headerH, false });
        g.fillRect (0, headerH, getWidth(), 1);               // under the header
        g.setColour (c::line);
        g.fillRect (0, getHeight() - 24, getWidth(), 1);      // above the status bar
    }

    void AudioEditorComponent::paintOverChildren (Graphics& g)
    {
        if (! fileDragActive)
            return;

        auto target = wave.getBounds().toFloat().reduced (6.0f);
        g.setColour (c::accent.withAlpha (0.09f));
        g.fillRoundedRectangle (target, theme::radius::lg);
        g.setColour (c::accent.withAlpha (0.92f));
        g.drawRoundedRectangle (target, theme::radius::lg, 2.0f);

        auto badge = Rectangle<float> (0.0f, 0.0f, 224.0f, 42.0f)
                         .withCentre (target.getCentre());
        g.setColour (c::surface2.withAlpha (0.96f));
        g.fillRoundedRectangle (badge, theme::radius::md);
        g.setColour (c::accent);
        g.drawRoundedRectangle (badge, theme::radius::md, 1.5f);
        g.setFont (theme::type::heading());
        g.drawText ("DROP AUDIO TO OPEN", badge.toNearestInt(), Justification::centred, false);
    }

    void AudioEditorComponent::resized()
    {
        auto r = getLocalBounds();

        auto header = r.removeFromTop (toolbarHeight()).reduced (s::md, 6);
        auto place = [] (Rectangle<int>& row, Component& component, int width)
        {
            component.setBounds (row.removeFromLeft (width));
            row.removeFromLeft (s::xs);
        };

        if (getWidth() >= 980)
        {
            auto row = header.withTrimmedTop (17);
            place (row, openBtn, 64); place (row, closeBtn, 64);
            place (row, saveBtn, 64); place (row, saveAsBtn, 76);
            row.removeFromLeft (s::sm);
            place (row, playBtn, 64); place (row, loopBtn, 56);
            row.removeFromLeft (s::sm);
            place (row, spectralBtn, 68);
            row.removeFromLeft (s::sm);
            place (row, editBtn, 56); place (row, noiseBtn, 60); place (row, batchBtn, 62);
            row.removeFromLeft (s::sm);
            place (row, undoBtn, 56); place (row, redoBtn, 56);
            row.removeFromLeft (s::sm);
            info.setBounds (row);
        }
        else
        {
            auto firstRow = header.removeFromTop (42).withTrimmedTop (17);
            place (firstRow, openBtn, 60); place (firstRow, closeBtn, 60);
            place (firstRow, saveBtn, 60); place (firstRow, saveAsBtn, 72);
            firstRow.removeFromLeft (s::sm);
            place (firstRow, playBtn, 60); place (firstRow, loopBtn, 54);
            firstRow.removeFromLeft (s::sm);
            info.setBounds (firstRow);

            auto secondRow = header.withTrimmedTop (17);
            place (secondRow, spectralBtn, 68);
            secondRow.removeFromLeft (s::sm);
            place (secondRow, editBtn, 58); place (secondRow, noiseBtn, 62);
            place (secondRow, batchBtn, 64);
            secondRow.removeFromLeft (s::sm);
            place (secondRow, undoBtn, 58); place (secondRow, redoBtn, 58);
        }

        tabs.setBounds (r.removeFromTop (34));
        status.setBounds (r.removeFromBottom (24).reduced (s::md, 2));
        const auto previousWaveBounds = wave.getBounds();
        wave.setBounds (r.reduced (s::sm));
        if (spectralBtn.getToggleState() && wave.getBounds() != previousWaveBounds)
            requestSpectrogramRender();
    }

    void AudioEditorComponent::lookAndFeelChanged()
    {
        loopBtn.setColour (TextButton::buttonOnColourId, c::accent);
        loopBtn.setColour (TextButton::textColourOnId, c::accentInk);
        spectralBtn.setColour (TextButton::buttonOnColourId, c::accent);
        spectralBtn.setColour (TextButton::textColourOnId, c::accentInk);
        info.setColour (Label::textColourId, c::dim);
        info.setFont (theme::type::mono (11.0f));
        if (spectralBtn.getToggleState())
            requestSpectrogramRender();
        repaint();
    }

    // ── Drag and drop ────────────────────────────────────────────────────────
    bool AudioEditorComponent::isInterestedInFileDrag (const StringArray& files)
    {
        for (const auto& f : files)
            if (formats.findFormatForFileExtension (File (f).getFileExtension()) != nullptr)
                return true;
        return false;
    }

    void AudioEditorComponent::fileDragEnter (const StringArray&, int, int)
    {
        fileDragActive = true;
        repaint (wave.getBounds());
    }

    void AudioEditorComponent::fileDragExit (const StringArray&)
    {
        fileDragActive = false;
        repaint (wave.getBounds());
    }

    void AudioEditorComponent::filesDropped (const StringArray& files, int, int)
    {
        fileDragActive = false;
        repaint (wave.getBounds());
        for (const auto& f : files)
            if (File (f).existsAsFile()
                && formats.findFormatForFileExtension (File (f).getFileExtension()) != nullptr)
                requestOpen (File (f));
    }
}
