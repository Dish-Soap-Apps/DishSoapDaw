#pragma once

#include "DrumMachine.h"
#include "core/WaveEditor.h"
#include "core/PluginUI.h"
#include <array>
#include <vector>

namespace dishsoap
{
    // 4×4 pad grid + a per-pad editor strip. Pads are custom-drawn: each shows a
    // mini-waveform of its sample, the name, a trigger flash, and mute/solo
    // state. Click a pad to select + audition (right-click toggles mute); drag a
    // sample file onto a pad to load it (the target pad highlights while dragging).
    class DrumMachineEditor : public juce::AudioProcessorEditor,
                              public juce::FileDragAndDropTarget,
                              public juce::DragAndDropTarget,   // in-app browser drags ("file:")
                              private juce::ChangeListener,
                              private juce::Timer
    {
    public:
        explicit DrumMachineEditor (DrumMachineProcessor& p)
            : AudioProcessorEditor (p), proc (p)
        {
            setLookAndFeel (&lnf);
            setWantsKeyboardFocus (true);
            setTitle ("Dish Soap DrumMachine performance sampler");
            setDescription ("Sixteen illuminated layered sample pads with velocity, round robin, shaping, sends and routing. "
                            "Use arrow keys to select a pad and Space or Return to play it.");
            proc.addChangeListener (this);

            addAndMakeVisible (loadButton);
            loadButton.setButtonText ("Replace...");
            loadButton.setTooltip ("Replace the selected pad with one sample layer");
            loadButton.onClick = [this] { chooseFile (false); };

            addAndMakeVisible (addLayerButton);
            addLayerButton.setButtonText ("Add layer...");
            addLayerButton.setTooltip ("Add a velocity or round-robin layer (maximum eight)");
            addLayerButton.onClick = [this] { chooseFile (true); };

            addAndMakeVisible (removeLayerButton);
            removeLayerButton.setButtonText ("Remove");
            removeLayerButton.setTooltip ("Remove the selected sample layer");
            removeLayerButton.onClick = [this]
            {
                proc.removePadLayer (sel, selectedLayer);
                selectedLayer = juce::jlimit (0, juce::jmax (0, (int) proc.pad (sel).layers.size() - 1), selectedLayer);
                refresh();
            };

            addAndMakeVisible (splitLayersButton);
            splitLayersButton.setButtonText ("Auto ranges");
            splitLayersButton.setTooltip ("Distribute all layers evenly across MIDI velocities 1 to 127");
            splitLayersButton.onClick = [this]
            {
                proc.rebalancePadVelocityLayers (sel);
                proc.notifyPadEdited();
                refresh();
            };

            addAndMakeVisible (layerModeBox);
            layerModeBox.addItemList ({ "Single", "Velocity", "Round robin", "Velocity + round robin" }, 1);
            layerModeBox.setTooltip ("How this pad chooses among its sample layers");
            layerModeBox.onChange = [this]
            {
                proc.pad (sel).layerMode = layerModeBox.getSelectedId() - 1;
                proc.pad (sel).rrIndex = 0;
                proc.notifyPadEdited();
                refresh();
            };

            addAndMakeVisible (layerBox);
            layerBox.setTooltip ("Layer currently shown in the waveform and velocity-range controls");
            layerBox.onChange = [this]
            {
                selectedLayer = juce::jmax (0, layerBox.getSelectedId() - 1);
                refreshLayer();
            };

            auto velocitySlider = [this] (juce::Slider& slider, const char* name)
            {
                addAndMakeVisible (slider);
                slider.setName (name);
                slider.setRange (1, 127, 1);
                slider.setSliderStyle (juce::Slider::LinearHorizontal);
                slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 36, 20);
                slider.setColour (juce::Slider::trackColourId, accent);
            };
            velocitySlider (velocityLowSlider, "Layer velocity low");
            velocitySlider (velocityHighSlider, "Layer velocity high");
            velocityLowSlider.onValueChange = [this]
            {
                if (auto* layer = currentLayer())
                {
                    layer->velocityLow = (int) velocityLowSlider.getValue();
                    if (layer->velocityHigh < layer->velocityLow)
                        layer->velocityHigh = layer->velocityLow;
                    velocityHighSlider.setValue (layer->velocityHigh, juce::dontSendNotification);
                }
            };
            velocityHighSlider.onValueChange = [this]
            {
                if (auto* layer = currentLayer())
                {
                    layer->velocityHigh = (int) velocityHighSlider.getValue();
                    if (layer->velocityLow > layer->velocityHigh)
                        layer->velocityLow = layer->velocityHigh;
                    velocityLowSlider.setValue (layer->velocityLow, juce::dontSendNotification);
                }
            };
            velocityLowSlider.onDragEnd = velocityHighSlider.onDragEnd = [this]
            {
                proc.pad (sel).rrIndex = 0;
                proc.notifyPadEdited();
                refresh();
            };

            auto setupToggle = [this] (juce::TextButton& b, const char* name, juce::Colour on)
            {
                b.setButtonText (name);
                b.setClickingTogglesState (true);
                b.setColour (juce::TextButton::buttonOnColourId, on);
                b.setColour (juce::TextButton::textColourOnId, bg);
                addAndMakeVisible (b);
            };
            setupToggle (muteButton, "Mute", pui::warn);
            setupToggle (soloButton, "Solo", accent2);
            muteButton.setTooltip ("Silence this pad (right-click a pad to do the same)");
            soloButton.setTooltip ("Hear only the soloed pads");
            muteButton.onClick = [this] { proc.pad (sel).muted = muteButton.getToggleState(); proc.notifyPadEdited(); refresh(); };
            soloButton.onClick = [this] { proc.pad (sel).soloed = soloButton.getToggleState(); proc.notifyPadEdited(); refresh(); };

            addAndMakeVisible (nameLabel);
            nameLabel.setColour (juce::Label::textColourId, text);

            auto knob = [this] (const char* name, float lo, float hi, std::function<float()> getter,
                                std::function<void (float)> setter, float skewMid = 0.0f)
            {
                auto& k = knobs.emplace_back();
                k.name = name;
                k.slider = std::make_unique<juce::Slider> (
                    juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
                k.slider->setRange (lo, hi, 0.001);
                if (skewMid > 0.0f) k.slider->setSkewFactorFromMidPoint (skewMid);
                k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 66, 14);   // room for the unit
                k.slider->setColour (juce::Slider::rotarySliderFillColourId, accent);
                k.slider->setColour (juce::Slider::textBoxTextColourId, dim);
                k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                k.slider->setName (name);
                k.slider->setNumDecimalPlacesToDisplay (
                    hi >= 1000.0f || juce::String (name) == "Choke group" ? 0 : 3);
                k.getter = std::move (getter);
                k.slider->onValueChange = [this, setter, s = k.slider.get()]
                {
                    setter ((float) s->getValue());
                    refreshWaveMarkers();
                    repaint (returnTitleArea);   // the signal-path card shows these settings
                };
                k.slider->onDragEnd = [this] { proc.notifyPadEdited(); };
                addAndMakeVisible (*k.slider);
            };
            knob ("Gain", -24, 12, [this] { return proc.pad (sel).gainDb; }, [this] (float v) { proc.pad (sel).gainDb = v; });
            knob ("Tune", -24, 24, [this] { return proc.pad (sel).tune;   }, [this] (float v) { proc.pad (sel).tune = v; });
            knob ("Pan", -1, 1,    [this] { return proc.pad (sel).pan;    }, [this] (float v) { proc.pad (sel).pan = v; });
            knob ("Attack", 0, 1,  [this] { return proc.pad (sel).attack; }, [this] (float v) { proc.pad (sel).attack = v; });
            knob ("Decay", 0.01f, 4, [this] { return proc.pad (sel).decay; }, [this] (float v) { proc.pad (sel).decay = v; });
            knob ("Cutoff", 20, 20000, [this] { return proc.pad (sel).cutoff; }, [this] (float v) { proc.pad (sel).cutoff = v; }, 2000.0f);
            knob ("Resonance", 0, 1,    [this] { return proc.pad (sel).reso;   }, [this] (float v) { proc.pad (sel).reso = v; });
            knob ("Velocity", 0, 1,  [this] { return proc.pad (sel).velSens; }, [this] (float v) { proc.pad (sel).velSens = v; });
            knob ("Choke group", 0, 4,   [this] { return (float) proc.pad (sel).chokeGroup; },
                                   [this] (float v) { proc.pad (sel).chokeGroup = (int) v; });
            knob ("Drive", 0, 1,   [this] { return proc.pad (sel).drive; },
                                   [this] (float v) { proc.pad (sel).drive = v; });
            knob ("Reverb send", 0, 1, [this] { return proc.pad (sel).revSend; },
                                    [this] (float v) { proc.pad (sel).revSend = v; });
            knob ("Delay send", 0, 1, [this] { return proc.pad (sel).delSend; },
                                    [this] (float v) { proc.pad (sel).delSend = v; });

            // What each number is, as startPad() and the pad chain use it:
            // Gain in dB, Tune in semitones, Attack and Decay in seconds,
            // Cutoff in Hz; Resonance, Velocity, Drive and the sends are amounts of
            // the whole. Choke is a group number (0 = none).
            {
                auto dial = [this] (const char* name) -> juce::Slider&
                {
                    for (auto& k : knobs)
                        if (k.name == name) return *k.slider;
                    jassertfalse;
                    return *knobs.front().slider;
                };
                dial ("Gain").setNumDecimalPlacesToDisplay (1);
                pui::showUnit (dial ("Gain"), " dB");
                dial ("Tune").setNumDecimalPlacesToDisplay (2);
                pui::showUnit (dial ("Tune"), " st");
                pui::showUnit (dial ("Attack"), " s");
                pui::showUnit (dial ("Decay"), " s");
                pui::showAsFrequency (dial ("Cutoff"));
                for (auto* name : { "Resonance", "Velocity", "Drive", "Reverb send", "Delay send" })
                    pui::showAsPercent (dial (name));

                // The pad's group is the whole number below the dial's value.
                dial ("Choke group").textFromValueFunction = [] (double value) { return juce::String ((int) value); };
                dial ("Choke group").updateText();
                dial ("Choke group").setTooltip ("A hit on this pad cuts off any other pad in the same group (0 = none)");
                dial ("Velocity").setTooltip ("How much harder hits play louder: 0% plays every hit at full level");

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
                decayDial = &dial ("Decay");
                cutoffDial->setTooltip ("Filter cutoff. Only used while the pad's filter is low-pass, high-pass or band-pass.");
                resoDial->setTooltip ("Filter resonance. Only used while the pad's filter is low-pass, high-pass or band-pass.");
                decayDial->setTooltip ("How long the pad takes to fade out. Not used while Hold is on.");
            }

            auto globalKnob = [this] (juce::Slider& slider, const char* name, const char* parameter)
            {
                slider.setName (name);
                slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 14);
                slider.setColour (juce::Slider::rotarySliderFillColourId, accent2);
                slider.setColour (juce::Slider::textBoxTextColourId, dim);
                slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                addAndMakeVisible (slider);
                globalAttachments.push_back (
                    std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                        proc.apvts, parameter, slider));
            };
            globalKnob (reverbDecayKnob, "Reverb decay", "revdecay");
            globalKnob (delayTimeKnob, "Delay time", "delaytime");
            globalKnob (delayFeedbackKnob, "Delay feedback", "delayfeedback");
            // The kit's overall level: the parameter was there and applied,
            // with nothing in the editor to set it.
            globalKnob (levelKnob, "Kit level", "level");
            levelKnob.setTextValueSuffix (" dB");
            // The shared returns: the reverb's decay and the delay's feedback
            // are amounts of the whole, the delay time is in milliseconds.
            pui::showAsPercent (reverbDecayKnob);
            pui::showUnit (delayTimeKnob, " ms");
            pui::showAsPercent (delayFeedbackKnob);
            reverbDecayKnob.setTooltip ("Length of the shared reverb. Only heard while a pad's Reverb send is up.");
            delayTimeKnob.setTooltip ("Time between the shared delay's echoes. Only heard while a pad's Delay send is up.");
            delayFeedbackKnob.setTooltip ("How much of each echo is fed back. Only heard while a pad's Delay send is up.");

            addAndMakeVisible (filterBox);
            filterBox.addItemList ({ "Off", "Low-pass", "High-pass", "Band-pass" }, 1);
            filterBox.setTooltip ("The pad's own filter, shaped by Cutoff and Resonance");
            filterBox.setColour (juce::ComboBox::backgroundColourId, loaded);
            filterBox.setColour (juce::ComboBox::textColourId, text);
            filterBox.onChange = [this] { proc.pad (sel).filterType = filterBox.getSelectedId() - 1; proc.notifyPadEdited(); };

            addAndMakeVisible (outputBox);
            outputBox.addItem ("Main", 1);
            for (int bus = 1; bus < kNumPads; ++bus)
                outputBox.addItem ("Out " + juce::String (bus + 1), bus + 1);
            outputBox.setColour (juce::ComboBox::backgroundColourId, loaded);
            outputBox.setColour (juce::ComboBox::textColourId, text);
            outputBox.setTooltip ("Pad output bus. Add the matching mixer track from the instrument's menu in Dish Soap.");
            outputBox.onChange = [this]
            {
                proc.pad (sel).outputBus = outputBox.getSelectedId() - 1;
                proc.notifyPadEdited();
            };

            addAndMakeVisible (reverseButton);
            reverseButton.setButtonText ("Reverse");
            reverseButton.setClickingTogglesState (true);
            reverseButton.setTooltip ("Play the selected pad sample backwards");
            reverseButton.onClick = [this]
            {
                proc.pad (sel).reverse = reverseButton.getToggleState();
                refreshWaveMarkers();   // the envelope now runs from the end marker backwards
                proc.notifyPadEdited();
            };

            addAndMakeVisible (holdButton);
            holdButton.setButtonText ("Hold");
            holdButton.setClickingTogglesState (true);
            holdButton.setTooltip ("Play the whole sample at full level and ignore Decay "
                                   "(for chopped loop slices and long samples)");
            holdButton.onClick = [this]
            {
                proc.pad (sel).hold = holdButton.getToggleState();
                proc.notifyPadEdited();
                refresh();
            };

            addAndMakeVisible (waveEditor);
            // The waveform also zooms with Ctrl + wheel; these are for a
            // pointer with no wheel.
            zoomInButton.setButtonText ("+");
            zoomInButton.setTitle ("Zoom the waveform in");
            zoomInButton.setTooltip ("Zoom the waveform in, around the place last pressed");
            zoomInButton.onClick = [this] { waveEditor.zoomBy (0.5); };
            addAndMakeVisible (zoomInButton);
            zoomOutButton.setButtonText ("-");
            zoomOutButton.setTitle ("Zoom the waveform out");
            zoomOutButton.setTooltip ("Zoom the waveform out");
            zoomOutButton.onClick = [this] { waveEditor.zoomBy (2.0); };
            addAndMakeVisible (zoomOutButton);
            waveEditor.setEnvMax (4.0f);
            waveEditor.setEnvelopeTimeLimits (1.0f, 4.0f);
            waveEditor.setEnvelopeHandlesEditable (true, true, false);
            waveEditor.onStartChanged = [this] (double v) { proc.pad (sel).start01 = (float) v; };
            waveEditor.onEndChanged   = [this] (double v) { proc.pad (sel).end01   = (float) v; };
            waveEditor.onAttackChanged = [this] (float value)
            { proc.pad (sel).attack = juce::jlimit (0.0f, 1.0f, value); };
            waveEditor.onDecayChanged = [this] (float value)
            { proc.pad (sel).decay = juce::jlimit (0.01f, 4.0f, value); };
            waveEditor.onEnvelopeDragEnded = [this] (WaveEditor::EnvelopeParameter)
            {
                proc.notifyPadEdited();
                refresh();
            };

            buildAllThumbs();
            select (0);
            for (auto* button : { &zoomInButton, &zoomOutButton, &loadButton, &addLayerButton, &removeLayerButton,
                                  &splitLayersButton, &reverseButton, &holdButton })
            {
                button->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff283248));
                button->setColour (juce::TextButton::textColourOffId, pui::text);
            }
            reverseButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffFF7D9C));
            holdButton.setColour (juce::TextButton::buttonOnColourId, accent2);
            holdButton.setColour (juce::TextButton::textColourOnId, bg);
            setSize (980, 844);
            startTimerHz (30);
        }

        ~DrumMachineEditor() override
        {
            stopTimer();
            proc.removeChangeListener (this);
            setLookAndFeel (nullptr);
        }

        void changeListenerCallback (juce::ChangeBroadcaster*) override { buildAllThumbs(); refresh(); }

        void timerCallback() override
        {
            bool any = false;
            for (int i = 0; i < kNumPads; ++i)
            {
                const float t = proc.consumeFlash (i);
                padFlashLevel[i] = juce::jmax (padFlashLevel[i] * 0.75f, t);
                if (padFlashLevel[i] < 0.02f) padFlashLevel[i] = 0.0f; else any = true;
            }
            if (any) repaint (padDeckArea);
            updateActiveControls();

            // The signal-path card's level read-out: each pad's own output
            // peak from the processor, held and let fall so it can be read.
            for (int i = 0; i < kNumPads; ++i)
                padLevel[i] = juce::jmax (proc.consumePadPeak (i), padLevel[i] * 0.84f);
            const int shownNow = levelToShow (padLevel[sel]);
            if (shownNow != shownLevelDb)
            {
                shownLevelDb = shownNow;
                repaint (returnTitleArea);
            }
        }

        // A pad level as whole dB, or silentDb when there is nothing to read.
        static constexpr int silentDb = -1000;
        static int levelToShow (float gain)
        {
            return gain > 0.001f ? juce::roundToInt (juce::Decibels::gainToDecibels (gain)) : silentDb;
        }

        // A dial the processor ignores right now is disabled and faded: the
        // pad's Cutoff and Reso with No Filter, its Decay with Hold on
        // (startPad), and a shared return with every pad's send to it at zero
        // (nothing reaches it, so it has nothing to shape).
        void updateActiveControls()
        {
            const auto& selected = proc.pad (sel);
            if (cutoffDial != nullptr) pui::setActive (*cutoffDial, selected.filterType > 0);
            if (resoDial != nullptr)   pui::setActive (*resoDial, selected.filterType > 0);
            if (decayDial != nullptr)  pui::setActive (*decayDial, ! selected.hold);

            bool reverbFed = false, delayFed = false;
            for (int i = 0; i < kNumPads; ++i)
            {
                reverbFed = reverbFed || proc.pad (i).revSend > 0.0001f;
                delayFed = delayFed || proc.pad (i).delSend > 0.0001f;
            }
            pui::setActive (reverbDecayKnob, reverbFed);
            pui::setActive (delayTimeKnob, delayFed);
            pui::setActive (delayFeedbackKnob, delayFed);
        }

        // ── Pad interaction ───────────────────────────────────────────────────
        void mouseDown (const juce::MouseEvent& e) override
        {
            const int p = padAt (e.getPosition());
            if (p < 0) return;
            grabKeyboardFocus();
            if (e.mods.isRightButtonDown() || e.mods.isPopupMenu())
            {
                proc.pad (p).muted = ! proc.pad (p).muted;
                if (p == sel) muteButton.setToggleState (proc.pad (p).muted, juce::dontSendNotification);
                proc.notifyPadEdited();
                refresh();
            }
            else { select (p); proc.triggerPad (p, 0.95f); }
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            int next = sel;
            if (key.getKeyCode() == juce::KeyPress::leftKey && sel % 4 > 0) --next;
            else if (key.getKeyCode() == juce::KeyPress::rightKey && sel % 4 < 3) ++next;
            else if (key.getKeyCode() == juce::KeyPress::upKey && sel < 12) next += 4;
            else if (key.getKeyCode() == juce::KeyPress::downKey && sel >= 4) next -= 4;
            else if (key == juce::KeyPress::spaceKey || key == juce::KeyPress::returnKey)
            {
                proc.triggerPad (sel, 0.95f);
                return true;
            }
            else
                return false;

            if (next != sel)
            {
                select (next);
                if (auto* handler = getAccessibilityHandler())
                    handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
            }
            return true;
        }

        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            struct Value final : juce::AccessibilityTextValueInterface
            {
                explicit Value (DrumMachineEditor& editorToUse) : editor (editorToUse) {}
                bool isReadOnly() const override { return true; }
                juce::String getCurrentValueAsString() const override
                {
                    const auto& pad = editor.proc.pad (editor.sel);
                    return "Pad " + juce::String (editor.sel + 1) + ", " + padDisplayName (pad.name)
                        + ", MIDI " + juce::MidiMessage::getMidiNoteName (pad.note, true, true, 3)
                        + ", " + juce::String ((int) pad.layers.size()) + " layers"
                        + (pad.muted ? ", muted" : "") + (pad.soloed ? ", soloed" : "");
                }
                void setValueAsString (const juce::String&) override {}
                DrumMachineEditor& editor;
            };

            juce::AccessibilityActions actions;
            actions.addAction (juce::AccessibilityActionType::focus,
                               [this] { grabKeyboardFocus(); });
            actions.addAction (juce::AccessibilityActionType::press,
                               [this] { proc.triggerPad (sel, 0.95f); });
            return std::make_unique<juce::AccessibilityHandler> (
                *this, juce::AccessibilityRole::group, std::move (actions),
                juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
        }

        // ── File drag-and-drop (with target highlight) ────────────────────────
        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            return files.size() == 1
                && proc.formats.getWildcardForAllFormats().containsIgnoreCase (juce::File (files[0]).getFileExtension());
        }
        void fileDragEnter (const juce::StringArray&, int x, int y) override { dragPad = padAt ({ x, y }); repaint (gridArea); }
        void fileDragMove  (const juce::StringArray&, int x, int y) override { const int p = padAt ({ x, y }); if (p != dragPad) { dragPad = p; repaint (gridArea); } }
        void fileDragExit  (const juce::StringArray&) override { dragPad = -1; repaint (gridArea); }
        void filesDropped (const juce::StringArray& files, int x, int y) override
        {
            dragPad = -1;
            if (files.size() != 1) return;
            const int target = padAt ({ x, y }) >= 0 ? padAt ({ x, y }) : sel;
            select (target);
            proc.loadPadSample (target, juce::File (files[0]));
        }

        // Same, for the host's in-app sound browser (JUCE-internal "file:" drag).
        bool isInterestedInDragSource (const juce::DragAndDropTarget::SourceDetails& d) override
        {
            const auto p = d.description.toString();
            return p.startsWith ("file:")
                && proc.formats.getWildcardForAllFormats()
                       .containsIgnoreCase (juce::File (p.substring (5)).getFileExtension());
        }
        void itemDragEnter (const juce::DragAndDropTarget::SourceDetails& d) override
        { dragPad = padAt (d.localPosition.toInt()); repaint (gridArea); }
        void itemDragMove  (const juce::DragAndDropTarget::SourceDetails& d) override
        { const int p = padAt (d.localPosition.toInt()); if (p != dragPad) { dragPad = p; repaint (gridArea); } }
        void itemDragExit  (const juce::DragAndDropTarget::SourceDetails&) override
        { dragPad = -1; repaint (gridArea); }
        void itemDropped (const juce::DragAndDropTarget::SourceDetails& d) override
        {
            dragPad = -1;
            const auto pth = d.description.toString();
            if (! pth.startsWith ("file:")) return;
            const auto pos = d.localPosition.toInt();
            const int target = padAt (pos) >= 0 ? padAt (pos) : sel;
            select (target);
            proc.loadPadSample (target, juce::File (pth.substring (5)));
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (accent2); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg);      g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("DrumMachine", 38, 0, 260, 38, juce::Justification::centredLeft);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 16-PAD PERFORMANCE SAMPLER"),
                        0, 0, getWidth() - 16, 38, juce::Justification::centredRight);

            pui::card (g, padDeckArea.toFloat());
            pui::card (g, wavePanelArea.toFloat());
            pui::card (g, layerPanelArea.toFloat());
            pui::card (g, selectorPanelArea.toFloat());
            pui::card (g, knobPanelArea.toFloat());
            pui::card (g, returnPanelArea.toFloat());
            panelHeading (g, padDeckArea, "PERFORMANCE PADS  |  MIDI C1-D#2  |  DROP SAMPLES TO LOAD");
            panelHeading (g, wavePanelArea, "SELECTED SAMPLE");
            if (proc.pad (sel).hasSample())
            {
                // What the waveform display's colours mean. The envelope is in
                // the sample's own time at this pad's Tune; the top of the
                // display is full level.
                auto key = juce::Rectangle<int> (wavePanelArea.getX() + 150, wavePanelArea.getY() + 4,
                                                 wavePanelArea.getWidth() - 162, 16);
                pui::legendKey (g, key, pui::before, "Sample");
                pui::legendKey (g, key, pui::after, "After the envelope");
                pui::legendKey (g, key, pui::setPoint,
                                proc.pad (sel).hold ? "Envelope: A attack, then held at full level (Hold)"
                                                    : "Envelope: A attack, D decay, in the sample's time at this Tune");
            }
            panelHeading (g, selectorPanelArea, "PAD CHANNEL");
            panelHeading (g, knobPanelArea, "PAD SHAPING");

            const bool solo = proc.anySolo();
            for (int i = 0; i < kNumPads; ++i) paintPad (g, i, solo);

            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            for (auto& k : knobs) g.drawText (k.name, k.labelArea, juce::Justification::centred);
            g.setColour (pui::accent2); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("SAMPLE LAYERS OF THIS PAD", layerTitleArea, juce::Justification::centredLeft);
            paintSignalPath (g, returnTitleArea);
            g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
            for (auto& c : captions) g.drawText (c.second, c.first, juce::Justification::centredLeft);
            g.drawText ("REVERB DECAY", reverbLabelArea, juce::Justification::centred);
            g.drawText ("DELAY TIME", delayTimeLabelArea, juce::Justification::centred);
            g.drawText ("DELAY FEEDBACK", delayFeedbackLabelArea, juce::Justification::centred);
            g.drawText ("KIT LEVEL", levelLabelArea, juce::Justification::centred);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            r.removeFromTop (30);
            padDeckArea = r.removeFromTop (314);
            gridArea = padDeckArea.reduced (6).withTrimmedTop (20);
            const int pw = gridArea.getWidth() / 4, ph = gridArea.getHeight() / 4;
            for (int i = 0; i < kNumPads; ++i)
            {
                const int col = i % 4, row = 3 - i / 4;   // bottom-left = pad 0 (MPC)
                padRects[(size_t) i] = juce::Rectangle<int> (gridArea.getX() + col * pw, gridArea.getY() + row * ph, pw, ph).reduced (3);
            }

            r.removeFromTop (6);
            wavePanelArea = r.removeFromTop (126);
            auto waveArea = wavePanelArea.reduced (5).withTrimmedTop (18);
            auto zoomColumn = waveArea.removeFromRight (44).withTrimmedLeft (6);
            zoomInButton.setBounds (zoomColumn.removeFromTop (pui::knobgrid::control));
            zoomColumn.removeFromTop (4);
            zoomOutButton.setBounds (zoomColumn.removeFromTop (pui::knobgrid::control));
            waveEditor.setBounds (waveArea);

            captions.clear();
            // A caption sits just above what it names.
            auto caption = [this] (juce::Component& over, const char* name, int width = 0)
            {
                const auto b = over.getBounds();
                captions.push_back ({ { b.getX() + 2, b.getY() - 13, width > 0 ? width : b.getWidth(), 12 }, name });
            };

            r.removeFromTop (6);
            layerPanelArea = r.removeFromTop (66 + 12);
            auto layers = layerPanelArea.reduced (5);
            layerTitleArea = layers.removeFromTop (14).withTrimmedLeft (6);
            layers.removeFromTop (13);                       // the captions
            auto layerControls = layers.removeFromTop (pui::knobgrid::control);
            layerModeBox.setBounds (layerControls.removeFromLeft (150));
            caption (layerModeBox, "Layer mode");
            layerControls.removeFromLeft (6);
            layerBox.setBounds (layerControls.removeFromLeft (190));
            caption (layerBox, "Layer shown (velocity range)");
            layerControls.removeFromLeft (6);
            addLayerButton.setBounds (layerControls.removeFromLeft (82));
            layerControls.removeFromLeft (4);
            removeLayerButton.setBounds (layerControls.removeFromLeft (66));
            layerControls.removeFromLeft (4);
            splitLayersButton.setBounds (layerControls.removeFromLeft (92));
            layerControls.removeFromLeft (12);
            velocityLowSlider.setBounds (layerControls.removeFromLeft ((layerControls.getWidth() - 12) / 2));
            caption (velocityLowSlider, "Lowest velocity of this layer");
            layerControls.removeFromLeft (12);
            velocityHighSlider.setBounds (layerControls);
            caption (velocityHighSlider, "Highest velocity of this layer");

            r.removeFromTop (5);
            selectorPanelArea = r.removeFromTop (58);
            auto top = selectorPanelArea.reduced (5).withTrimmedTop (12);
            loadButton.setBounds (top.removeFromLeft (78));
            top.removeFromLeft (6);
            muteButton.setBounds (top.removeFromLeft (60));
            top.removeFromLeft (4);
            soloButton.setBounds (top.removeFromLeft (60));
            top.removeFromLeft (8);
            reverseButton.setBounds (top.removeFromRight (76));
            top.removeFromRight (6);
            holdButton.setBounds (top.removeFromRight (56));
            top.removeFromRight (6);
            filterBox.setBounds (top.removeFromRight (110));
            caption (filterBox, "Filter");
            top.removeFromRight (8);
            outputBox.setBounds (top.removeFromRight (82));
            caption (outputBox, "Output");
            top.removeFromRight (8);
            nameLabel.setBounds (top);

            r.removeFromTop (6);
            knobPanelArea = r.removeFromTop (104);
            auto padKnobArea = knobPanelArea.reduced (5).withTrimmedTop (15);
            const int kw = padKnobArea.getWidth() / (int) knobs.size();
            for (auto& k : knobs)
            {
                auto cell = padKnobArea.removeFromLeft (kw);
                k.labelArea = cell.removeFromTop (14);
                k.slider->setBounds (cell.reduced (3));
            }

            r.removeFromTop (3);
            returnPanelArea = r.removeFromTop (82);
            auto returns = returnPanelArea.reduced (4).withTrimmedTop (2);
            returnTitleArea = returns.removeFromLeft (returns.getWidth() - 4 * 92).reduced (4, 0);
            auto returnKnob = returns.removeFromLeft (92);
            reverbLabelArea = returnKnob.removeFromTop (13);
            reverbDecayKnob.setBounds (returnKnob.reduced (4, 0));
            returnKnob = returns.removeFromLeft (92);
            delayTimeLabelArea = returnKnob.removeFromTop (13);
            delayTimeKnob.setBounds (returnKnob.reduced (4, 0));
            returnKnob = returns.removeFromLeft (92);
            delayFeedbackLabelArea = returnKnob.removeFromTop (13);
            delayFeedbackKnob.setBounds (returnKnob.reduced (4, 0));
            returnKnob = returns.removeFromLeft (92);
            levelLabelArea = returnKnob.removeFromTop (13);
            levelKnob.setBounds (returnKnob.reduced (4, 0));
        }

    private:
        struct Knob { juce::String name; juce::Rectangle<int> labelArea;
            std::unique_ptr<juce::Slider> slider; std::function<float()> getter; };

        int padAt (juce::Point<int> pt) const
        {
            for (int i = 0; i < kNumPads; ++i) if (padRects[(size_t) i].contains (pt)) return i;
            return -1;
        }

        void buildAllThumbs() { for (int i = 0; i < kNumPads; ++i) buildThumb (i); }
        void buildThumb (int i)
        {
            auto& t = thumbs[(size_t) i]; t.clear();
            const auto& layers = proc.pad (i).layers;
            auto s = layers.empty() ? std::shared_ptr<const juce::AudioBuffer<float>>()
                                    : layers.front().sample;
            if (s == nullptr || s->getNumSamples() < 2) return;
            const int N = 96, len = s->getNumSamples(), nch = s->getNumChannels();
            t.reserve (N);
            for (int k = 0; k < N; ++k)
            {
                const int a = (int) ((juce::int64) k * len / N), b = (int) ((juce::int64) (k + 1) * len / N);
                float pk = 0.0f;
                for (int j = a; j < b; ++j) for (int c = 0; c < nch; ++c) pk = juce::jmax (pk, std::abs (s->getSample (c, j)));
                t.push_back (pk);
            }
            // The pad shows the sound's shape, so each outline fills its
            // well whatever the sample's level (the big display is to scale).
            const float loudest = *std::max_element (t.begin(), t.end());
            if (loudest > 1.0e-5f)
                for (auto& peak : t) peak /= loudest;
        }

        void paintPad (juce::Graphics& g, int i, bool solo)
        {
            auto r = padRects[(size_t) i].toFloat();
            auto& pd = proc.pad (i);
            const bool loadedPad = pd.hasSample();

            static const std::array<juce::Colour, 16> padColours {{
                juce::Colour (0xff9C68F6), juce::Colour (0xffB85EE7),
                juce::Colour (0xffDA5FC4), juce::Colour (0xffF36D9C),
                juce::Colour (0xff3CAFD0), juce::Colour (0xff37C1B4),
                juce::Colour (0xff55C98A), juce::Colour (0xff87CB65),
                juce::Colour (0xffE8A544), juce::Colour (0xffE68B48),
                juce::Colour (0xffDA7055), juce::Colour (0xffCA5F70),
                juce::Colour (0xff557FD3), juce::Colour (0xff596BC9),
                juce::Colour (0xff6D63C8), juce::Colour (0xff865FCB)
            }};
            auto colour = padColours[(size_t) i];
            if (! loadedPad) colour = colour.withSaturation (0.34f).darker (0.48f);
            if (pd.muted) colour = colour.withSaturation (0.08f).darker (0.38f);
            else if (solo && ! pd.soloed) colour = colour.darker (0.46f);
            colour = colour.brighter (padFlashLevel[i] * 0.72f);

            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRoundedRectangle (r.translated (0.0f, 3.0f), 8.0f);
            g.setColour (juce::Colour (0xff111725));
            g.fillRoundedRectangle (r, 8.0f);
            auto rubber = r.reduced (3.0f);
            g.setGradientFill ({ colour.brighter (i == sel ? 0.26f : 0.10f),
                                 rubber.getX(), rubber.getY(), colour.darker (0.32f),
                                 rubber.getX(), rubber.getBottom(), false });
            g.fillRoundedRectangle (rubber, 6.0f);
            g.setColour (juce::Colours::white.withAlpha (0.07f + padFlashLevel[i] * 0.18f));
            g.fillRoundedRectangle (rubber.reduced (1.0f).withHeight (rubber.getHeight() * 0.40f), 5.0f);
            g.setColour (i == sel ? juce::Colour (0xff8DF5FF) : colour.brighter (0.20f));
            g.drawRoundedRectangle (rubber, 6.0f, i == sel ? 2.4f : 1.0f);
            if (padFlashLevel[i] > 0.01f)
            {
                g.setColour (colour.withAlpha (padFlashLevel[i] * 0.24f));
                g.fillEllipse (rubber.getCentreX() - rubber.getHeight() * 0.42f,
                               rubber.getCentreY() - rubber.getHeight() * 0.42f,
                               rubber.getHeight() * 0.84f, rubber.getHeight() * 0.84f);
            }
            if (i == dragPad)
            {
                g.setColour (juce::Colour (0xff8DF5FF));
                g.drawRoundedRectangle (r.reduced (1.0f), 8.0f, 3.0f);
            }

            // The sample's outline, in a dark well under the name so it
            // reads on any pad colour: peak level along the sample, drawn to
            // fill the well (see buildThumb). Room is left for the badges.
            const auto& th = thumbs[(size_t) i];
            if (! th.empty())
            {
                auto wf = rubber.withTrimmedTop (19.0f).withTrimmedBottom (4.0f)
                                .withTrimmedLeft (16.0f)
                                .withTrimmedRight (pd.layers.size() > 1 ? 58.0f : 22.0f);
                g.setColour (juce::Colours::black.withAlpha (0.26f));
                g.fillRoundedRectangle (wf, 3.0f);
                wf = wf.reduced (3.0f, 2.0f);
                const float cy = wf.getCentreY(), halfH = wf.getHeight() * 0.5f;
                g.setColour (juce::Colours::white.withAlpha (pd.muted ? 0.45f : 0.90f));
                const float step = wf.getWidth() / (float) th.size();
                for (size_t k = 0; k < th.size(); ++k)
                {
                    const float x = wf.getX() + (float) k * step;
                    const float h = juce::jmax (0.5f, juce::jmin (1.0f, th[k]) * halfH);
                    g.fillRect (x, cy - h, juce::jmax (1.0f, step - 0.6f), h * 2.0f);
                }
            }

            // Name + state badges.
            g.setColour (juce::Colours::white.withAlpha (loadedPad ? 0.95f : 0.62f));
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            const bool flagged = pd.muted || pd.soloed;
            g.drawText (juce::String (i + 1).paddedLeft ('0', 2) + "  " + padDisplayName (pd.name),
                        (int) rubber.getX() + 6, (int) rubber.getY() + 3,
                        (int) rubber.getWidth() - (flagged ? 92 : 44), 14, juce::Justification::centredLeft);
            g.setColour (juce::Colours::white.withAlpha (0.62f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (juce::MidiMessage::getMidiNoteName (pd.note, true, true, 3),
                        (int) rubber.getRight() - 36, (int) rubber.getY() + 4,
                        30, 12, juce::Justification::centredRight);
            g.setColour (loadedPad ? juce::Colour (0xffB9FFE9) : juce::Colour (0xff7C879A));
            g.fillEllipse (rubber.getX() + 7.0f, rubber.getBottom() - 10.0f, 4.5f, 4.5f);
            // Muted or soloed, in words, beside the note name.
            if (flagged)
            {
                g.setColour (pd.muted ? pui::warn : accent2);
                g.drawText (pd.muted ? "Muted" : "Solo", (int) rubber.getRight() - 88, (int) rubber.getY() + 4,
                            48, 12, juce::Justification::centredRight);
            }
            if (pd.layers.size() > 1)
            {
                g.setColour ((i == sel ? bg : accent2).withAlpha (0.9f));
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (juce::String ((int) pd.layers.size()) + " layers",
                            (int) r.getX() + 5, (int) r.getBottom() - 17,
                            (int) r.getWidth() - 11, 12, juce::Justification::centredRight);
            }
        }

        // The selected pad's path, from its own settings: each stage with
        // what it is set to, faded where the pad skips it, and the level the
        // pad is putting out right now. The order is the processor's: the
        // voice (sample, envelope, filter), then drive, then the pad's
        // output with the two sends taken from the same point.
        void paintSignalPath (juce::Graphics& g, juce::Rectangle<int> area)
        {
            const auto& pd = proc.pad (sel);
            g.setColour (pui::accent2); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("SIGNAL PATH OF PAD " + juce::String (sel + 1) + "  |  WITH ITS SETTINGS AND ITS LEVEL NOW",
                        area.removeFromTop (16), juce::Justification::centredLeft);
            auto flow = area.reduced (2, 4);

            struct Stage { juce::String name, value; bool active; const char* joinBefore; };
            const auto percent = [] (float amount) { return juce::String (juce::roundToInt (amount * 100.0f)) + "%"; };
            static const char* filterNames[] { "Off", "Low-pass", "High-pass", "Band-pass" };
            const int filter = juce::jlimit (0, 3, pd.filterType);
            const auto cutoff = pd.cutoff < 1000.0f ? juce::String (juce::roundToInt (pd.cutoff)) + " Hz"
                                                     : juce::String (pd.cutoff / 1000.0f, pd.cutoff < 10000.0f ? 2 : 1) + " kHz";
            const bool loadedPad = pd.hasSample();
            const auto layerCount = (int) pd.layers.size();
            juce::String output = pd.outputBus <= 0 ? "Main" : "Out " + juce::String (pd.outputBus + 1);
            if (shownLevelDb != silentDb)
                output << "  " << juce::String (shownLevelDb) << " dB";
            const std::array<Stage, 6> stages {{
                { "SAMPLE", loadedPad ? juce::String (layerCount) + (layerCount == 1 ? " layer" : " layers") : juce::String ("None"),
                  loadedPad, nullptr },
                { "FILTER", filter == 0 ? juce::String ("Off") : juce::String (filterNames[filter]) + " " + cutoff, filter != 0, ">" },
                { "DRIVE", pd.drive > 0.0001f ? percent (pd.drive) : juce::String ("Off"), pd.drive > 0.0001f, ">" },
                { "OUTPUT", output, loadedPad, ">" },
                { "REVERB SEND", pd.revSend > 0.0001f ? percent (pd.revSend) + " to Main" : juce::String ("Off"),
                  pd.revSend > 0.0001f, "+" },
                { "DELAY SEND", pd.delSend > 0.0001f ? percent (pd.delSend) + " to Main" : juce::String ("Off"),
                  pd.delSend > 0.0001f, "+" } }};

            const int joinWidth = 14;
            const int boxWidth = (flow.getWidth() - joinWidth * ((int) stages.size() - 1)) / (int) stages.size();
            for (const auto& stage : stages)
            {
                if (stage.joinBefore != nullptr)
                {
                    g.setColour (dim); g.setFont (juce::FontOptions (12.0f).withStyle ("Bold"));
                    g.drawText (stage.joinBefore, flow.removeFromLeft (joinWidth), juce::Justification::centred, false);
                }
                auto box = flow.removeFromLeft (boxWidth);
                const float alive = stage.active ? 1.0f : 0.45f;
                g.setColour (pui::panelHi.withAlpha (stage.active ? 1.0f : 0.35f));
                g.fillRoundedRectangle (box.toFloat(), 4.0f);
                g.setColour (pui::line.withAlpha (alive));
                g.drawRoundedRectangle (box.toFloat().reduced (0.5f), 4.0f, 1.0f);
                auto words = box.reduced (3, 4);
                g.setColour (dim.withAlpha (alive)); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (stage.name, words.removeFromTop (words.getHeight() / 2), juce::Justification::centred, false);
                g.setColour ((stage.active ? text : dim).withAlpha (alive)); g.setFont (juce::FontOptions (10.5f));
                g.drawFittedText (stage.value, words, juce::Justification::centred, 1, 0.8f);
            }
        }

        void panelHeading (juce::Graphics& g, juce::Rectangle<int> bounds,
                           const juce::String& heading)
        {
            g.setColour (pui::accent2.withAlpha (0.92f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (heading, bounds.getX() + 11, bounds.getY() + 6,
                        bounds.getWidth() - 22, 12, juce::Justification::centredLeft);
        }

        void select (int i) { sel = i; selectedLayer = 0; refresh(); }

        // The starter kit's pads by their full names on screen (the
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

        void refresh()
        {
            nameLabel.setText ("Pad " + juce::String (sel + 1) + ":  " + padDisplayName (proc.pad (sel).name), juce::dontSendNotification);
            for (auto& k : knobs) k.slider->setValue (k.getter(), juce::dontSendNotification);
            reverseButton.setToggleState (proc.pad (sel).reverse, juce::dontSendNotification);
            holdButton.setToggleState (proc.pad (sel).hold, juce::dontSendNotification);
            // Hold plays at full level to the end, so Decay has nothing to
            // shape; No Filter leaves Cutoff and Reso with nothing to do.
            updateActiveControls();
            waveEditor.setEnvelopeHandlesEditable (true, ! proc.pad (sel).hold, false);
            muteButton.setToggleState (proc.pad (sel).muted, juce::dontSendNotification);
            soloButton.setToggleState (proc.pad (sel).soloed, juce::dontSendNotification);
            filterBox.setSelectedId (proc.pad (sel).filterType + 1, juce::dontSendNotification);
            outputBox.setSelectedId (proc.pad (sel).outputBus + 1, juce::dontSendNotification);
            layerModeBox.setSelectedId (proc.pad (sel).layerMode + 1, juce::dontSendNotification);

            auto& pd = proc.pad (sel);
            layerBox.clear (juce::dontSendNotification);
            for (int layer = 0; layer < (int) pd.layers.size(); ++layer)
            {
                const auto& item = pd.layers[(size_t) layer];
                layerBox.addItem (juce::String (layer + 1) + "  " + item.name
                                  + "  [" + juce::String (item.velocityLow) + "-"
                                  + juce::String (item.velocityHigh) + "]", layer + 1);
            }
            selectedLayer = juce::jlimit (0, juce::jmax (0, (int) pd.layers.size() - 1), selectedLayer);
            layerBox.setSelectedId (pd.layers.empty() ? 0 : selectedLayer + 1, juce::dontSendNotification);
            const bool hasLayer = ! pd.layers.empty();
            layerBox.setEnabled (hasLayer);
            removeLayerButton.setEnabled (hasLayer);
            splitLayersButton.setEnabled (pd.layers.size() > 1);
            addLayerButton.setEnabled ((int) pd.layers.size() < kMaxDrumPadLayers);
            layerModeBox.setEnabled (pd.layers.size() > 1);
            velocityLowSlider.setEnabled (hasLayer && (pd.layerMode == 1 || pd.layerMode == 3));
            velocityHighSlider.setEnabled (hasLayer && (pd.layerMode == 1 || pd.layerMode == 3));
            refreshLayer();
            repaint();
        }

        DrumPadLayer* currentLayer()
        {
            auto& layers = proc.pad (sel).layers;
            return juce::isPositiveAndBelow (selectedLayer, (int) layers.size())
                    ? &layers[(size_t) selectedLayer] : nullptr;
        }

        void refreshLayer()
        {
            if (auto* layer = currentLayer())
            {
                waveEditor.setSample (layer->sample);
                velocityLowSlider.setValue (layer->velocityLow, juce::dontSendNotification);
                velocityHighSlider.setValue (layer->velocityHigh, juce::dontSendNotification);
            }
            else
            {
                waveEditor.setSample ({});
                velocityLowSlider.setValue (1, juce::dontSendNotification);
                velocityHighSlider.setValue (127, juce::dontSendNotification);
            }
            refreshWaveMarkers();
            repaint (waveEditor.getBounds());
        }

        void refreshWaveMarkers()
        {
            auto& pd = proc.pad (sel);
            waveEditor.setMarkers (pd.start01, pd.end01, pd.attack, pd.decay, pd.hold ? 1.0f : 0.0f);   // as startPad shapes it

            // The waveform's clock: how long the shown layer takes to play
            // at this pad's Tune (startPad plays it at the pad's own note,
            // so only Tune changes the speed), once through, backwards if
            // Reverse is on. The envelope is drawn in that time.
            double playedSeconds = 0.0;
            if (const auto* layer = currentLayer())
                if (layer->sample != nullptr && layer->sampleRate > 0.0)
                    playedSeconds = layer->sample->getNumSamples()
                                  / (layer->sampleRate * std::pow (2.0, (double) pd.tune / 12.0));
            waveEditor.setPlayedTime (playedSeconds, pd.reverse, true);
        }

        void chooseFile (bool addLayer)
        {
            chooser = std::make_unique<juce::FileChooser> (
                juce::String (addLayer ? "Add a layer to pad " : "Replace sample on pad ") + juce::String (sel + 1),
                juce::File::getSpecialLocation (juce::File::userMusicDirectory), proc.formats.getWildcardForAllFormats());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<DrumMachineEditor> (this), addLayer] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr || ! fc.getResult().existsAsFile()) return;
                    if (addLayer)
                    {
                        safe->proc.addPadLayer (safe->sel, fc.getResult());
                        safe->selectedLayer = juce::jmax (0, (int) safe->proc.pad (safe->sel).layers.size() - 1);
                    }
                    else
                    {
                        safe->proc.loadPadSample (safe->sel, fc.getResult());
                        safe->selectedLayer = 0;
                    }
                    safe->refresh();
                });
        }

        DrumMachineProcessor& proc;
        juce::TextButton loadButton, addLayerButton, removeLayerButton, splitLayersButton;
        juce::TextButton muteButton, soloButton, reverseButton, holdButton;
        juce::TextButton zoomInButton, zoomOutButton;
        juce::Label nameLabel;
        WaveEditor waveEditor;
        std::vector<Knob> knobs;
        juce::ComboBox filterBox, outputBox, layerModeBox, layerBox;
        juce::Slider velocityLowSlider, velocityHighSlider;
        juce::Slider reverbDecayKnob, delayTimeKnob, delayFeedbackKnob, levelKnob;
        juce::Slider* cutoffDial = nullptr;   // owned by `knobs`
        juce::Slider* resoDial = nullptr;
        juce::Slider* decayDial = nullptr;
        std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> globalAttachments;
        std::array<juce::Rectangle<int>, kNumPads> padRects;
        std::array<std::vector<float>, kNumPads> thumbs;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::Rectangle<int> gridArea, padDeckArea, wavePanelArea, layerPanelArea;
        juce::Rectangle<int> selectorPanelArea, knobPanelArea, returnPanelArea;
        int sel = 0, dragPad = -1, selectedLayer = 0;
        juce::Rectangle<int> layerTitleArea, returnTitleArea;
        std::vector<std::pair<juce::Rectangle<int>, juce::String>> captions;   // over drop-downs and sliders
        juce::Rectangle<int> reverbLabelArea, delayTimeLabelArea, delayFeedbackLabelArea, levelLabelArea;
        float padFlashLevel[kNumPads] = {};
        float padLevel[kNumPads] = {};      // each pad's output peak, held and falling (a gain)
        int shownLevelDb = silentDb;        // the selected pad's level as the card shows it
        pui::ArcKnobLNF lnf;

        const juce::Colour bg { pui::bg0 }, surface { pui::panel }, text { pui::text }, dim { pui::dim };
        const juce::Colour accent { pui::accent }, accent2 { pui::accent2 }, loaded { pui::panelHi }, empty { pui::bg1 };

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DrumMachineEditor)
    };
}
