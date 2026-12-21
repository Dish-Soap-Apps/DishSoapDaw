#pragma once

#include "Beats.h"
#include "core/PluginUI.h"

namespace dishsoap
{
    // Groovebox editor: a transport bar (Play / Steps / Resolution / Swing /
    // Level), a 4×4 pad grid (select + audition + flash), a per-pad control
    // strip, and the step grid for the selected pad. Each hit carries velocity,
    // deterministic probability, ratchets, micro-timing, pitch and per-hit
    // parameter locks.
    class BeatsEditor : public juce::AudioProcessorEditor,
                        public juce::FileDragAndDropTarget,
                        public juce::DragAndDropTarget,   // in-app browser drags ("file:")
                        private juce::ChangeListener,
                        private juce::Timer
    {
    public:
        using APVTS = juce::AudioProcessorValueTreeState;

        explicit BeatsEditor (BeatsProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p)
        {
            setLookAndFeel (&lnf);
            setTitle ("Beats groovebox");
            setDescription ("Layered sample groovebox with polymetric patterns, live recording and per-step performance controls");
            proc.addChangeListener (this);

            for (int i = 0; i < kBeatsPads; ++i)
            {
                auto* pad = new juce::TextButton();
                pad->getProperties().set ("pad", true);
                pad->onClick = [this, i] { select (i); proc.triggerPad (i, 0.95f); };
                addAndMakeVisible (pad);
                padButtons.add (pad);
            }

            playButton.setButtonText ("PLAY");
            playButton.setClickingTogglesState (true);
            playButton.setColour (juce::TextButton::buttonOnColourId, accent2);
            playButton.setColour (juce::TextButton::textColourOnId, bg);
            addAndMakeVisible (playButton);
            playAttach = std::make_unique<APVTS::ButtonAttachment> (proc.apvts, "play", playButton);

            recordButton.setButtonText ("REC");
            recordButton.setClickingTogglesState (true);
            recordButton.setColour (juce::TextButton::buttonOnColourId, pui::warn);
            recordButton.setColour (juce::TextButton::textColourOnId, bg);
            recordButton.setTooltip ("Record live MIDI or clicked pad hits into the playing pattern");
            addAndMakeVisible (recordButton);
            recordAttach = std::make_unique<APVTS::ButtonAttachment> (proc.apvts, "record", recordButton);

            recordQuantBox.addItemList ({ "Off", "50%", "100%" }, 1);
            recordQuantBox.setTooltip ("How far recorded hits are pulled onto the grid: not at all, halfway, or fully");
            recordQuantBox.setColour (juce::ComboBox::backgroundColourId, surface);
            recordQuantBox.setColour (juce::ComboBox::textColourId, text);
            addAndMakeVisible (recordQuantBox);
            recordQuantAttach = std::make_unique<APVTS::ComboBoxAttachment> (
                proc.apvts, "recquant", recordQuantBox);

            addAndMakeVisible (resoBox);
            resoBox.addItemList ({ "1/8", "1/16", "1/32" }, 1);
            resoBox.setColour (juce::ComboBox::backgroundColourId, surface);
            resoBox.setColour (juce::ComboBox::textColourId, text);
            resoBox.setTooltip ("How long one step is: an eighth, sixteenth or thirty-second note");
            resoAttach = std::make_unique<APVTS::ComboBoxAttachment> (proc.apvts, "reso", resoBox);

            appKnob (stepsKnob, "length"); appKnob (swingKnob, "swing"); appKnob (levelKnob, "level");
            // Steps is a count; Swing is how far every second step is pushed
            // late, as a share of the step; Level is in dB.
            pui::showAsPercent (swingKnob);
            pui::showUnit (levelKnob, " dB");

            addAndMakeVisible (loadButton);
            loadButton.setButtonText ("+ Sample");
            loadButton.onClick = [this] { chooseFile(); };

            addAndMakeVisible (clearButton);
            clearButton.setButtonText ("Clear");
            clearButton.onClick = [this] { proc.clearPadLayers (sel); };

            addAndMakeVisible (layerModeBox);
            layerModeBox.addItemList ({ "Single", "Velocity", "Round robin" }, 1);
            layerModeBox.setTooltip ("Which of the pad's sample layers plays: always the first, chosen by how hard the pad is hit, or each in turn");
            layerModeBox.setColour (juce::ComboBox::backgroundColourId, loaded);
            layerModeBox.setColour (juce::ComboBox::textColourId, text);
            layerModeBox.onChange = [this] { proc.pad (sel).layerMode = layerModeBox.getSelectedId() - 1; };

            addAndMakeVisible (outputBox);
            outputBox.addItem ("Main", 1);
            for (int bus = 1; bus < kBeatsPads; ++bus)
                outputBox.addItem ("Out " + juce::String (bus + 1), bus + 1);
            outputBox.setColour (juce::ComboBox::backgroundColourId, loaded);
            outputBox.setColour (juce::ComboBox::textColourId, text);
            outputBox.setTooltip ("Pad output bus. Add the matching mixer track from the instrument's menu in Dish Soap.");
            outputBox.onChange = [this]
            {
                proc.pad (sel).outputBus = outputBox.getSelectedId() - 1;
            };

            addAndMakeVisible (padCycleBox);
            padCycleBox.addItem ("Follow Pattern", 1);
            for (int steps = 1; steps <= kBeatsSteps; ++steps)
                padCycleBox.addItem (juce::String (steps) + " steps", steps + 1);
            padCycleBox.setColour (juce::ComboBox::backgroundColourId, loaded);
            padCycleBox.setColour (juce::ComboBox::textColourId, text);
            padCycleBox.setTooltip ("How many steps this pad's part lasts before it repeats. Shorter than the pattern makes it drift against the other pads (polymeter).");
            padCycleBox.onChange = [this]
            {
                if (refreshingCycle) return;
                const int selected = padCycleBox.getSelectedId();
                proc.setPadCycleLength (proc.editPattern(), sel, selected <= 1 ? 0 : selected - 1);
                selectedStep = juce::jlimit (0, editSteps() - 1, selectedStep);
                refreshStepInspector();
                repaint();
            };

            addAndMakeVisible (nameLabel);
            nameLabel.setColour (juce::Label::textColourId, dim);
            nameLabel.setFont (juce::FontOptions (10.5f));

            auto padKnob = [this] (const char* name, float lo, float hi, std::function<float()> g,
                                   std::function<void (float)> s, float skew = 0.0f)
            {
                auto& k = padKnobs.emplace_back();
                k.name = name;
                k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
                k.slider->setRange (lo, hi, 0.001);
                if (skew > 0.0f) k.slider->setSkewFactorFromMidPoint (skew);
                k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 14);   // as wide as the dial: room for the unit
                k.slider->setColour (juce::Slider::rotarySliderFillColourId, accent);
                styleKnob (*k.slider);
                k.getter = std::move (g);
                k.slider->onValueChange = [s, sl = k.slider.get()] { s ((float) sl->getValue()); };
                addAndMakeVisible (*k.slider);
            };
            padKnob ("Gain", -24, 12, [this] { return proc.pad (sel).gainDb; }, [this] (float v) { proc.pad (sel).gainDb = v; });
            padKnob ("Tune", -24, 24, [this] { return proc.pad (sel).tune; },   [this] (float v) { proc.pad (sel).tune = v; });
            padKnob ("Pan", -1, 1,    [this] { return proc.pad (sel).pan; },    [this] (float v) { proc.pad (sel).pan = v; });
            padKnob ("Cutoff", 20, 20000, [this] { return proc.pad (sel).cutoff; }, [this] (float v) { proc.pad (sel).cutoff = v; }, 2000.0f);
            padKnob ("Resonance", 0, 1,    [this] { return proc.pad (sel).reso; },   [this] (float v) { proc.pad (sel).reso = v; });
            padKnob ("Choke", 0, 4,   [this] { return (float) proc.pad (sel).chokeGroup; }, [this] (float v) { proc.pad (sel).chokeGroup = (int) v; });
            padKnob ("Drive", 0, 1,   [this] { return proc.pad (sel).drive; },  [this] (float v) { proc.pad (sel).drive = v; });
            padKnob ("Reverb", 0, 1,    [this] { return proc.pad (sel).revSend; }, [this] (float v) { proc.pad (sel).revSend = v; });
            padKnob ("Delay", 0, 1,    [this] { return proc.pad (sel).delSend; }, [this] (float v) { proc.pad (sel).delSend = v; });

            // What each number is, as startPad() and the pad chain use it:
            // Gain in dB, Tune in semitones, Cutoff in Hz; Resonance, Drive and
            // the sends are amounts of the whole. Choke is a group number
            // (0 = none), so it has no decimals.
            {
                auto dial = [this] (const char* name) -> juce::Slider&
                {
                    for (auto& k : padKnobs)
                        if (k.name == name) return *k.slider;
                    jassertfalse;
                    return *padKnobs.front().slider;
                };
                dial ("Gain").setNumDecimalPlacesToDisplay (1);
                pui::showUnit (dial ("Gain"), " dB");
                dial ("Tune").setNumDecimalPlacesToDisplay (2);
                pui::showUnit (dial ("Tune"), " st");
                pui::showAsFrequency (dial ("Cutoff"));
                // The pad's group is the whole number below the dial's value.
                dial ("Choke").textFromValueFunction = [] (double value) { return juce::String ((int) value); };
                dial ("Choke").updateText();
                for (auto* name : { "Resonance", "Drive", "Reverb", "Delay" })
                    pui::showAsPercent (dial (name));

                // Pan: "C" in the middle, else how far left or right.
                auto& pan = dial ("Pan");
                pan.textFromValueFunction = [] (double value)
                {
                    const int amount = juce::roundToInt (std::abs (value) * 100.0);
                    if (amount == 0) return juce::String ("C");
                    return juce::String (value < 0.0 ? "L" : "R") + juce::String (amount);
                };
                pan.valueFromTextFunction = [] (const juce::String& text)
                {
                    const double amount = text.retainCharacters ("0123456789.").getDoubleValue() / 100.0;
                    return text.containsIgnoreCase ("l") || text.contains ("-") ? -amount : amount;
                };
                pan.updateText();

                // The dials updateActiveControls() fades, and when they apply.
                cutoffDial = &dial ("Cutoff");
                resoDial = &dial ("Resonance");
                cutoffDial->setTooltip ("Filter cutoff. Only used while the pad's filter is low-pass, high-pass or band-pass.");
                resoDial->setTooltip ("Filter resonance. Only used while the pad's filter is low-pass, high-pass or band-pass.");
                dial ("Choke").setTooltip ("Choke group: a hit on this pad cuts off any other pad in the same group (0 = none)");
                dial ("Reverb").setTooltip ("How much of this pad goes to the shared reverb");
                dial ("Delay").setTooltip ("How much of this pad goes to the shared delay");
            }

            appKnob (rvbKnob, "rvbdecay"); appKnob (dlyTimeKnob, "dlytime"); appKnob (dlyFbKnob, "dlyfb");
            // The shared returns: the reverb's decay and the delay's feedback
            // are amounts of the whole, the delay time is in milliseconds.
            pui::showAsPercent (rvbKnob);
            pui::showUnit (dlyTimeKnob, " ms");
            pui::showAsPercent (dlyFbKnob);
            rvbKnob.setTooltip ("Length of the shared reverb. Only heard while a pad's Reverb send is up.");
            dlyTimeKnob.setTooltip ("Time between the shared delay's echoes. Only heard while a pad's Delay send is up.");
            dlyFbKnob.setTooltip ("How much of each echo is fed back. Only heard while a pad's Delay send is up.");

            addAndMakeVisible (filterBox);
            filterBox.addItemList ({ "Off", "Low-pass", "High-pass", "Band-pass" }, 1);
            filterBox.setTooltip ("The pad's own filter, shaped by Cutoff and Resonance");
            filterBox.setColour (juce::ComboBox::backgroundColourId, loaded);
            filterBox.setColour (juce::ComboBox::textColourId, text);
            filterBox.onChange = [this] { proc.pad (sel).filterType = filterBox.getSelectedId() - 1; };

            auto toggle = [this] (juce::ToggleButton& b, const char* name, std::function<bool()> g, std::function<void (bool)> s)
            {
                b.setButtonText (name);
                b.setColour (juce::ToggleButton::textColourId, dim);
                b.onClick = [s, &b] { s (b.getToggleState()); };
                addAndMakeVisible (b);
                togState.push_back ({ &b, std::move (g) });
            };
            toggle (muteButton, "Mute",   [this] { return proc.pad (sel).muted; },   [this] (bool v) { proc.pad (sel).muted = v; refreshPads(); });
            toggle (soloButton, "Solo",   [this] { return proc.pad (sel).soloed; },  [this] (bool v) { proc.pad (sel).soloed = v; refreshPads(); });
            toggle (revButton,  "Reverse",[this] { return proc.pad (sel).reverse; }, [this] (bool v) { proc.pad (sel).reverse = v; });

            for (int i = 0; i < kBeatsPatterns; ++i)
            {
                auto* b = new juce::TextButton (juce::String (i + 1));
                b->onClick = [this, i] { proc.selectPattern (i); refresh(); };
                addAndMakeVisible (b);
                patternButtons.add (b);
            }
            songButton.setButtonText ("SONG");
            songButton.setClickingTogglesState (true);
            songButton.setColour (juce::TextButton::buttonOnColourId, accent2);
            songButton.setColour (juce::TextButton::textColourOnId, bg);
            addAndMakeVisible (songButton);
            songAttach = std::make_unique<APVTS::ButtonAttachment> (proc.apvts, "song", songButton);

            groovesButton.setButtonText ("Grooves");
            groovesButton.onClick = [this]
            {
                juce::PopupMenu m;
                for (int i = 0; i < BeatsProcessor::getNumFactoryGrooves(); ++i)
                    m.addItem (i + 1, BeatsProcessor::factoryGrooveName (i));

                juce::Component::SafePointer<BeatsEditor> safe (this);
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (groovesButton),
                                 [safe] (int r)
                                 {
                                     if (safe == nullptr || r <= 0) return;
                                     safe->proc.loadFactoryGroove (r - 1);
                                     safe->refresh();
                                 });
            };
            addAndMakeVisible (groovesButton);

