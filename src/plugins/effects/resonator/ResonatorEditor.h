#pragma once

#include "Resonator.h"
#include "core/PluginUI.h"

#include <array>
#include <cmath>
#include <map>

namespace dishsoap
{
    class ResonatorEditor final : public juce::AudioProcessorEditor,
                                  private juce::Timer
    {
    public:
        explicit ResonatorEditor (ResonatorProcessor& processorToUse)
            : juce::AudioProcessorEditor (processorToUse), proc (processorToUse), state (processorToUse.getState())
        {
            lnfCyan.arc = juce::Colour (0xff54E5EA);
            lnfGold.arc = juce::Colour (0xffFFD166);
            lnfCoral.arc = juce::Colour (0xffFF7C8E);
            setLookAndFeel (&lnf);
            setTitle ("Dish Soap Resonator playable modal sculpture");
            setDescription ("A polyphonic string, tube, plate and bell resonator. Play it with MIDI, or use "
                            "its root and idle harmony controls as an immediately tuned audio effect.");

            addKnob ("decay", "DECAY", &lnfGold);
            addKnob ("damping", "DAMPING", &lnfGold);
            addKnob ("brightness", "BRIGHTNESS", &lnfGold);
            addKnob ("body", "BODY SIZE", &lnfGold);
            addKnob ("inharmonic", "INHARMONICITY", &lnfCoral);
            addKnob ("coupling", "BODY COUPLING", &lnfCoral);
            addKnob ("strike", "STRIKE", &lnfCoral);
            addKnob ("drive", "EXCITER DRIVE", &lnfCoral);
            addKnob ("stereo", "STEREO SPREAD", &lnfCyan);
            addKnob ("pluck", "MIDI PLUCK", &lnfCyan);
            addKnob ("mix", "MIX", &lnfCyan);
            addKnob ("output", "OUTPUT", &lnfCyan);

            // Read-outs say what their number is. Decay is the ring time of the
            // lowest mode; the 0-1 controls are amounts.
            pui::showUnit (*knobs["decay"].slider, " s");
            for (const auto* id : { "damping", "brightness", "body", "inharmonic", "coupling",
                                    "strike", "drive", "stereo", "pluck", "mix" })
                pui::showAsPercent (*knobs[id].slider);
            pui::showUnit (*knobs["output"].slider, " dB");
            knobs["pluck"].slider->setTooltip ("MIDI PLUCK: how hard each note played over MIDI plucks the body. "
                                               "It does nothing to the idle harmony.");

            configureCombo (materialBox, { "STRING", "TUBE", "PLATE", "BELL" });
            configureCombo (chordBox, { "UNISON", "FIFTH", "MAJOR", "MINOR", "SUSPENDED", "OCTAVES", "CLUSTER" });
            materialAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "material", materialBox);
            chordAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "chord", chordBox);

