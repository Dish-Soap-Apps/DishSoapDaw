#pragma once

#include "WaveTable.h"
#include "core/PluginUI.h"
#include "core/ModMatrixUI.h"
#include <map>

namespace dishsoap
{
    // WaveTable editor. Centrepiece: the wavetable display — every frame of
    // the current table as stacked ghost outlines (the classic "3D" wavetable
    // look) with the frame each sounding voice is really reading drawn on top
    // (the voices publish it, LFO and modulation routes included) and the
    // Position dial's own frame in amber. Drag vertically on the display to
    // morph. Below it: table thumbnails; around it: unison,
    // filter (+ envelopes), LFO and output cards.
    class WaveTableEditor : public juce::AudioProcessorEditor,
                            private juce::Timer
    {
    public:
        explicit WaveTableEditor (WaveTableProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.apvts),
              display (p), picker (p)
        {
            setLookAndFeel (&lnf);

            addAndMakeVisible (display);
            addAndMakeVisible (picker);

            picker.onRequestImport = [this] { chooseUserTable(); };
            addAndMakeVisible (importButton);
            importButton.setColour (juce::TextButton::buttonColourId, pui::accent);
            importButton.setColour (juce::TextButton::textColourOffId, pui::bg0);
            importButton.setTooltip ("Load a single-cycle waveform or a strip of wavetable frames");
            importButton.onClick = [this] { chooseUserTable(); };

            addAndMakeVisible (clearUserButton);
            clearUserButton.setTooltip ("Remove the embedded user wavetable");
            clearUserButton.onClick = [this]
            {
                proc.clearUserWavetable();
                refreshUserTableUi();
            };

            const char* ids[]    = { "position", "unison", "detune", "width", "sublevel",
                                     "cutoff", "reso", "fenvamt",
                                     "fatt", "fdec", "fsus", "frel",
                                     "aatt", "adec", "asus", "arel",
                                     "lforate", "lfodepth",
                                     "glide", "drive", "chorus", "level" };
            const char* labels[] = { "Position", "Unison", "Detune", "Width", "Sub",
                                     "Cutoff", "Resonance", "Envelope amount",
                                     "Filter attack", "Filter decay", "Filter sustain", "Filter release",
                                     "Attack", "Decay", "Sustain", "Release",
                                     "Rate", "Depth",
                                     "Glide", "Drive", "Chorus", "Level" };
            for (int i = 0; i < (int) std::size (ids); ++i)
                addKnob (ids[i], labels[i]);

            auto setupBox = [this] (juce::ComboBox& box, const char* paramId,
                                    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>& attach)
            {
                box.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
                box.setColour (juce::ComboBox::textColourId, pui::text);
                box.setColour (juce::ComboBox::outlineColourId, pui::line);
                addAndMakeVisible (box);
                if (auto* param = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (paramId)))
                    box.addItemList (param->choices, 1);
                attach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, paramId, box);
            };
            setupBox (filterBox,    "ftype",     filterAttach);
            setupBox (lfoShapeBox,  "lfoshape",  lfoShapeAttach);
            setupBox (lfoTargetBox, "lfotarget", lfoTargetAttach);

            modMatrix = std::make_unique<ModMatrixPanel> (state,
                "lfoshape", "lforate", "lfo2shape", "lfo2rate");
            addAndMakeVisible (*modMatrix);
            // The matrix shows LFO 1's shape and rate too. LFO 1 is also sent
            // to this editor's own Target by Depth, so it is in use whenever
            // Depth is up; LFO 2 is only ever read by the routes.
            modMatrix->fadeUnroutedLfos ([this] (int lfo)
            {
                return lfo == 0 && state.getRawParameterValue ("lfodepth")->load() > 0.0f;
            });

            knobs["detune"].slider->setTooltip ("Detune: applies when Unison is 2 or more");
            knobs["width"].slider->setTooltip ("Width: applies when Unison is 2 or more");
            lfoTargetBox.setTooltip ("What LFO 1 moves: applies when Depth is above zero");
            filterBox.setTooltip ("Which part of the sound the filter keeps: low, high or a band in between");
            knobs["fenvamt"].slider->setTooltip ("How far the filter envelope opens the cutoff");
            knobs["unison"].slider->setTooltip ("How many copies of each note play, detuned against each other");
            knobs["sublevel"].slider->setTooltip ("Clean sine sub-oscillator one octave below the note.");
            knobs["drive"].slider->setTooltip ("Pre-filter analog saturation warmth.");
            knobs["chorus"].slider->setTooltip ("Built-in stereo ensemble chorus for wide lush pads and keys.");
            lfoShapeBox.setTooltip ("LFO 1 shape: applies when Depth is above zero or a modulation route uses LFO 1");
            knobs["lforate"].slider->setTooltip ("LFO 1 rate: applies when Depth is above zero or a modulation route uses LFO 1");
            for (const char* id : { "fatt", "fdec", "fsus", "frel" })
                knobs[id].slider->setTooltip ("Filter envelope: applies when Envelope amount is above zero or a modulation route uses Filter Env");
            updateActive();