            addSongButton.setButtonText ("+ Chain");
            addSongButton.onClick = [this] { proc.addToChain (proc.editPattern()); };
            addAndMakeVisible (addSongButton);
            clearSongButton.setButtonText ("Clear");
            clearSongButton.onClick = [this] { proc.clearChain(); };
            addAndMakeVisible (clearSongButton);

            chopButton.setButtonText ("Chop...");
            chopButton.onClick = [this] { chopFile(); };
            addAndMakeVisible (chopButton);
            addAndMakeVisible (slicesBox);
            slicesBox.addItemList ({ "4", "8", "16", "32" }, 1);
            slicesBox.setSelectedId (3, juce::dontSendNotification);   // 16
            slicesBox.setColour (juce::ComboBox::backgroundColourId, loaded);
            slicesBox.setColour (juce::ComboBox::textColourId, text);
            slicesBox.setTooltip ("How many pads a chopped loop is cut across");
            chopButton.setTooltip ("Cut a loop into slices, one per pad, starting at the selected pad");
            transientButton.setTooltip ("Cut the loop where its hits start instead of into equal lengths");
            transientButton.setButtonText ("Transient");
            transientButton.setColour (juce::ToggleButton::textColourId, dim);
            addAndMakeVisible (transientButton);

            stepKnob (probabilityKnob, 0.0, 100.0, 1.0, "%", "Probability",
                      [] (BeatStep& st, int value) { st.probability = (juce::uint8) value; });
            stepKnob (ratchetKnob, 1.0, 8.0, 1.0, "x", "Ratchet",
                      [] (BeatStep& st, int value) { st.ratchet = (juce::uint8) value; });
            stepKnob (nudgeKnob, -50.0, 50.0, 1.0, "%", "Nudge",
                      [] (BeatStep& st, int value) { st.nudge = (std::int8_t) value; });
            stepKnob (pitchKnob, -24.0, 24.0, 1.0, " st", "Pitch",
                      [] (BeatStep& st, int value) { st.pitch = (std::int8_t) value; });