            rootSlider.setSliderStyle (juce::Slider::IncDecButtons);
            rootSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 112, 25);
            rootSlider.setColour (juce::Slider::textBoxTextColourId, pui::text);
            rootSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colour (0xff111827));
            rootSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colour (0xff46536B));
            rootSlider.setTooltip ("Root note used when no MIDI notes are held");
            addAndMakeVisible (rootSlider);
            rootAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                state, "root", rootSlider);
            // After the attachment, which installs its own text functions: "A1", not "45".
            pui::showAsNote (rootSlider);
            chordBox.setTooltip ("Harmony used when no MIDI notes are held");

            setSize (1120, 720);
            startTimerHz (30);
        }

        ~ResonatorEditor() override
        {
            stopTimer();
            setLookAndFeel (nullptr);
            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                knob.slider->setLookAndFeel (nullptr);
            }
        }

        void timerCallback() override
        {
            animation += 0.021f;
            if (animation >= 1.0f) animation -= 1.0f;
            repaint (sculptureArea);
            repaint (meterArea);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (juce::Colour (0xffFFD166));
            g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (pui::bg0);
            g.fillEllipse (19.5f, 15.5f, 6.0f, 6.0f);
            g.setColour (pui::text);
            g.setFont (juce::FontOptions (17.0f).withStyle ("Bold"));
            g.drawText ("Resonator", 38, 0, 260, 38, juce::Justification::centredLeft);
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("DISH SOAP  |  PLAYABLE ACOUSTIC SCULPTURE", 0, 0, getWidth() - 16, 38,
                        juce::Justification::centredRight);

            pui::card (g, tuningCard.toFloat());
            pui::card (g, sculptureCard.toFloat());
            pui::card (g, exciterCard.toFloat());
            pui::card (g, outputCard.toFloat());
            heading (g, tuningCard, "MATERIAL & IDLE HARMONY", juce::Colour (0xffFFD166));
            heading (g, sculptureCard, "RINGING MODES", juce::Colour (0xff54E5EA));
            heading (g, exciterCard, "STRIKE, BODY & STEREO", juce::Colour (0xffFF7C8E));
            heading (g, outputCard, "LEVELS & OUTPUT", juce::Colour (0xff54E5EA));

            g.setColour (pui::dim);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("MATERIAL", materialLabel, juce::Justification::centredLeft);
            g.drawText ("IDLE ROOT NOTE", rootLabel, juce::Justification::centredLeft);
            g.drawText ("IDLE HARMONY", chordLabel, juce::Justification::centredLeft);
            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }

            paintSculpture (g, sculptureArea);
            paintMeters (g, meterArea);
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (38);
            body.reduce (12, 10);
            auto upper = body.removeFromTop (510);
            body.removeFromTop (10);
            outputCard = body;

            tuningCard = upper.removeFromLeft (250);
            upper.removeFromLeft (10);
            exciterCard = upper.removeFromRight (286);
            upper.removeFromRight (10);
            sculptureCard = upper;

            auto tuning = tuningCard.reduced (12).withTrimmedTop (24);
            materialLabel = tuning.removeFromTop (13);
            materialBox.setBounds (tuning.removeFromTop (36));
            tuning.removeFromTop (6);
            rootLabel = tuning.removeFromTop (13);
            rootSlider.setBounds (tuning.removeFromTop (36));
            tuning.removeFromTop (6);
            chordLabel = tuning.removeFromTop (13);
            chordBox.setBounds (tuning.removeFromTop (36));
            tuning.removeFromTop (8);
            layoutGrid (tuning, { "decay", "damping", "brightness", "body" }, 2, 88);

            sculptureArea = sculptureCard.reduced (12).withTrimmedTop (24);
            layoutGrid (exciterCard.reduced (10).withTrimmedTop (23),
                        { "inharmonic", "coupling", "strike", "drive", "stereo", "pluck" }, 2, 96);

            auto output = outputCard.reduced (12).withTrimmedTop (23);
            meterArea = output.removeFromLeft (output.getWidth() - 246);
            output.removeFromLeft (8);
            layoutRow (output, { "mix", "output" }, 64);
        }

    private:
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label, juce::LookAndFeel* look)
        {
            Knob knob;
            knob.label = label;
            knob.slider = std::make_unique<juce::Slider> (
                juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            knob.slider->setLookAndFeel (look);
            knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 14);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            knob.slider->setTooltip (label);
            addAndMakeVisible (*knob.slider);
            knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                state, id, *knob.slider);
            knobs.emplace (id, std::move (knob));
        }

        void configureCombo (juce::ComboBox& box, const juce::StringArray& items)
        {
            box.addItemList (items, 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff111827));
            box.setColour (juce::ComboBox::textColourId, pui::text);
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff46536B));
            addAndMakeVisible (box);
        }

        // The read-out under each dial (its text box).
        static constexpr int valueHeight = 14;

        // A knob's name, dial and read-out stacked tight and centred in its
        // cell: the name just above the dial and the value just under it, with
        // the cell's spare height above and below, so a value never sits
        // against the next row's name. The dial grows with the cell up to
        // `largestDial` and never below the knob grid's room for one.
        void placeKnob (const char* id, juce::Rectangle<int> cell, int largestDial)
        {
            auto& knob = knobs[id];
            const int dial = juce::jlimit (pui::knobgrid::dial, juce::jmax (pui::knobgrid::dial, largestDial),
                                           juce::jmin (cell.getWidth() - 8,
                                                       cell.getHeight() - pui::knobgrid::label - valueHeight));
            auto block = cell.withSizeKeepingCentre (cell.getWidth(), pui::knobgrid::label + dial + valueHeight);
            knob.labelArea = block.removeFromTop (pui::knobgrid::label);
            knob.slider->setBounds (block.reduced (4, 0));
        }

        void layoutGrid (juce::Rectangle<int> area, std::initializer_list<const char*> ids, int columns,
                         int largestDial)
        {
            const int rows = ((int) ids.size() + columns - 1) / columns;
            const int width = area.getWidth() / columns;
            const int height = area.getHeight() / rows;
            int index = 0;
            for (const auto* id : ids)
            {
                auto cell = juce::Rectangle<int> (area.getX() + index % columns * width,
                                                   area.getY() + index / columns * height,
                                                   width, height);
                placeKnob (id, cell, largestDial);
                ++index;
            }
        }

        void layoutRow (juce::Rectangle<int> area, std::initializer_list<const char*> ids, int largestDial)
        {
            const int width = area.getWidth() / (int) ids.size();
            for (const auto* id : ids)
                placeKnob (id, area.removeFromLeft (width), largestDial);
        }

        void heading (juce::Graphics& g, juce::Rectangle<int> bounds,
                      const juce::String& textToDraw, juce::Colour colour)
        {
            g.setColour (colour.withAlpha (0.94f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (textToDraw, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        void paintSculpture (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            auto display = bounds.toFloat();
            pui::displayPanel (g, display, 13.0f);
            display.reduce (7.0f, 7.0f);
            g.setGradientFill ({ juce::Colour (0xff0B1722), display.getX(), display.getY(),
                                 juce::Colour (0xff10101B), display.getRight(), display.getBottom(), true });
            g.fillRoundedRectangle (display, 10.0f);

            const int material = juce::jlimit (0, 3, (int) std::round (
                state.getRawParameterValue ("material")->load (std::memory_order_relaxed)));
            const std::array<juce::Colour, 4> colours {
                juce::Colour (0xff54E5EA), juce::Colour (0xff71F1B8),
                juce::Colour (0xffFFD166), juce::Colour (0xffFF7C8E)
            };
            const auto colour = colours[(size_t) material];
            const float rootHz = proc.uiRootHz.load (std::memory_order_relaxed);
            const int active = proc.uiActiveVoices.load (std::memory_order_relaxed);
            const bool midi = proc.uiMidiActive.load (std::memory_order_relaxed);

            const float railY = display.getY() + 48.0f;
            g.setColour (juce::Colour (0xff3B465B));
            g.fillRoundedRectangle (display.getX() + 22.0f, railY, display.getWidth() - 44.0f, 7.0f, 3.5f);
            for (int mode = 0; mode < ResonatorProcessor::modeCount; ++mode)
            {
                const float energy = juce::jlimit (0.0f, 1.0f,
                    proc.uiModeEnergy[(size_t) mode].load (std::memory_order_relaxed) * 1.8f);
                const float x = juce::jmap ((float) mode, 0.0f, 7.0f,
                                            display.getX() + 43.0f, display.getRight() - 43.0f);
                const float modeIndex = (float) mode;
                const float phase = animation * juce::MathConstants<float>::twoPi * (1.0f + modeIndex * 0.07f)
                    + modeIndex * 0.73f;
                const float sway = std::sin (phase) * (1.5f + 7.5f * energy);
                const float length = 178.0f + 16.0f * (float) (mode % 3) + 20.0f * energy;
                const float bottom = railY + length;

                g.setColour (colour.withAlpha (0.08f + energy * 0.16f));
                g.fillEllipse (x + sway - 13.0f, bottom - 13.0f, 26.0f, 26.0f);
                if (material == 0)
                {
                    juce::Path string;
                    string.startNewSubPath (x, railY + 5.0f);
                    string.quadraticTo (x + sway * 1.6f, (railY + bottom) * 0.5f,
                                        x + sway, bottom);
                    g.setColour (colour.withAlpha (0.45f + energy * 0.50f));
                    g.strokePath (string, juce::PathStrokeType (1.2f + energy * 2.2f));
                }
                else if (material == 1)
                {
                    g.setGradientFill ({ colour.brighter (0.18f).withAlpha (0.74f), x - 6.0f, railY,
                                         colour.darker (0.55f).withAlpha (0.48f), x + 8.0f, railY, false });
                    g.fillRoundedRectangle (x + sway - 6.0f, railY + 5.0f, 12.0f, length, 5.0f);
                    g.setColour (pui::bg0.withAlpha (0.75f));
                    g.fillEllipse (x + sway - 5.0f, bottom - 2.0f, 10.0f, 4.0f);
                }
                else if (material == 2)
                {
                    juce::Path plate;
                    plate.addRoundedRectangle (x + sway - 10.0f, railY + 8.0f, 20.0f, length - 4.0f, 5.0f);
                    g.setGradientFill ({ colour.brighter (0.22f).withAlpha (0.70f), x - 10.0f, railY,
                                         colour.darker (0.56f).withAlpha (0.42f), x + 10.0f, bottom, false });
                    g.fillPath (plate);
                }
                else
                {
                    g.setColour (juce::Colour (0xff657089).withAlpha (0.75f));
                    g.drawLine (x, railY + 4.0f, x + sway, bottom - 21.0f, 1.2f);
                    juce::Path bell;
                    bell.startNewSubPath (x + sway - 15.0f, bottom);
                    bell.quadraticTo (x + sway - 12.0f, bottom - 25.0f, x + sway, bottom - 30.0f);
                    bell.quadraticTo (x + sway + 12.0f, bottom - 25.0f, x + sway + 15.0f, bottom);
                    bell.closeSubPath();
                    g.setGradientFill ({ colour.brighter (0.20f).withAlpha (0.84f), x - 10.0f, bottom - 30.0f,
                                         colour.darker (0.50f).withAlpha (0.62f), x + 12.0f, bottom, false });
                    g.fillPath (bell);
                }
                g.setColour (colour.withAlpha (0.50f + energy * 0.42f));
                g.fillEllipse (x + sway - 3.0f, bottom - 3.0f, 6.0f, 6.0f);
            }

            auto status = display.toNearestInt().reduced (20).removeFromBottom (66);
            g.setColour (pui::bg0.withAlpha (0.78f));
            g.fillRoundedRectangle (status.toFloat(), 8.0f);
            g.setColour (colour.withAlpha (0.85f));
            g.drawRoundedRectangle (status.toFloat(), 8.0f, 1.2f);
            g.setFont (juce::FontOptions (11.0f).withStyle ("Bold"));
            g.drawText (midi ? "MIDI PLAY MODE" : "IDLE HARMONY MODE", status.removeFromTop (21),
                        juce::Justification::centred);
            g.setColour (pui::text);
            g.setFont (juce::FontOptions (21.0f).withStyle ("Bold"));
            const int note = juce::jlimit (0, 127, (int) std::round (69.0 + 12.0 * std::log2 (
                juce::jmax (1.0f, rootHz) / 440.0f)));
            g.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, 3), status.removeFromLeft (90),
                        juce::Justification::centred);
            g.setColour (pui::dim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String (rootHz, 1) + " Hz  |  " + juce::String (active) + " ACTIVE VOICES",
                        status, juce::Justification::centredLeft);
        }

        void paintMeters (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            auto panel = bounds.toFloat();
            pui::displayPanel (g, panel, 8.0f);
            panel.reduce (10.0f, 8.0f);
            const std::array<float, 2> values {
                proc.uiInputLevel.load (std::memory_order_relaxed),
                proc.uiOutputLevel.load (std::memory_order_relaxed)
            };
            const std::array<juce::String, 2> names { "INPUT", "OUTPUT" };
            const std::array<juce::Colour, 2> colours { juce::Colour (0xffFFD166), juce::Colour (0xff54E5EA) };
            // Both meters get the same height: half the panel each.
            const float rowHeight = panel.getHeight() * 0.5f;
            for (int index = 0; index < 2; ++index)
            {
                auto row = panel.removeFromTop (rowHeight);
                auto label = row.removeFromLeft (130.0f);
                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (names[(size_t) index], label.toNearestInt(), juce::Justification::centredLeft);
                row.reduce (4.0f, 8.0f);
                g.setColour (juce::Colour (0xff20293A));
                g.fillRoundedRectangle (row, 3.0f);
                const float level = juce::jlimit (0.0f, 1.0f, values[(size_t) index]);
                g.setGradientFill ({ colours[(size_t) index].darker (0.20f), row.getX(), row.getY(),
                                     colours[(size_t) index].brighter (0.18f), row.getRight(), row.getY(), false });
                g.fillRoundedRectangle (row.withWidth (row.getWidth() * level), 3.0f);
            }
        }

        ResonatorProcessor& proc; juce::TooltipWindow tooltipWindow { this, 600 };
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf, lnfCyan, lnfGold, lnfCoral;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox materialBox, chordBox;
        juce::Slider rootSlider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> materialAttachment, chordAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> rootAttachment;
        juce::Rectangle<int> tuningCard, sculptureCard, exciterCard, outputCard;
        juce::Rectangle<int> materialLabel, rootLabel, chordLabel, sculptureArea, meterArea;
        float animation = 0.0f;
    };
}
