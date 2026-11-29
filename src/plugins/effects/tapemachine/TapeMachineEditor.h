#pragma once

#include "TapeMachine.h"
#include "core/PluginUI.h"

#include <array>
#include <cmath>
#include <map>

namespace dishsoap
{
    class TapeMachineEditor final : public juce::AudioProcessorEditor,
                                    private juce::Timer
    {
    public:
        explicit TapeMachineEditor (TapeMachineProcessor& processorToUse)
            : juce::AudioProcessorEditor (processorToUse), proc (processorToUse), state (processorToUse.getState())
        {
            lnfAmber.arc = juce::Colour (0xffF7B955);
            lnfOxide.arc = juce::Colour (0xffE2704B);
            lnfCyan.arc = juce::Colour (0xff62DDEC);
            setLookAndFeel (&lnf);
            setTitle ("Dish Soap Tape Machine reel-to-reel processor");
            setDescription ("A recording-medium processor with tape formulation, speed, magnetic drive, "
                            "compression, head bump, transport drift, hiss, dropouts and splice wear.");

            addKnob ("input", "Input", &lnfAmber);
            addKnob ("drive", "Record Drive", &lnfAmber);
            addKnob ("bias", "Bias", &lnfAmber);
            addKnob ("compression", "Compression", &lnfAmber);
            addKnob ("headBump", "Head Bump", &lnfOxide);
            addKnob ("wear", "Tape Wear", &lnfOxide);
            addKnob ("wow", "Wow", &lnfOxide);
            addKnob ("flutter", "Flutter", &lnfOxide);
            addKnob ("hiss", "Hiss", &lnfCyan);
            addKnob ("dropout", "Dropouts", &lnfCyan);
            addKnob ("splice", "Splice Damage", &lnfCyan);
            addKnob ("stereo", "Stereo Drift", &lnfCyan);
            addKnob ("mix", "Mix", &lnfCyan);
            addKnob ("output", "Output", &lnfCyan);
            // Input and Output are gains in dB; everything else is an amount.
            // (After the attachments, which install the plain-number text.)
            for (auto& [id, knob] : knobs)
            {
                if (id == "input" || id == "output")
                    pui::showUnit (*knob.slider, " dB");
                else
                    pui::showAsPercent (*knob.slider);
            }

            configureCombo (typeBox, { "STUDIO", "FERRIC", "CHROME", "CASSETTE" });
            configureCombo (speedBox, { "7.5 IPS", "15 IPS", "30 IPS" });
            typeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "tapeType", typeBox);
            speedAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "speed", speedBox);