            lockTargetBox.addItemList ({ "Gain", "Pan", "Cutoff", "Resonance" }, 1);
            lockTargetBox.setSelectedId (1, juce::dontSendNotification);
            lockTargetBox.setColour (juce::ComboBox::backgroundColourId, loaded);
            lockTargetBox.setColour (juce::ComboBox::textColourId, text);
            lockTargetBox.setTooltip ("Which of the pad's settings this step overrides");
            lockTargetBox.onChange = [this] { refreshLockInspector(); };
            addAndMakeVisible (lockTargetBox);

            lockToggle.setButtonText ("Lock");
            lockToggle.setColour (juce::ToggleButton::textColourId, dim);
            lockToggle.setColour (juce::ToggleButton::tickColourId, lockAccent);
            lockToggle.setTooltip ("Enable this parameter override for the selected step");
            lockToggle.onClick = [this]
            {
                if (refreshingStep) return;
                auto& st = proc.step (sel, juce::jlimit (0, editSteps() - 1, selectedStep));
                const auto target = selectedLockTarget();
                if (lockToggle.getToggleState() && ! st.locks.enabled (target))
                    seedLockFromPad (st.locks, target);
                st.locks.setEnabled (target, lockToggle.getToggleState());
                refreshLockInspector();
                repaint (stepArea);
            };
            addAndMakeVisible (lockToggle);