            setSize (1060, 692 + ModMatrixPanel::preferredHeight - 170);
            refreshUserTableUi();
            startTimerHz (30);
        }

        ~WaveTableEditor() override { stopTimer(); setLookAndFeel (nullptr); }

        void timerCallback() override
        {
            display.repaint();
            picker.repaint();
            clearUserButton.setEnabled (proc.userWavetableSnapshot() != nullptr);
            updateActive();
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());

            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("WaveTable", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText ("DISH SOAP - WAVETABLE SYNTH", 0, 0, getWidth() - 16, 36,
                        juce::Justification::centredRight);

            for (auto& c : cards)
            {
                card (g, c.bounds.toFloat());
                g.setColour (accent.withAlpha (0.9f));
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (c.title, c.bounds.getX() + 12, c.bounds.getY() + 7,
                            c.bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
            }
            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Filter type", filterTypeLabel, juce::Justification::centred);
            g.drawText ("LFO shape",   lfoShapeLabel,   juce::Justification::centred);
            g.drawText ("LFO target",  lfoTargetLabel,  juce::Justification::centred);
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (36); body.reduce (12, 10);
            auto modC = body.removeFromBottom (ModMatrixPanel::preferredHeight);
            body.removeFromBottom (10);

            // Left column: the display + picker + the table/unison knobs.
            auto left = body.removeFromLeft (juce::roundToInt ((float) body.getWidth() * 0.52f));
            body.removeFromLeft (10);

            cards[0].bounds = left;                          // WAVETABLE card
            auto tableHeader = cards[0].bounds.reduced (8, 7).removeFromTop (pui::knobgrid::control);
            clearUserButton.setBounds (tableHeader.removeFromRight (66));
            tableHeader.removeFromRight (5);
            importButton.setBounds (tableHeader.removeFromRight (84));
            auto wt = left.reduced (8); wt.removeFromTop (pui::knobgrid::control + 6);
            display.setBounds (wt.removeFromTop (juce::roundToInt ((float) wt.getHeight() * 0.56f)));
            wt.removeFromTop (6);
            picker.setBounds (wt.removeFromTop (44));
            wt.removeFromTop (4);
            layoutKnobRow (wt, { "position", "unison", "detune", "width", "sublevel" });

            // Right column: FILTER / AMP / LFO+OUT stacked.
            auto right = body;
            // A knob row is its label, a full-size dial and its value; the
            // filter has two rows, the amp envelope one, and the last card
            // takes what is left for its two stacked drop-downs.
            const int knobRow = 13 + 2 + pui::knobgrid::dial + 13 + 2;
            const int cardChrome = 16 + 20;

            cards[1].bounds = right.removeFromTop (cardChrome + 2 * knobRow);   // FILTER
            {
                auto r = cards[1].bounds.reduced (8); r.removeFromTop (20);
                auto top = r.removeFromTop (r.getHeight() / 2);
                auto combo = top.removeFromLeft (top.getWidth() / 4);
                filterTypeLabel = combo.removeFromTop (13);
                filterBox.setBounds (combo.reduced (2).withHeight (pui::knobgrid::control));
                layoutKnobRow (top, { "cutoff", "reso", "fenvamt" });
                layoutKnobRow (r,   { "fatt", "fdec", "fsus", "frel" });
            }
            right.removeFromTop (10);

            cards[2].bounds = right.removeFromTop (cardChrome + knobRow);   // VOLUME ENVELOPE
            {
                auto r = cards[2].bounds.reduced (8); r.removeFromTop (20);
                layoutKnobRow (r, { "aatt", "adec", "asus", "arel" });
            }
            right.removeFromTop (10);

            cards[3].bounds = right;                         // LFO + OUTPUT
            {
                auto r = cards[3].bounds.reduced (8); r.removeFromTop (20);
                auto combos = r.removeFromLeft (112);
                auto c1 = combos.removeFromTop (combos.getHeight() / 2);
                lfoShapeLabel = c1.removeFromTop (13);
                lfoShapeBox.setBounds (c1.reduced (2).withHeight (pui::knobgrid::control));
                lfoTargetLabel = combos.removeFromTop (13);
                lfoTargetBox.setBounds (combos.reduced (2).withHeight (pui::knobgrid::control));
                layoutKnobRow (r, { "lforate", "lfodepth", "glide", "drive", "chorus", "level" });
            }
            modMatrix->setBounds (modC);
        }

    private:
        // ── The wavetable display ─────────────────────────────────────────────
        struct TableDisplay : public juce::Component
        {
            explicit TableDisplay (WaveTableProcessor& p) : proc (p)
            {
                posParam = p.apvts.getParameter ("position");
            }

            // Every frame of the table as a faint stack, and on it the frames
            // in use: amber where the Position dial is set, and bright where
            // each sounding note is really reading the table, which is the
            // dial moved by the LFO and the modulation routes. The voices
            // publish that position themselves, so the picture morphs when
            // the sound does and shows only the dial's frame when nothing plays.
            void paint (juce::Graphics& g) override
            {
                using namespace pui;
                auto r = getLocalBounds().toFloat();
                displayPanel (g, r, 6.0f);

                // A local shared owner keeps an imported table alive for the
                // entire paint call even if it is cleared on another thread.
                std::shared_ptr<const dsp::ImportedWavetable> heldUser;
                const auto* table = proc.tableForEditor (heldUser);
                if (table == nullptr)
                    return;

                const float dial = juce::jlimit (0.0f, 1.0f, proc.apvts.getRawParameterValue ("position")->load());
                std::array<float, WaveTableLive::numVoices> voicePosition {};
                int newest = proc.uiLive.newest.load (std::memory_order_relaxed);
                int sounding = 0, firstSounding = -1;
                for (int v = 0; v < WaveTableLive::numVoices; ++v)
                {
                    voicePosition[(size_t) v] = proc.uiLive.position[(size_t) v].load (std::memory_order_relaxed);
                    if (voicePosition[(size_t) v] >= 0.0f)
                    {
                        ++sounding;
                        if (firstSounding < 0) firstSounding = v;
                    }
                }
                if (newest < 0 || newest >= WaveTableLive::numVoices || voicePosition[(size_t) newest] < 0.0f)
                    newest = firstSounding;

                auto content = getLocalBounds().reduced (10, 6);
                auto keyRow = content.removeFromTop (16);
                auto caption = content.removeFromBottom (14);

                // Stacked ghost outlines: frame 0 at the bottom-front, higher
                // frames receding up and inward — the classic wavetable stack.
                const auto inner = content.toFloat().reduced (4.0f, 2.0f);
                const int   F     = dsp::Wavetable::numFrames;
                const float rise  = inner.getHeight() * 0.5f / (float) F;
                const float inset = inner.getWidth()  * 0.03f;
                const float amp   = inner.getHeight() * 0.18f;
                constexpr int step = dsp::Wavetable::frameLen / 256;

                // The frame at a morph position (0..1), interpolated between
                // its two neighbours and placed at its depth in the stack.
                auto frameAt = [&] (float position)
                {
                    const float fpos  = juce::jlimit (0.0f, 1.0f, position) * (float) (F - 1);
                    const int   f0    = juce::jlimit (0, F - 2, (int) fpos);
                    const float ffrac = fpos - (float) f0;
                    const float t     = fpos / (float) (F - 1);
                    const float yBase = inner.getBottom() - inner.getHeight() * 0.22f - t * rise * (float) F;
                    const float x0    = inner.getX() + t * inset;
                    const float w     = inner.getWidth() - 2.0f * t * inset;
                    const float* a = table->frame (0, f0);
                    const float* b = table->frame (0, f0 + 1);
                    juce::Path path;
                    for (int i = 0; i <= 256; ++i)
                    {
                        const int   idx = (i * step) & (dsp::Wavetable::frameLen - 1);
                        const float v   = a[idx] + ffrac * (b[idx] - a[idx]);
                        const float x   = x0 + w * (float) i / 256.0f;
                        const float y   = yBase - v * amp;
                        if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
                    }
                    return path;
                };

                g.saveState();
                g.reduceClipRegion (content);
                for (int f = F - 1; f >= 0; --f)
                {
                    const float t = (float) f / (float) (F - 1);
                    g.setColour (accent2.withAlpha (0.10f + 0.10f * (1.0f - t)));
                    g.strokePath (frameAt (t), juce::PathStrokeType (1.0f));
                }

                // Where the Position dial is set.
                g.setColour (setPoint.withAlpha (sounding > 0 ? 0.8f : 1.0f));
                g.strokePath (frameAt (dial), juce::PathStrokeType (1.5f));

                // Where the other sounding notes are reading.
                for (int v = 0; v < WaveTableLive::numVoices; ++v)
                    if (v != newest && voicePosition[(size_t) v] >= 0.0f)
                    {
                        g.setColour (accent2.withAlpha (0.5f));
                        g.strokePath (frameAt (voicePosition[(size_t) v]), juce::PathStrokeType (1.0f));
                    }

                // Where the newest sounding note is reading: the frame heard now.
                if (newest >= 0)
                {
                    const auto live = frameAt (voicePosition[(size_t) newest]);
                    g.setColour (accent.withAlpha (0.25f));
                    g.strokePath (live, juce::PathStrokeType (5.0f));   // glow
                    g.setColour (accent2);
                    g.strokePath (live, juce::PathStrokeType (1.8f));
                }
                g.restoreState();

                // What each line is, and the position being played.
                g.setFont (juce::FontOptions (10.5f));
                g.setColour (newest >= 0 ? text : dim);
                g.drawText (newest >= 0
                                ? "Playing at " + juce::String (juce::roundToInt (voicePosition[(size_t) newest] * 100.0f)) + "%"
                                : juce::String ("No note sounding"),
                            keyRow.removeFromRight (112), juce::Justification::centredRight);
                legendKey (g, keyRow, setPoint, "Position dial");
                legendKey (g, keyRow, accent2, "Newest note");
                legendKey (g, keyRow, accent2.withAlpha (0.5f), "Other notes");

                g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                g.drawText (table->name + "  -  drag up or down to move the Position dial",
                            caption, juce::Justification::centredLeft);
            }

            // Vertical drag morphs the position parameter (bottom = 0, top = 1).
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (posParam != nullptr) { posParam->beginChangeGesture(); applyDrag (e); }
            }
            void mouseDrag (const juce::MouseEvent& e) override  { applyDrag (e); }
            void mouseUp (const juce::MouseEvent&) override
            {
                if (posParam != nullptr) posParam->endChangeGesture();
            }
            void applyDrag (const juce::MouseEvent& e)
            {
                if (posParam == nullptr) return;
                const float v = juce::jlimit (0.0f, 1.0f,
                    1.0f - (float) e.position.y / juce::jmax (1.0f, (float) getHeight()));
                posParam->setValueNotifyingHost (v);
            }

            WaveTableProcessor& proc;
            juce::RangedAudioParameter* posParam = nullptr;
        };

        // ── Table thumbnails (first frame of each factory table) ──────────────
        struct TablePicker : public juce::Component
        {
            explicit TablePicker (WaveTableProcessor& p) : proc (p)
            {
                tableParam = p.apvts.getParameter ("table");
                userParam = p.apvts.getParameter ("usertable");
            }

            void paint (juce::Graphics& g) override
            {
                using namespace pui;
                const auto& tables = dsp::factoryWavetables();
                const int factoryCount = (int) tables.size();
                const int n = factoryCount + 1;
                const int sel = proc.uiTableIndex.load();
                const float w = (float) getWidth() / (float) n;
                const auto user = proc.userWavetableSnapshot();

                for (int i = 0; i < n; ++i)
                {
                    auto cell = juce::Rectangle<float> ((float) i * w, 0.0f, w, (float) getHeight()).reduced (3.0f);
                    g.setColour (i == sel ? accent.withAlpha (0.18f) : panelHi);
                    g.fillRoundedRectangle (cell, 4.0f);
                    g.setColour (i == sel ? accent : line);
                    g.drawRoundedRectangle (cell, 4.0f, i == sel ? 1.5f : 1.0f);

                    const dsp::Wavetable* table = i < factoryCount
                        ? &tables[(size_t) i]
                        : (user != nullptr ? &user->table : nullptr);
                    auto area = cell.reduced (5.0f, 9.0f).translated (0.0f, -2.0f);
                    if (table != nullptr)
                    {
                        juce::Path mini;
                        const float* d = table->frame (0, 0);
                        constexpr int step = dsp::Wavetable::frameLen / 64;
                        for (int k = 0; k <= 64; ++k)
                        {
                            const float v = d[(k * step) & (dsp::Wavetable::frameLen - 1)];
                            const float x = area.getX() + area.getWidth() * (float) k / 64.0f;
                            const float y = area.getCentreY() - v * area.getHeight() * 0.45f;
                            if (k == 0) mini.startNewSubPath (x, y); else mini.lineTo (x, y);
                        }
                        g.setColour (i == sel ? accent2 : dim);
                        g.strokePath (mini, juce::PathStrokeType (1.2f));
                    }
                    else
                    {
                        g.setColour (dim);
                        g.drawLine (area.getCentreX() - 5.0f, area.getCentreY(),
                                    area.getCentreX() + 5.0f, area.getCentreY(), 1.4f);
                        g.drawLine (area.getCentreX(), area.getCentreY() - 5.0f,
                                    area.getCentreX(), area.getCentreY() + 5.0f, 1.4f);
                    }

                    g.setFont (juce::FontOptions (10.0f));
                    g.setColour (i == sel ? text : dim);
                    const auto label = i < factoryCount ? tables[(size_t) i].name
                        : (user != nullptr ? user->table.name : juce::String ("IMPORT"));
                    g.drawText (label, cell.toNearestInt().removeFromBottom (12),
                                juce::Justification::centred);
                }
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                if (tableParam == nullptr || userParam == nullptr) return;
                const int n = (int) dsp::factoryWavetables().size() + 1;
                const int i = juce::jlimit (0, n - 1, (int) (e.position.x / (float) getWidth() * (float) n));
                if (i == proc.userTableChoiceIndex() && proc.userWavetableSnapshot() == nullptr)
                {
                    if (onRequestImport) onRequestImport();
                    return;
                }
                userParam->beginChangeGesture();
                userParam->setValueNotifyingHost (i == proc.userTableChoiceIndex() ? 1.0f : 0.0f);
                userParam->endChangeGesture();
                if (i < proc.userTableChoiceIndex())
                {
                    const int factoryCount = n - 1;
                    tableParam->beginChangeGesture();
                    tableParam->setValueNotifyingHost (factoryCount > 1
                        ? (float) i / (float) (factoryCount - 1) : 0.0f);
                    tableParam->endChangeGesture();
                }
                proc.uiTableIndex.store (i);
                repaint();
            }

            WaveTableProcessor& proc;
            juce::RangedAudioParameter* tableParam = nullptr;
            juce::RangedAudioParameter* userParam = nullptr;
            std::function<void()> onRequestImport;
        };

        void chooseUserTable()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Import a wavetable", juce::File::getSpecialLocation (
                    juce::File::userMusicDirectory), proc.formats.getWildcardForAllFormats());
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                      | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<WaveTableEditor> (this)]
                (const juce::FileChooser& fc)
                {
                    if (safe == nullptr) return;
                    const auto file = fc.getResult();
                    if (! file.existsAsFile()) return;

                    juce::PopupMenu menu;
                    menu.addItem (1, "Auto Detect (recommended)");
                    menu.addItem (2, "Single Cycle");
                    menu.addItem (3, "Frame Strip");
                    menu.addSeparator();
                    menu.addItem (4, juce::String::fromUTF8 ("Auto: a short cycle, or common 128–4096 sample frames"), false);
                    menu.showMenuAsync (
                        juce::PopupMenu::Options().withTargetComponent (&safe->importButton),
                        [safe, file] (int selection)
                        {
                            if (safe == nullptr || selection <= 0 || selection > 3) return;
                            const auto mode = selection == 2 ? dsp::WavetableImportMode::singleCycle
                                : selection == 3 ? dsp::WavetableImportMode::frameStrip
                                                 : dsp::WavetableImportMode::autoDetect;
                            const auto result = safe->proc.loadUserWavetable (file, mode);
                            if (result.failed())
                                juce::AlertWindow::showMessageBoxAsync (
                                    juce::MessageBoxIconType::WarningIcon,
                                    "Wavetable import failed", result.getErrorMessage());
                            safe->refreshUserTableUi();
                        });
                });
        }

        void refreshUserTableUi()
        {
            clearUserButton.setEnabled (proc.userWavetableSnapshot() != nullptr);
            picker.repaint();
            display.repaint();
        }

        // ── Knob plumbing (the Phaser/DrumSynth pattern) ──────────────────────
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                       juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 56, 13);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            showUnits (id, *k.slider);
            knobs[id] = std::move (k);
        }

        // What each read-out's number is, as the voice uses it. Called once
        // the attachment exists, since that installs the plain number.
        // Unison is a count of voices and stays a plain number.
        static void showUnits (const juce::String& id, juce::Slider& slider)
        {
            if (id == "unison")
                return;
            if (id == "detune")
                pui::showUnit (slider, " ct");
            else if (id == "fatt" || id == "fdec" || id == "frel"
                     || id == "aatt" || id == "adec" || id == "arel" || id == "glide")
                pui::showUnit (slider, " s");
            else if (id == "lforate")
                pui::showUnit (slider, " Hz");
            else if (id == "cutoff")
                pui::showAsFrequency (slider);
            else if (id == "level")
            {
                // The parameter is a plain gain factor; read it in decibels.
                slider.textFromValueFunction = [] (double gain)
                {
                    if (gain <= 0.00001) return juce::String ("-inf dB");
                    return juce::String (20.0 * std::log10 (gain), 1) + " dB";
                };
                slider.valueFromTextFunction = [] (const juce::String& text)
                {
                    if (text.containsIgnoreCase ("inf")) return 0.0;
                    return std::pow (10.0, text.retainCharacters ("-0123456789.").getDoubleValue() / 20.0);
                };
                slider.updateText();
            }
            else
                pui::showAsPercent (slider);
        }

        // Fades the controls the voice is not using right now.
        void updateActive()
        {
            auto value = [this] (const juce::String& id) { return state.getRawParameterValue (id)->load(); };
            // Whether a modulation route takes this source (1 = LFO 1,
            // 3 = the filter envelope): the same test the matrix panel uses
            // for its own LFO controls, so the two always agree.
            auto routed = [&value] (int source)
            {
                for (int slot = 1; slot <= 4; ++slot)
                    if ((int) value ("mod" + juce::String (slot) + "src") == source)
                        return true;
                return false;
            };

            // One voice has nothing to detune against or spread.
            const bool stacked = (int) value ("unison") > 1;
            pui::setActive (*knobs["detune"].slider, stacked);
            pui::setActive (*knobs["width"].slider, stacked);

            // This card's Depth sends LFO 1 to its Target; the matrix can use
            // LFO 1 as well, so Shape and Rate stay live for either.
            const bool lfoDepth = value ("lfodepth") > 0.0f;
            const bool lfoHeard = lfoDepth || routed (1);
            pui::setActive (lfoTargetBox, lfoDepth);
            pui::setActive (lfoShapeBox, lfoHeard);
            pui::setActive (*knobs["lforate"].slider, lfoHeard);

            // The filter envelope reaches the sound through Env Amt or a route.
            const bool filterEnvHeard = value ("fenvamt") > 0.0f || routed (3);
            for (const char* id : { "fatt", "fdec", "fsus", "frel" })
                pui::setActive (*knobs[id].slider, filterEnvHeard);
        }

        void layoutKnobRow (juce::Rectangle<int> row, std::initializer_list<const char*> ids)
        {
            const int w = row.getWidth() / (int) ids.size();
            for (const char* id : ids)
            {
                auto cell = row.removeFromLeft (w);
                auto& k = knobs[id];
                k.labelArea = cell.removeFromTop (13);
                k.slider->setBounds (cell.reduced (2));
            }
        }

        struct CardDef { juce::String title; juce::Rectangle<int> bounds; };

        WaveTableProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        TableDisplay display;
        TablePicker  picker;
        juce::TextButton importButton { "Import..." }, clearUserButton { "Clear" };
        std::unique_ptr<juce::FileChooser> chooser;
        std::unique_ptr<ModMatrixPanel> modMatrix;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox filterBox, lfoShapeBox, lfoTargetBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>
            filterAttach, lfoShapeAttach, lfoTargetAttach;
        juce::Rectangle<int> filterTypeLabel, lfoShapeLabel, lfoTargetLabel;
        std::array<CardDef, 4> cards { { { "WAVETABLE", {} }, { "FILTER", {} },
                                         { "VOLUME ENVELOPE", {} }, { "LFO AND OUTPUT", {} } } };

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveTableEditor)
    };
}