            setSize (1060, 700);
            startTimerHz (30);
        }

        ~TapeMachineEditor() override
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
            // The reels turn at the tape speed while sound is passing and stand
            // still in silence, so an idle machine does not look busy.
            const float phase = proc.uiReelPhase.load (std::memory_order_relaxed);
            float turned = phase - lastReelPhase;
            if (turned < 0.0f) turned += 1.0f;
            lastReelPhase = phase;
            const bool soundPassing = juce::jmax (proc.uiInputLevel.load (std::memory_order_relaxed),
                                                  proc.uiOutputLevel.load (std::memory_order_relaxed)) > 0.0005f;
            if (soundPassing)
                shownReelPhase = std::fmod (shownReelPhase + turned, 25.0f);   // 25 turns: both reels wrap without a jump
            repaint (deckDisplay);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (juce::Colour (0xffF7B955));
            g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (pui::bg0);
            g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (pui::text);
            g.setFont (juce::FontOptions (17.0f).withStyle ("Bold"));
            g.drawText ("Tape Machine", 38, 0, 300, 38, juce::Justification::centredLeft);
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("DISH SOAP  |  MAGNETIC RECORDING LAB", 0, 0, getWidth() - 16, 38,
                        juce::Justification::centredRight);

            pui::card (g, recordCard.toFloat());
            pui::card (g, transportCard.toFloat());
            pui::card (g, wearCard.toFloat());
            pui::card (g, outputCard.toFloat());
            heading (g, recordCard, "TAPE & RECORDING");
            heading (g, transportCard, "TAPE DECK & LEVELS");
            heading (g, wearCard, "WEAR, WOW & FLUTTER");
            heading (g, outputCard, "NOISE, DAMAGE & OUTPUT");

            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("TAPE TYPE", typeLabel, juce::Justification::centredLeft);
            g.drawText ("SPEED", speedLabel, juce::Justification::centredLeft);
            paintDeck (g, deckDisplay);
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (38);
            body.reduce (12, 10);
            auto upper = body.removeFromTop (438);
            body.removeFromTop (10);
            outputCard = body;

            recordCard = upper.removeFromLeft (232);
            upper.removeFromLeft (10);
            wearCard = upper.removeFromRight (232);
            upper.removeFromRight (10);
            transportCard = upper;

            auto record = recordCard.reduced (12).withTrimmedTop (24);
            auto selectors = record.removeFromTop (85);
            auto typeArea = selectors.removeFromTop (40);
            typeLabel = typeArea.removeFromLeft (79);
            typeBox.setBounds (typeArea.reduced (2, 2));
            auto speedArea = selectors.removeFromTop (40);
            speedLabel = speedArea.removeFromLeft (79);
            speedBox.setBounds (speedArea.reduced (2, 2));
            layoutGrid (record, { "input", "drive", "bias", "compression" }, 2, 96);

            auto wear = wearCard.reduced (12).withTrimmedTop (24);
            layoutGrid (wear, { "headBump", "wear", "wow", "flutter" }, 2, 96);

            deckDisplay = transportCard.reduced (12).withTrimmedTop (24);
            auto output = outputCard.reduced (12).withTrimmedTop (24);
            layoutRow (output, { "hiss", "dropout", "splice", "stereo", "mix", "output" }, 96);
        }

    private:
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void configureCombo (juce::ComboBox& box, const juce::StringArray& items)
        {
            box.addItemList (items, 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff202739));
            box.setColour (juce::ComboBox::textColourId, pui::text);
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff596479));
            addAndMakeVisible (box);
        }

        void addKnob (const juce::String& id, const juce::String& label,
                      juce::LookAndFeel* lookAndFeel)
        {
            Knob knob;
            knob.label = label;
            knob.slider = std::make_unique<juce::Slider> (
                juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            knob.slider->setLookAndFeel (lookAndFeel);
            knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 68, 14);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            knob.slider->setTooltip (label);
            addAndMakeVisible (*knob.slider);
            knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                state, id, *knob.slider);
            knobs.emplace (id, std::move (knob));
        }

        // The read-out under each dial (its text box).
        static constexpr int valueHeight = 14;

        // A knob's name, dial and read-out stacked tight and centred in its
        // cell: the name just above the dial and the value just under it, with
        // the cell's spare height above and below. The dial grows with the
        // cell up to `largestDial` and never below the knob grid's room for one.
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

        void layoutGrid (juce::Rectangle<int> area,
                         std::initializer_list<const char*> ids, int columns, int largestDial)
        {
            const int rows = ((int) ids.size() + columns - 1) / columns;
            const int width = area.getWidth() / columns;
            const int height = area.getHeight() / rows;
            int index = 0;
            for (const auto* id : ids)
            {
                juce::Rectangle<int> cell (area.getX() + index % columns * width,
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

        void heading (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& label)
        {
            g.setColour (juce::Colour (0xffF7B955).withAlpha (0.94f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (label, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        void paintReel (juce::Graphics& g, juce::Point<float> centre, float radius,
                        float phase, bool supply)
        {
            g.setColour (juce::Colours::black.withAlpha (0.52f));
            g.fillEllipse (centre.x - radius + 2.0f, centre.y - radius + 4.0f,
                           radius * 2.0f, radius * 2.0f);
            g.setGradientFill ({ juce::Colour (0xffBBC4CC), centre.x, centre.y - radius,
                                 juce::Colour (0xff4E5864), centre.x, centre.y + radius, false });
            g.fillEllipse (centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f);
            g.setColour (juce::Colour (0xff222A31));
            g.fillEllipse (centre.x - radius * 0.78f, centre.y - radius * 0.78f,
                           radius * 1.56f, radius * 1.56f);
            const float tapeRadius = radius * (supply ? 0.61f : 0.48f);
            g.setColour (juce::Colour (0xff4B2D21));
            g.fillEllipse (centre.x - tapeRadius, centre.y - tapeRadius,
                           tapeRadius * 2.0f, tapeRadius * 2.0f);
            g.setColour (juce::Colour (0xffC6CDD2));
            for (int spoke = 0; spoke < 6; ++spoke)
            {
                const float angle = phase * juce::MathConstants<float>::twoPi
                                  + (float) spoke * juce::MathConstants<float>::twoPi / 6.0f;
                const float inner = radius * 0.20f;
                const float outer = radius * 0.72f;
                g.drawLine (centre.x + std::cos (angle) * inner,
                            centre.y + std::sin (angle) * inner,
                            centre.x + std::cos (angle) * outer,
                            centre.y + std::sin (angle) * outer, 5.5f);
            }
            g.setColour (juce::Colour (0xff303942));
            g.fillEllipse (centre.x - radius * 0.19f, centre.y - radius * 0.19f,
                           radius * 0.38f, radius * 0.38f);
            g.setColour (juce::Colour (0xffF7B955));
            g.fillEllipse (centre.x - 4.0f, centre.y - 4.0f, 8.0f, 8.0f);
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            g.drawEllipse (centre.x - radius, centre.y - radius,
                           radius * 2.0f, radius * 2.0f, 1.2f);
        }

        // The meters read peak level in dB relative to full scale: -36 at the
        // left stop, 0 at the red mark, +6 at the right stop.
        static constexpr float meterLowDb = -36.0f, meterHighDb = 6.0f;

        void paintMeter (juce::Graphics& g, juce::Rectangle<float> bounds,
                         float value, const juce::String& label)
        {
            g.setColour (juce::Colour (0xffE6D6AE));
            g.fillRoundedRectangle (bounds, 5.0f);
            g.setColour (juce::Colour (0xff7E6A43));
            g.drawRoundedRectangle (bounds, 5.0f, 1.2f);

            const auto pivot = juce::Point<float> (bounds.getCentreX(), bounds.getBottom() - 9.0f);
            const auto angleFor = [] (float db)
            {
                return juce::jmap (juce::jlimit (meterLowDb, meterHighDb, db),
                                   meterLowDb, meterHighDb, -1.05f, 1.05f);
            };
            const auto along = [&pivot] (float angle, float radius)
            {
                return pivot + juce::Point<float> (std::sin (angle), -std::cos (angle)) * radius;
            };

            // The scale: a tick every 6 dB, a number every 12 dB, red above 0.
            g.setFont (juce::FontOptions (10.0f));
            for (int db = (int) meterLowDb; db <= (int) meterHighDb; db += 6)
            {
                const float angle = angleFor ((float) db);
                const bool over = db >= 0;
                g.setColour (over ? juce::Colour (0xffB94D3A) : juce::Colour (0xff6F6148));
                g.drawLine ({ along (angle, 48.0f), along (angle, 55.0f) }, over ? 1.6f : 1.1f);
                if (db % 12 == 0 || db == (int) meterHighDb)
                {
                    const auto at = along (angle, 64.0f);
                    g.setColour (over ? juce::Colour (0xff9C3A2A) : juce::Colour (0xff4A3F2C));
                    g.drawText (db > 0 ? "+" + juce::String (db) : juce::String (db),
                                juce::Rectangle<float> (26.0f, 12.0f).withCentre (at).toNearestInt(),
                                juce::Justification::centred);
                }
            }
            // The red stretch from 0 dB up.
            juce::Path red;
            red.addCentredArc (pivot.x, pivot.y, 55.0f, 55.0f, 0.0f, angleFor (0.0f), angleFor (meterHighDb), true);
            g.setColour (juce::Colour (0xffB94D3A));
            g.strokePath (red, juce::PathStrokeType (2.0f));

            const float db = juce::Decibels::gainToDecibels (value, -100.0f);
            const float angle = angleFor (db);
            g.setColour (juce::Colour (0xff2C2520));
            g.drawLine ({ pivot, along (angle, 55.0f) }, 1.6f);
            g.fillEllipse (pivot.x - 2.5f, pivot.y - 2.5f, 5.0f, 5.0f);

            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (label, bounds.toNearestInt().withTrimmedTop (3).removeFromTop (13),
                        juce::Justification::centred);
        }

        void paintDeck (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            auto deck = bounds.toFloat();
            pui::displayPanel (g, deck, 12.0f);
            deck.reduce (8.0f, 8.0f);
            g.setGradientFill ({ juce::Colour (0xff293039), deck.getX(), deck.getY(),
                                 juce::Colour (0xff151A20), deck.getX(), deck.getBottom(), false });
            g.fillRoundedRectangle (deck, 10.0f);

            const float phase = shownReelPhase;
            const float reelY = deck.getY() + 105.0f;
            const float radius = juce::jmin (76.0f, deck.getWidth() * 0.17f);
            const juce::Point<float> left (deck.getX() + deck.getWidth() * 0.27f, reelY);
            const juce::Point<float> right (deck.getX() + deck.getWidth() * 0.73f, reelY);
            paintReel (g, left, radius, phase, true);
            paintReel (g, right, radius, -phase * 1.12f, false);

            const float tapeY = reelY + radius * 0.69f;
            juce::Path tape;
            tape.startNewSubPath (left.x - radius * 0.70f, tapeY);
            tape.cubicTo (left.x + radius * 0.42f, tapeY + 12.0f,
                          deck.getCentreX() - 60.0f, tapeY + 42.0f,
                          deck.getCentreX(), tapeY + 42.0f);
            tape.cubicTo (deck.getCentreX() + 60.0f, tapeY + 42.0f,
                          right.x - radius * 0.42f, tapeY + 12.0f,
                          right.x + radius * 0.70f, tapeY);
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.strokePath (tape, juce::PathStrokeType (5.0f));
            g.setColour (juce::Colour (0xff8F5739));
            g.strokePath (tape, juce::PathStrokeType (2.4f));

            const float headY = tapeY + 30.0f;
            for (int head = -1; head <= 1; ++head)
            {
                auto block = juce::Rectangle<float> (deck.getCentreX() + (float) head * 45.0f - 15.0f,
                                                     headY, 30.0f, 24.0f);
                g.setGradientFill ({ juce::Colour (0xffD0D5D8), block.getX(), block.getY(),
                                     juce::Colour (0xff59616A), block.getX(), block.getBottom(), false });
                g.fillRoundedRectangle (block, 3.0f);
                g.setColour (juce::Colour (0xff282E34));
                g.drawRoundedRectangle (block, 3.0f, 1.0f);
            }

            // Two meters with the status box between them; nothing overlaps.
            constexpr float meterWidth = 150.0f, meterHeight = 104.0f, edge = 16.0f, gap = 8.0f;
            const float meterTop = deck.getBottom() - 12.0f - meterHeight;
            const juce::Rectangle<float> inputMeter (deck.getX() + edge, meterTop, meterWidth, meterHeight);
            const juce::Rectangle<float> outputMeter (deck.getRight() - edge - meterWidth, meterTop,
                                                      meterWidth, meterHeight);
            paintMeter (g, inputMeter, proc.uiInputLevel.load (std::memory_order_relaxed), "INPUT, dB");
            paintMeter (g, outputMeter, proc.uiOutputLevel.load (std::memory_order_relaxed), "OUTPUT, dB");

            const float wowPosition = proc.uiWowPosition.load (std::memory_order_relaxed);
            const float dropout = proc.uiDropoutDepth.load (std::memory_order_relaxed);
            const float wowAmount = state.getRawParameterValue ("wow")->load();
            auto status = juce::Rectangle<float> (inputMeter.getRight() + gap, meterTop + 14.0f,
                                                  outputMeter.getX() - inputMeter.getRight() - gap * 2.0f,
                                                  meterHeight - 28.0f);
            g.setColour (juce::Colour (0xff0D1318));
            g.fillRoundedRectangle (status, 4.0f);
            auto rows = status.reduced (10.0f, 7.0f).toNearestInt();

            // Row 1: is the tape touching the head, or is a dropout happening now?
            auto contactRow = rows.removeFromTop (16);
            const bool lost = dropout > 0.02f;
            g.setColour (lost ? pui::takenOff : pui::after);
            g.fillEllipse (contactRow.removeFromLeft (12).withSizeKeepingCentre (8, 8).toFloat());
            g.setColour (pui::dim);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (lost ? "DROPOUT " + juce::String (juce::roundToInt (dropout * 100.0f)) + "%"
                             : juce::String ("TAPE CONTACT GOOD"),
                        contactRow.withTrimmedLeft (4), juce::Justification::centredLeft);

            // Row 2 and 3: where the slow drift (wow) has pushed the tape right
            // now: left of centre it plays early, right of centre late. The
            // marker swings as far as the Wow knob is turned up and rests in
            // the middle when Wow is 0.
            rows.removeFromTop (6);
            auto wowLabel = rows.removeFromTop (13);
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("early", wowLabel, juce::Justification::centredLeft);
            g.drawText ("late", wowLabel, juce::Justification::centredRight);
            g.setColour (pui::dim);
            g.drawText ("WOW DRIFT", wowLabel, juce::Justification::centred);
            rows.removeFromTop (4);
            const auto track = rows.removeFromTop (10).toFloat();
            const float trackY = track.getCentreY();
            g.setColour (pui::line);
            g.drawLine (track.getX(), trackY, track.getRight(), trackY, 1.0f);
            g.drawLine (track.getCentreX(), track.getY(), track.getCentreX(), track.getBottom(), 1.0f);
            const float markerX = track.getCentreX()
                + (wowPosition - 0.5f) * juce::jlimit (0.0f, 1.0f, wowAmount) * (track.getWidth() - 8.0f);
            g.setColour (pui::setPoint.withAlpha (wowAmount > 0.005f ? 1.0f : 0.45f));
            g.fillRoundedRectangle (markerX - 3.0f, track.getY(), 6.0f, track.getHeight(), 2.0f);

            g.setColour (juce::Colours::white.withAlpha (0.10f));
            g.drawRoundedRectangle (deck, 10.0f, 1.0f);
        }

        TapeMachineProcessor& proc; juce::TooltipWindow tooltipWindow { this, 600 };
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf, lnfAmber, lnfOxide, lnfCyan;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox typeBox, speedBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> typeAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> speedAttachment;
        juce::Rectangle<int> recordCard, transportCard, wearCard, outputCard, deckDisplay;
        juce::Rectangle<int> typeLabel, speedLabel;
        float lastReelPhase = 0.0f, shownReelPhase = 0.0f;   // display only
    };
}