            lockValueKnob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            lockValueKnob.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 66, 13);
            lockValueKnob.setColour (juce::Slider::rotarySliderFillColourId, lockAccent);
            styleKnob (lockValueKnob);
            lockValueKnob.setTooltip ("Locked value for the selected target and sequencer step");
            lockValueKnob.onValueChange = [this]
            {
                if (refreshingStep) return;
                setSelectedLockValue (lockValueKnob.getValue());
                repaint (stepArea);
                repaint (inspectorArea);
            };
            addAndMakeVisible (lockValueKnob);

            clearLocksButton.setButtonText ("Clear Locks");
            clearLocksButton.setTooltip ("Remove all parameter locks from the selected step");
            clearLocksButton.onClick = [this]
            {
                proc.step (sel, juce::jlimit (0, editSteps() - 1, selectedStep)).locks = {};
                refreshLockInspector();
                repaint (stepArea);
            };
            addAndMakeVisible (clearLocksButton);

            // The visible way to turn the selected step on or off; pressing
            // the grid only adds a step or sets its velocity.
            stepOnButton.setTitle ("Selected step on or off");
            stepOnButton.setTooltip ("Turn the selected step on or off");
            stepOnButton.onClick = [this]
            {
                auto& st = proc.step (sel, juce::jlimit (0, editSteps() - 1, selectedStep));
                if (st.on) st = BeatStep {};
                else       st.on = true;
                refreshStepInspector();
                repaint (stepArea);
            };
            addAndMakeVisible (stepOnButton);

            select (0);
            setSize (editorWidth, editorHeight);
            startTimerHz (30);
        }

        ~BeatsEditor() override
        {
            stopTimer();
            proc.removeChangeListener (this);
            setLookAndFeel (nullptr);
        }

        void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

        void timerCallback() override
        {
            for (int i = 0; i < kBeatsPads; ++i)
            {
                const float t = proc.consumeFlash (i);
                padFlashLevel[i] = juce::jmax (padFlashLevel[i] * 0.75f, t);
                if (padFlashLevel[i] < 0.02f) padFlashLevel[i] = 0.0f;
            }
            refreshPads();
            updatePatternButtons();
            updateActiveControls();
            const int recorded = proc.consumeRecordedHits();
            if (recorded > 0)
            {
                recentRecordedHits += recorded;
                recordPulseFrames = 24;
            }
            if (recordPulseFrames > 0)
            {
                --recordPulseFrames;
                recordButton.setButtonText ("REC +" + juce::String (recentRecordedHits));
            }
            else
            {
                recentRecordedHits = 0;
                recordButton.setButtonText ("REC");
            }
            repaint (stepArea.expanded (2));
            repaint (0, inspectorY - 18, getWidth(), 18);   // chain text line
        }

        // A dial the processor ignores right now is disabled and faded: the
        // pad's Cutoff and Reso with No Filter (startPad), and a shared
        // return with every pad's send to it at zero (nothing reaches it, so
        // it has nothing to shape).
        void updateActiveControls()
        {
            const bool filtered = proc.pad (sel).filterType > 0;
            if (cutoffDial != nullptr) pui::setActive (*cutoffDial, filtered);
            if (resoDial != nullptr)   pui::setActive (*resoDial, filtered);

            bool reverbFed = false, delayFed = false;
            for (int i = 0; i < kBeatsPads; ++i)
            {
                reverbFed = reverbFed || proc.pad (i).revSend > 0.0f;
                delayFed = delayFed || proc.pad (i).delSend > 0.0f;
            }
            pui::setActive (rvbKnob, reverbFed);
            pui::setActive (dlyTimeKnob, delayFed);
            pui::setActive (dlyFbKnob, delayFed);
        }

        void updatePatternButtons()
        {
            const int edit = proc.editPattern(), play = proc.playPattern(), q = proc.queuedPattern();
            const bool running = proc.playPattern() >= 0;
            juce::ignoreUnused (running);
            for (int i = 0; i < kBeatsPatterns; ++i)
            {
                juce::Colour c = empty;
                if (i == play)  c = accent2.darker (0.2f);
                if (i == q && q >= 0) c = pui::warn;
                if (i == edit)  c = accent;
                patternButtons[i]->setColour (juce::TextButton::buttonColourId, c);
                patternButtons[i]->setButtonText (juce::String (i + 1));
                patternButtons[i]->setTooltip ("Pattern " + juce::String (i + 1)
                    + ", " + juce::String (proc.patternLength (i)) + " steps long");
            }
        }

        // ── File drop onto a pad ──────────────────────────────────────────────
        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            return files.size() == 1
                && proc.formats.getWildcardForAllFormats().containsIgnoreCase (juce::File (files[0]).getFileExtension());
        }
        void filesDropped (const juce::StringArray& files, int x, int y) override
        {
            if (files.size() != 1) return;
            dropOnPad (juce::File (files[0]), x, y);
        }

        // Same, for the host's in-app sound browser (JUCE-internal "file:" drag).
        bool isInterestedInDragSource (const juce::DragAndDropTarget::SourceDetails& d) override
        {
            const auto p = d.description.toString();
            return p.startsWith ("file:")
                && proc.formats.getWildcardForAllFormats()
                       .containsIgnoreCase (juce::File (p.substring (5)).getFileExtension());
        }
        void itemDropped (const juce::DragAndDropTarget::SourceDetails& d) override
        {
            const auto p = d.description.toString();
            if (p.startsWith ("file:"))
                dropOnPad (juce::File (p.substring (5)),
                           (int) d.localPosition.x, (int) d.localPosition.y);
        }

        void dropOnPad (const juce::File& f, int x, int y)
        {
            int target = sel;
            for (int i = 0; i < kBeatsPads; ++i)
                if (padButtons[i]->getBounds().contains (x, y)) { target = i; break; }
            select (target);
            proc.loadPadSample (target, f);
        }

        // ── Step-grid editing ─────────────────────────────────────────────────
        void mouseDown (const juce::MouseEvent& e) override { editStep (e, true); }
        void mouseDrag (const juce::MouseEvent& e) override { editStep (e, false); }
        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const int pressed = stepAt (e.getPosition());
            if (pressed < 0) return;
            selectedStep = pressed;
            proc.step (sel, selectedStep) = BeatStep {};
            refreshStepInspector();
            repaint (stepArea);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (accent2); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg);      g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Beats", 38, 0, 240, 36, juce::Justification::centredLeft);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 GROOVEBOX"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            pui::card (g, { 8.0f, (float) transportY, (float) getWidth() - 16.0f, (float) transportHeight });
            pui::card (g, { 8.0f, (float) deckY, (float) padCardWidth, (float) deckHeight });
            pui::card (g, { (float) padStripX - 8.0f, (float) deckY,
                            (float) (getWidth() - padStripX), (float) deckHeight });

            g.setFont (juce::FontOptions (10.0f));
            for (auto& k : transportLabels) { g.setColour (dim); g.drawText (k.second, k.first, juce::Justification::centred); }
            for (auto& k : sendLabels) { g.setColour (dim); g.drawText (k.second, k.first, juce::Justification::centred); }
            for (auto& k : padKnobs) { g.setColour (dim); g.drawText (k.name, k.labelArea, juce::Justification::centred); }
            for (auto& k : captions) { g.setColour (dim); g.drawText (k.second, k.first, juce::Justification::centredLeft); }
            g.setColour (accent2); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("SHARED REVERB AND DELAY", 16, sendTitleY, padCardWidth - 16, 12, juce::Justification::left);

            // What is being edited, in words.
            {
                const int edit = proc.editPattern();
                const int patternSteps = proc.patternLength (edit);
                const int stored = proc.storedPadCycleLength (edit, sel);
                const auto padName = padDisplayName (proc.pad (sel).name);
                juce::String line;
                line << "Pattern " << (edit + 1) << ": " << patternSteps << (patternSteps == 1 ? " step" : " steps")
                     << juce::String::fromUTF8 ("   \xe2\x80\xa2   ") << padName
                     << (stored <= 0 ? juce::String (" follows the pattern")
                                     : " repeats every " + juce::String (editSteps())
                                           + (editSteps() == 1 ? " step" : " steps"));
                g.setColour (accent); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (line, inspectorArea.getX(), inspectorArea.getY() - 16, 560, 13,
                            juce::Justification::left);
            }

            // Song chain readout.
            const int cl = proc.chainLen();
            juce::String chain;
            if (cl == 0) chain = "Song chain: empty";
            else
            {
                chain = "Song chain: ";
                const int cp = proc.chainPosNow();
                for (int c = 0; c < cl && c < 16; ++c)
                    chain << (c ? " " : "") << (c == cp ? "[" : "") << (proc.chainAt (c) + 1) << (c == cp ? "]" : "");
                if (cl > 16) chain << juce::String::fromUTF8 (" …");
            }
            g.setColour (proc.songOn() ? accent2 : dim); g.setFont (juce::FontOptions (10.0f));
            g.drawText (chain, inspectorArea.getRight() - 320, inspectorArea.getY() - 15,
                        320, 13, juce::Justification::right);

            pui::card (g, inspectorArea.toFloat());
            const auto& selected = proc.step (sel, juce::jlimit (0, editSteps() - 1, selectedStep));
            g.setColour (selected.on ? accent : dim);
            g.setFont (juce::FontOptions (11.0f).withStyle ("Bold"));
            g.drawText ("STEP " + juce::String (selectedStep + 1), inspectorArea.getX() + 10,
                        inspectorArea.getY() + 10, 100, 18, juce::Justification::left);
            for (const auto& label : stepLabels)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                g.drawText (label.second, label.first, juce::Justification::centred);
            }
            g.setColour (lockAccent); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("PARAMETER LOCKS ON THIS STEP: " + juce::String (selected.locks.count()),
                        lockX, inspectorArea.getY() + 5, 280, 13,
                        juce::Justification::left);
            g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Target", lockX, inspectorArea.getBottom() - 17, 124, 13,
                        juce::Justification::centred);
            g.drawText ("Value", lockValueX, inspectorArea.getBottom() - 17, 72, 13,
                        juce::Justification::centred);

            paintSteps (g);
            paintEmptyPatternHint (g);
        }

        // The editor is placed by fixed coordinates. Everything pressed is
        // pui::knobgrid::control tall and every dial has at least
        // pui::knobgrid::dial of room; these are the rows that follow from it.
        static constexpr int control = pui::knobgrid::control;
        static constexpr int editorWidth = 960, editorHeight = 800;
        static constexpr int transportY = 36, transportHeight = 78;
        static constexpr int deckY = transportY + transportHeight + 4, deckHeight = 320;
        static constexpr int padCardWidth = 272, padStripX = 8 + padCardWidth + 12;
        static constexpr int captionHeight = 12;                  // a caption over a drop-down or group
        static constexpr int patternBarY = deckY + deckHeight + 8 + captionHeight + 2;
        static constexpr int inspectorY = patternBarY + control + 22, inspectorHeight = 84;
        static constexpr int stepGridY = inspectorY + inspectorHeight + 12;
        static constexpr int lockX = 500, lockValueX = lockX + 216;
        int sendTitleY = 0;

        void resized() override
        {
            captions.clear();
            // A caption sits just above what it names.
            auto caption = [this] (juce::Rectangle<int> over, const char* name, int width = 0)
            {
                captions.push_back ({ { over.getX() + 2, over.getY() - captionHeight - 2,
                                        width > 0 ? width : over.getWidth(), captionHeight }, name });
            };

            // Transport bar.
            const int ty = transportY + 22;                 // the row of buttons and drop-downs
            playButton.setBounds (10, ty - 2, 72, control + 4);
            auto tk = [this] (juce::Slider& s, const char* lab, int x)
            {
                s.setBounds (x, transportY + 16, 60, 60);
                transportLabels.push_back ({ juce::Rectangle<int> (x - 4, transportY + 6, 68, 12), lab });
            };
            transportLabels.clear();
            tk (stepsKnob, "Steps", 92);
            resoBox.setBounds (160, ty, 76, control);
            caption (resoBox.getBounds(), "Step size", 80);
            tk (swingKnob, "Swing", 246);
            tk (levelKnob, "Level", 314);
            recordButton.setBounds (388, ty - 2, 80, control + 4);
            recordQuantBox.setBounds (478, ty, 90, control);
            caption (recordQuantBox.getBounds(), "Record quantize", 110);

            // Pad grid (bottom-left = pad 0, MPC style).
            const int gx = 14, gy = deckY + 6, pw = 66, ph = 54;
            for (int i = 0; i < kBeatsPads; ++i)
            {
                const int col = i % 4, row = 3 - i / 4;
                padButtons[i]->setBounds (gx + col * pw, gy + row * ph, pw - 4, ph - 4);
            }

            // Per-pad strip: one row of sample controls under their
            // captions, the pad's nine knobs in two rows, then its switches.
            const int px = padStripX;
            const int stripY = deckY + 8 + captionHeight + 2;
            loadButton.setBounds (px, stripY, 84, control);
            clearButton.setBounds (px + 88, stripY, 64, control);
            layerModeBox.setBounds (px + 156, stripY, 124, control);
            caption (layerModeBox.getBounds(), "Layers");
            outputBox.setBounds (px + 284, stripY, 90, control);
            caption (outputBox.getBounds(), "Output");
            padCycleBox.setBounds (px + 378, stripY, 130, control);
            caption (padCycleBox.getBounds(), "Pad length");
            nameLabel.setBounds (px + 514, stripY, getWidth() - (px + 514) - 12, control);

            constexpr int knobPitch = 104, labelWidth = 96;
            for (int i = 0; i < 9; ++i)
            {
                const int cx = px + (i % 5) * knobPitch, cy = stripY + control + 10 + (i / 5) * 90;
                padKnobs[(size_t) i].labelArea = { cx, cy, labelWidth, 13 };
                padKnobs[(size_t) i].slider->setBounds (cx + (labelWidth - 64) / 2, cy + 13, 64, 62);
            }
            const int switchY = deckY + deckHeight - control - 12;
            filterBox.setBounds (px, switchY, 110, control);
            caption (filterBox.getBounds(), "Filter");
            muteButton.setBounds (px + 122, switchY, 80, control);
            soloButton.setBounds (px + 206, switchY, 76, control);
            revButton.setBounds (px + 286, switchY, 104, control);

            // The shared reverb and delay (under the pad grid): name, dial,
            // read-out, like every other dial.
            sendLabels.clear();
            sendTitleY = gy + 4 * ph + 2;
            const int sy = sendTitleY + 14;
            auto sk = [this, sy] (juce::Slider& s, const char* lab, int x)
            {
                sendLabels.push_back ({ juce::Rectangle<int> (x, sy, 80, 12), lab });
                s.setBounds (x + 8, sy + 12, 64, 62);
            };
            sk (rvbKnob, "Reverb decay", 24);
            sk (dlyTimeKnob, "Delay time", 104);
            sk (dlyFbKnob, "Delay feedback", 184);

            // Pattern bar, its groups captioned.
            const int pbY = patternBarY;
            for (int i = 0; i < kBeatsPatterns; ++i)
                patternButtons[i]->setBounds (10 + i * 46, pbY, 44, control);
            caption (patternButtons[0]->getBounds(), "Pattern", 120);
            songButton.setBounds (386, pbY, 60, control);
            caption (songButton.getBounds(), "Song chain", 120);
            addSongButton.setBounds (450, pbY, 80, control);
            clearSongButton.setBounds (534, pbY, 60, control);
            chopButton.setBounds (604, pbY, 68, control);
            slicesBox.setBounds (676, pbY, 62, control);
            caption (slicesBox.getBounds(), "Slices");
            transientButton.setBounds (746, pbY, 104, control);
            groovesButton.setBounds (854, pbY, getWidth() - 864, control);

            // Focused per-step inspector + grid.
            inspectorArea = { 10, inspectorY, getWidth() - 20, inspectorHeight };
            stepLabels.clear();
            auto placeStep = [this] (juce::Slider& slider, const char* label, int x)
            {
                slider.setBounds (x, inspectorArea.getY() + 4, 72, 62);
                stepLabels.push_back ({ { x, inspectorArea.getBottom() - 17, 72, 13 }, label });
            };
            placeStep (probabilityKnob, "Probability", 142);
            placeStep (ratchetKnob, "Ratchet", 226);
            placeStep (nudgeKnob, "Nudge", 310);
            placeStep (pitchKnob, "Pitch", 394);
            const int lockY = inspectorArea.getY() + 24;
            lockTargetBox.setBounds (lockX, lockY, 124, control);
            lockToggle.setBounds (lockX + 132, lockY, 76, control);
            lockValueKnob.setBounds (lockValueX, inspectorArea.getY() + 4, 72, 62);
            clearLocksButton.setBounds (lockValueX + 84, lockY, 116, control);
            stepOnButton.setBounds (inspectorArea.getX() + 10, inspectorArea.getY() + 38, 116, control);
            stepArea = { 10, stepGridY, getWidth() - 20, getHeight() - stepGridY - 10 };
        }

        // The starter kit's pads by their full names on the pad faces (the
        // processor, its notes and the agent guide keep the short ones).
        static juce::String padDisplayName (const juce::String& name)
        {
            static const std::pair<const char*, const char*> full[] {
                { "ClosedHat", "Closed Hat" }, { "OpenHat", "Open Hat" }, { "PedalHat", "Pedal Hat" },
                { "Tamb", "Tambourine" }, { "LowTom", "Low Tom" }, { "MidTom", "Mid Tom" },
                { "HiTom", "High Tom" }, { "HiTom2", "High Tom 2" } };
            for (const auto& names : full)
                if (name == names.first)
                    return names.second;
            return name;
        }

    private:
        struct PadKnob { juce::String name; juce::Rectangle<int> labelArea; std::unique_ptr<juce::Slider> slider; std::function<float()> getter; };

        void appKnob (juce::Slider& s, const char* id)
        {
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 60, 13);   // as wide as the narrowest of these dials: room for the unit
            s.setColour (juce::Slider::rotarySliderFillColourId, accent2);
            styleKnob (s);
            addAndMakeVisible (s);
            appAttach.push_back (std::make_unique<APVTS::SliderAttachment> (proc.apvts, id, s));
        }

        void stepKnob (juce::Slider& slider, double lo, double hi, double interval,
                       const juce::String& suffix, const juce::String& tooltip,
                       std::function<void (BeatStep&, int)> setter)
        {
            slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            slider.setRange (lo, hi, interval);
            slider.setTextValueSuffix (suffix);
            slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 13);
            slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
            styleKnob (slider);
            slider.setTooltip (tooltip + " for the selected sequencer step");
            slider.onValueChange = [this, &slider, apply = std::move (setter)]
            {
                if (refreshingStep) return;
                apply (proc.step (sel, juce::jlimit (0, editSteps() - 1, selectedStep)),
                       (int) std::round (slider.getValue()));
                repaint (stepArea);
                repaint (inspectorArea);
            };
            addAndMakeVisible (slider);
        }

        static void styleKnob (juce::Slider& slider)
        {
            slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
            slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        }

        int editSteps() const noexcept
        {
            return proc.padCycleLength (proc.editPattern(), sel);
        }

        void select (int i) { sel = i; refresh(); }

        void refreshPads()
        {
            const bool solo = proc.anySolo();
            for (int i = 0; i < kBeatsPads; ++i)
            {
                auto& pd = proc.pad (i);
                juce::Colour base = i == sel ? accent : (pd.hasSample() ? loaded : empty);
                if (pd.muted) base = base.withSaturation (0.1f).darker (0.3f);
                else if (solo && ! pd.soloed) base = base.darker (0.4f);
                padButtons[i]->setColour (juce::TextButton::buttonColourId, base.brighter (padFlashLevel[i] * 0.7f));
                padButtons[i]->setButtonText (padDisplayName (pd.name));
            }
        }

        void refresh()
        {
            refreshPads();
            updatePatternButtons();
            auto& pd = proc.pad (sel);
            juce::String info;
            if (pd.layers.empty()) info = juce::String ("Pad ") + juce::String (sel + 1) + ":  drop a sample or + Sample";
            else
            {
                info << pd.layers.size() << (pd.layers.size() == 1 ? " layer:  " : " layers:  ");
                for (int li = 0; li < (int) pd.layers.size() && li < 4; ++li)
                    info << (li ? ", " : "") << pd.layers[(size_t) li].name;
                if (pd.layers.size() > 4) info << juce::String::fromUTF8 (" …");
            }
            nameLabel.setText (info, juce::dontSendNotification);
            layerModeBox.setSelectedId (proc.pad (sel).layerMode + 1, juce::dontSendNotification);
            outputBox.setSelectedId (proc.pad (sel).outputBus + 1, juce::dontSendNotification);
            refreshingCycle = true;
            const int storedCycle = proc.storedPadCycleLength (proc.editPattern(), sel);
            padCycleBox.setSelectedId (storedCycle <= 0 ? 1 : storedCycle + 1,
                                       juce::dontSendNotification);
            refreshingCycle = false;
            for (auto& k : padKnobs) k.slider->setValue (k.getter(), juce::dontSendNotification);
            filterBox.setSelectedId (proc.pad (sel).filterType + 1, juce::dontSendNotification);
            for (auto& t : togState) t.first->setToggleState (t.second(), juce::dontSendNotification);
            refreshStepInspector();
            repaint();
        }

        void refreshStepInspector()
        {
            selectedStep = juce::jlimit (0, editSteps() - 1, selectedStep);
            const auto& st = proc.step (sel, selectedStep);
            refreshingStep = true;
            probabilityKnob.setValue ((double) st.probability, juce::dontSendNotification);
            ratchetKnob.setValue ((double) st.ratchet, juce::dontSendNotification);
            nudgeKnob.setValue ((double) st.nudge, juce::dontSendNotification);
            pitchKnob.setValue ((double) st.pitch, juce::dontSendNotification);
            refreshingStep = false;
            stepOnButton.setButtonText (st.on ? "Turn off" : "Turn on");
            refreshLockInspector();
            repaint (inspectorArea);
        }

        dsp::StepLockTarget selectedLockTarget() const noexcept
        {
            return (dsp::StepLockTarget) juce::jlimit (0, 3, lockTargetBox.getSelectedId() - 1);
        }

        void seedLockFromPad (dsp::StepLocks& locks, dsp::StepLockTarget target) const
        {
            const auto& pd = proc.pad (sel);
            switch (target)
            {
                case dsp::StepLockTarget::gain:
                    locks.gainDeciDb = (std::int16_t) juce::jlimit (-240, 120,
                        (int) std::round (pd.gainDb * 10.0f));
                    break;
                case dsp::StepLockTarget::pan:
                    locks.panPercent = (std::int8_t) juce::jlimit (-100, 100,
                        (int) std::round (pd.pan * 100.0f));
                    break;
                case dsp::StepLockTarget::cutoff:
                    locks.cutoffHz = (std::uint16_t) juce::jlimit (20, 20000,
                        (int) std::round (pd.cutoff));
                    break;
                case dsp::StepLockTarget::resonance:
                    locks.resonancePercent = (std::uint8_t) juce::jlimit (0, 100,
                        (int) std::round (pd.reso * 100.0f));
                    break;
            }
        }

        double selectedLockValue (const dsp::StepLocks& locks) const noexcept
        {
            switch (selectedLockTarget())
            {
                case dsp::StepLockTarget::gain:      return (double) locks.gainDeciDb * 0.1;
                case dsp::StepLockTarget::pan:       return (double) locks.panPercent;
                case dsp::StepLockTarget::cutoff:    return (double) locks.cutoffHz;
                case dsp::StepLockTarget::resonance: return (double) locks.resonancePercent;
            }
            return 0.0;
        }

        void setSelectedLockValue (double value)
        {
            auto& locks = proc.step (sel,
                juce::jlimit (0, editSteps() - 1, selectedStep)).locks;
            switch (selectedLockTarget())
            {
                case dsp::StepLockTarget::gain:
                    locks.gainDeciDb = (std::int16_t) juce::jlimit (-240, 120,
                        (int) std::round (value * 10.0));
                    break;
                case dsp::StepLockTarget::pan:
                    locks.panPercent = (std::int8_t) juce::jlimit (-100, 100,
                        (int) std::round (value));
                    break;
                case dsp::StepLockTarget::cutoff:
                    locks.cutoffHz = (std::uint16_t) juce::jlimit (20, 20000,
                        (int) std::round (value));
                    break;
                case dsp::StepLockTarget::resonance:
                    locks.resonancePercent = (std::uint8_t) juce::jlimit (0, 100,
                        (int) std::round (value));
                    break;
            }
        }

        void refreshLockInspector()
        {
            const auto& locks = proc.step (sel,
                juce::jlimit (0, editSteps() - 1, selectedStep)).locks;
            const auto target = selectedLockTarget();
            refreshingStep = true;
            lockValueKnob.setSkewFactor (1.0);
            switch (target)
            {
                case dsp::StepLockTarget::gain:
                    lockValueKnob.setRange (-24.0, 12.0, 0.1);
                    lockValueKnob.setTextValueSuffix (" dB");
                    break;
                case dsp::StepLockTarget::pan:
                    lockValueKnob.setRange (-100.0, 100.0, 1.0);
                    lockValueKnob.setTextValueSuffix ("%");
                    break;
                case dsp::StepLockTarget::cutoff:
                    lockValueKnob.setRange (20.0, 20000.0, 1.0);
                    lockValueKnob.setSkewFactorFromMidPoint (2000.0);
                    lockValueKnob.setTextValueSuffix (" Hz");
                    break;
                case dsp::StepLockTarget::resonance:
                    lockValueKnob.setRange (0.0, 100.0, 1.0);
                    lockValueKnob.setTextValueSuffix ("%");
                    break;
            }
            lockValueKnob.setValue (selectedLockValue (locks), juce::dontSendNotification);
            const bool enabled = locks.enabled (target);
            lockToggle.setToggleState (enabled, juce::dontSendNotification);
            lockValueKnob.setEnabled (enabled);
            const bool filterTarget = target == dsp::StepLockTarget::cutoff
                                   || target == dsp::StepLockTarget::resonance;
            lockValueKnob.setTooltip (filterTarget && proc.pad (sel).filterType == 0
                ? "Choose LP, HP or BP on the pad to hear this per-hit filter lock"
                : "Locked value for the selected target and sequencer step");
            clearLocksButton.setEnabled (locks.mask != 0);
            refreshingStep = false;
            repaint (inspectorArea);
        }

        void chooseFile()
        {
            chooser = std::make_unique<juce::FileChooser> ("Load a sample for pad " + juce::String (sel + 1),
                juce::File::getSpecialLocation (juce::File::userMusicDirectory), proc.formats.getWildcardForAllFormats());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<BeatsEditor> (this)] (const juce::FileChooser& fc)
                {
                    if (safe != nullptr && fc.getResult().existsAsFile())
                        safe->proc.loadPadSample (safe->sel, fc.getResult());
                });
        }

        void chopFile()
        {
            chooser = std::make_unique<juce::FileChooser> ("Chop a loop across pads (from the selected pad)",
                juce::File::getSpecialLocation (juce::File::userMusicDirectory), proc.formats.getWildcardForAllFormats());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<BeatsEditor> (this)] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr || ! fc.getResult().existsAsFile()) return;
                    const int slices = juce::jmax (1, safe->slicesBox.getText().getIntValue());
                    safe->proc.chopSample (fc.getResult(), slices, safe->transientButton.getToggleState(), safe->sel);
                    safe->refresh();
                });
        }

        void editStep (const juce::MouseEvent& e, bool down)
        {
            // A drag keeps the step it started on, so its velocity can be
            // set anywhere up and down that step's own cell.
            const int s = down ? stepAt (e.getPosition()) : dragStep;
            if (s < 0 || s >= editSteps()) { dragStep = -1; return; }
            const auto cell = stepCell (s);
            const int vel = juce::jlimit (8, 127, (int) ((cell.getBottom() - (float) e.y) / cell.getHeight() * 127.0f));

            if (down)
            {
                selectedStep = s;
                auto& st = proc.step (sel, s);
                if (e.mods.isPopupMenu())
                {
                    st = BeatStep {};
                    dragStep = -1;
                }
                else
                {
                    st.on = true;
                    st.vel = (juce::uint8) vel;
                    dragStep = s;
                }
                refreshStepInspector();
            }
            else if (dragStep == s)
            {
                proc.step (sel, s).vel = (juce::uint8) vel;
            }
            repaint (stepArea);
        }

        // The step grid. A pattern with more steps than fit side by side at
        // a full-size width wraps onto more rows, so a step is never narrower
        // than pui::knobgrid::control.
        int stepRows() const
        {
            const int mostPerRow = juce::jmax (1, stepArea.getWidth() / pui::knobgrid::control);
            return (editSteps() + mostPerRow - 1) / mostPerRow;
        }
        int stepsPerRow() const   { return (editSteps() + stepRows() - 1) / stepRows(); }

        juce::Rectangle<float> stepCell (int step) const
        {
            const int perRow = stepsPerRow();
            const float width = (float) stepArea.getWidth() / (float) perRow;
            const float height = (float) stepArea.getHeight() / (float) stepRows();
            return { (float) stepArea.getX() + (float) (step % perRow) * width,
                     (float) stepArea.getY() + (float) (step / perRow) * height, width, height };
        }

        // The step under a point, or -1.
        int stepAt (juce::Point<int> point) const
        {
            if (! stepArea.contains (point)) return -1;
            const int perRow = stepsPerRow(), rows = stepRows();
            const int column = juce::jlimit (0, perRow - 1, (point.x - stepArea.getX()) * perRow / stepArea.getWidth());
            const int row = juce::jlimit (0, rows - 1, (point.y - stepArea.getY()) * rows / stepArea.getHeight());
            const int step = row * perRow + column;
            return step < editSteps() ? step : -1;
        }

        // A new Beats has an empty pattern, so Play is silent until a step is
        // added. Say how, on the grid itself, while this pad has none.
        void paintEmptyPatternHint (juce::Graphics& g)
        {
            const int n = editSteps();
            for (int s = 0; s < n; ++s)
                if (proc.step (sel, s).on)
                    return;
            auto note = stepArea.reduced (8, 0).withSizeKeepingCentre (juce::jmin (stepArea.getWidth() - 16, 520), 24);
            g.setColour (pui::bg0.withAlpha (0.82f));
            g.fillRoundedRectangle (note.toFloat(), 5.0f);
            g.setColour (pui::text.withAlpha (0.9f));
            g.setFont (juce::FontOptions (12.0f));
            g.drawFittedText ("Click a step to add a hit for this pad (drag up or down for how hard), then press Play.",
                              note.reduced (8, 0), juce::Justification::centred, 1);
        }

        void paintSteps (juce::Graphics& g)
        {
            pui::displayPanel (g, stepArea.toFloat(), 5.0f);

            const int n = editSteps();
            const int spb = proc.stepsPerBeat();
            const int playing = proc.editPattern() == proc.playPattern()
                                  ? proc.uiPadStepNow (sel) : -1;
            for (int s = 0; s < n; ++s)
            {
                const auto slot = stepCell (s);
                const float x = slot.getX(), cw = slot.getWidth();
                const float top = slot.getY() + 3.0f, bot = slot.getBottom() - 3.0f, h = bot - top;
                juce::Rectangle<float> cell (x + 1.0f, top, cw - 2.0f, h);

                // Beat-group shading.
                g.setColour ((s / spb) % 2 == 1 ? pui::panelHi.withAlpha (0.76f)
                                                : pui::panel.withAlpha (0.82f));
                g.fillRoundedRectangle (cell, 2.0f);
                if (s % spb == 0) { g.setColour (pui::line.withAlpha (0.72f)); g.fillRect (x, top, 1.5f, h); }

                auto& st = proc.step (sel, s);
                if (st.on)
                {
                    const float vh = (float) st.vel / 127.0f * h;
                    juce::Rectangle<float> bar (cell.getX() + 1.0f, bot - vh, cell.getWidth() - 2.0f, vh);
                    const float probability = (float) st.probability / 100.0f;
                    g.setColour ((s == playing ? accent2 : accent)
                                     .withAlpha (0.24f + probability * 0.66f));
                    g.fillRoundedRectangle (bar, 2.0f);

                    const int ratchets = juce::jlimit (1, 8, (int) st.ratchet);
                    if (ratchets > 1 && bar.getWidth() > 4.0f)
                    {
                        g.setColour (bg.withAlpha (0.72f));
                        for (int r = 1; r < ratchets; ++r)
                        {
                            const float rx = bar.getX() + bar.getWidth()
                                * (float) r / (float) ratchets;
                            g.drawVerticalLine ((int) rx, bar.getY() + 2.0f,
                                                bar.getBottom() - 2.0f);
                        }
                    }

                    if (st.probability < 100)
                    {
                        auto chance = bar.removeFromBottom (2.0f);
                        chance.setWidth (chance.getWidth() * probability);
                        g.setColour (pui::text.withAlpha (0.75f));
                        g.fillRect (chance);
                    }
                    if (st.nudge != 0)
                    {
                        const float marker = cell.getCentreX()
                            + (float) st.nudge * 0.009f * cell.getWidth();
                        g.setColour (pui::warn);
                        g.drawLine (marker, cell.getY() + 2.0f, marker,
                                    cell.getY() + 8.0f, 1.5f);
                    }
                    if (st.pitch != 0 && cell.getWidth() >= 24.0f)
                    {
                        g.setColour (text.withAlpha (0.88f));
                        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                        g.drawText ((st.pitch > 0 ? "+" : "") + juce::String ((int) st.pitch),
                                    cell.toNearestInt().removeFromTop (14),
                                    juce::Justification::centred);
                    }
                }
                if (st.locks.mask != 0)
                {
                    float lockX = cell.getX() + 3.0f;
                    g.setColour (lockAccent.withAlpha (st.on ? 0.95f : 0.48f));
                    for (int bit = 0; bit < 4; ++bit)
                        if ((st.locks.mask & (1u << bit)) != 0)
                        {
                            g.fillRoundedRectangle (lockX, cell.getY() + 2.0f,
                                                    2.5f, 4.0f, 1.0f);
                            lockX += 3.5f;
                        }
                }
                if (s == selectedStep)
                {
                    g.setColour (accent.withAlpha (0.72f));
                    g.drawRoundedRectangle (cell.reduced (0.5f), 2.0f, 1.3f);
                }
                if (s == playing)
                {
                    g.setColour (accent2.withAlpha (0.5f));
                    g.drawRect (cell, 1.5f);
                }
            }
            g.setColour (pui::line.withAlpha (0.62f)); g.drawRoundedRectangle (stepArea.toFloat(), 5.0f, 1.0f);
        }

        BeatsProcessor& proc;
        juce::OwnedArray<juce::TextButton> padButtons, patternButtons;
        juce::TextButton playButton, recordButton, loadButton, clearButton, songButton, addSongButton, clearSongButton, chopButton, groovesButton;
        juce::ToggleButton transientButton, lockToggle;
        juce::TextButton clearLocksButton, stepOnButton;
        juce::ComboBox slicesBox, lockTargetBox, recordQuantBox, padCycleBox;
        std::unique_ptr<APVTS::ButtonAttachment> songAttach;
        juce::ComboBox resoBox, filterBox, layerModeBox, outputBox;
        juce::Slider stepsKnob, swingKnob, levelKnob, rvbKnob, dlyTimeKnob, dlyFbKnob;
        juce::Slider probabilityKnob, ratchetKnob, nudgeKnob, pitchKnob, lockValueKnob;
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> sendLabels;
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> stepLabels;
        juce::Label nameLabel;
        juce::ToggleButton muteButton, soloButton, revButton;
        std::vector<PadKnob> padKnobs;
        juce::Slider* cutoffDial = nullptr;   // owned by `padKnobs`
        juce::Slider* resoDial = nullptr;
        std::vector<std::pair<juce::ToggleButton*, std::function<bool()>>> togState;
        std::vector<std::unique_ptr<APVTS::SliderAttachment>> appAttach;
        std::unique_ptr<APVTS::ComboBoxAttachment> resoAttach;
        std::unique_ptr<APVTS::ButtonAttachment> playAttach;
        std::unique_ptr<APVTS::ButtonAttachment> recordAttach;
        std::unique_ptr<APVTS::ComboBoxAttachment> recordQuantAttach;
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> transportLabels, captions;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::Rectangle<int> inspectorArea, stepArea;
        int sel = 0, dragStep = -1, selectedStep = 0;
        bool refreshingStep = false, refreshingCycle = false;
        int recentRecordedHits = 0, recordPulseFrames = 0;
        float padFlashLevel[kBeatsPads] = {};
        // The pads' names at 12 pt on up to two lines, so "Closed Hat" or
        // "Tambourine" fits a pad whole; every other button as usual.
        struct PadLookAndFeel : pui::ArcKnobLNF
        {
            void drawButtonText (juce::Graphics& g, juce::TextButton& button,
                                 bool highlighted, bool down) override
            {
                if (! button.getProperties().contains ("pad"))
                {
                    LookAndFeel_V4::drawButtonText (g, button, highlighted, down);
                    return;
                }
                g.setFont (juce::FontOptions (12.0f));
                g.setColour (button.findColour (button.getToggleState() ? juce::TextButton::textColourOnId
                                                                         : juce::TextButton::textColourOffId)
                                 .withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.5f));
                g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (3, 4),
                                  juce::Justification::centred, 2, 0.85f);
            }
        };
        PadLookAndFeel lnf;

        const juce::Colour bg { pui::bg0 }, surface { pui::panel }, text { pui::text }, dim { pui::dim };
        const juce::Colour accent { pui::accent }, accent2 { pui::accent2 }, lockAccent { pui::warn };
        const juce::Colour loaded { pui::panelHi }, empty { pui::bg1 };

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BeatsEditor)
    };
}
