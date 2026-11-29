#pragma once

#include "Arpeggiator.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    class ArpeggiatorEditor : public juce::AudioProcessorEditor,
                              private juce::Timer
    {
        // A compact host-automatable editor for the 16 x four-value step lane.
        // Drawing it as one component keeps the interface readable and avoids
        // sixty-four tiny stock controls while every edit still goes through a
        // real APVTS parameter gesture.
        class StepGrid : public juce::Component,
                         public juce::SettableTooltipClient
        {
        public:
            StepGrid (juce::AudioProcessorValueTreeState& s, ArpeggiatorProcessor& p)
                : state (s), proc (p)
            {
                for (int i = 0; i < 16; ++i)
                {
                    const auto suffix = juce::String (i + 1).paddedLeft ('0', 2);
                    on[(size_t) i] = state.getRawParameterValue ("step_on_" + suffix);
                    pitch[(size_t) i] = state.getRawParameterValue ("step_pitch_" + suffix);
                    velocity[(size_t) i] = state.getRawParameterValue ("step_vel_" + suffix);
                    gate[(size_t) i] = state.getRawParameterValue ("step_gate_" + suffix);
                    onParameter[(size_t) i] = state.getParameter ("step_on_" + suffix);
                    pitchParameter[(size_t) i] = state.getParameter ("step_pitch_" + suffix);
                    velocityParameter[(size_t) i] = state.getParameter ("step_vel_" + suffix);
                    gateParameter[(size_t) i] = state.getParameter ("step_gate_" + suffix);
                }
                length = state.getRawParameterValue ("steplen");
                editEnabled = state.getRawParameterValue ("stepedit");
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                using namespace pui;
                const auto whole = getLocalBounds().toFloat();
                displayPanel (g, whole, 6.0f);

                auto labels = getLocalBounds().removeFromLeft (labelWidth);
                const int laneH = (getHeight() - headH) / 3;
                g.setColour (faint); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText ("Step", labels.removeFromTop (headH), juce::Justification::centred);
                g.drawText ("Pitch", labels.removeFromTop (laneH), juce::Justification::centred);
                g.drawText ("Velocity", labels.removeFromTop (laneH), juce::Justification::centred);
                g.drawText ("Gate", labels, juce::Justification::centred);

                const auto grid = gridBounds();
                const float cw = (float) grid.getWidth() / 16.0f;
                const int activeLength = juce::jlimit (1, 16, (int) length->load());
                const bool enabled = editEnabled->load() > 0.5f;
                const int play = proc.uiEditStep.load (std::memory_order_relaxed);

                for (int i = 0; i < 16; ++i)
                {
                    const float x = (float) grid.getX() + (float) i * cw;
                    auto cell = juce::Rectangle<float> (x, (float) grid.getY(), cw, (float) grid.getHeight());
                    const bool inRange = i < activeLength;
                    const bool stepOn = on[(size_t) i]->load() > 0.5f;
                    // With Step Edit off the whole grid is disabled and faded
                    // (pui::setActive), so its marks need only half as much
                    // again to look as quiet as a step past the length.
                    const float alpha = ! enabled ? 0.5f : (inRange ? 1.0f : 0.28f);

                    if (enabled && i == play && inRange)
                    {
                        g.setColour (accent.withAlpha (0.15f));
                        g.fillRect (cell);
                    }
                    g.setColour (line.withAlpha (0.35f));
                    g.drawVerticalLine ((int) x, cell.getY(), cell.getBottom());

                    auto header = cell.removeFromTop ((float) headH);
                    g.setColour ((stepOn ? accent2 : faint).withAlpha (alpha));
                    g.fillEllipse (header.getCentreX() - 2.5f, header.getY() + 3.0f, 5.0f, 5.0f);
                    g.setFont (juce::FontOptions (10.0f));
                    g.drawText (juce::String (i + 1), header.withTrimmedTop (9.0f), juce::Justification::centred);

                    auto pitchLane = cell.removeFromTop ((float) laneH).reduced (3.0f, 3.0f);
                    const float pn = (pitch[(size_t) i]->load() + 12.0f) / 24.0f;
                    const float py = pitchLane.getBottom() - pn * pitchLane.getHeight();
                    g.setColour (line.withAlpha (0.28f));
                    g.drawHorizontalLine ((int) pitchLane.getCentreY(), pitchLane.getX(), pitchLane.getRight());
                    g.setColour ((stepOn ? accent : faint).withAlpha (alpha));
                    g.fillRoundedRectangle (pitchLane.getX(), py - 2.0f, pitchLane.getWidth(), 4.0f, 2.0f);

                    auto velocityLane = cell.removeFromTop ((float) laneH).reduced (4.0f, 4.0f);
                    const float vn = juce::jlimit (0.0f, 1.0f, (velocity[(size_t) i]->load() - 0.25f) / 1.25f);
                    auto vb = velocityLane.withTop (velocityLane.getBottom() - velocityLane.getHeight() * vn);
                    g.setColour ((stepOn ? accent2 : faint).withAlpha (0.72f * alpha));
                    g.fillRoundedRectangle (vb, 2.0f);

                    auto gateLane = cell.reduced (3.0f, 5.0f);
                    const float gn = juce::jlimit (0.0f, 1.0f, (gate[(size_t) i]->load() - 0.1f) / 0.9f);
                    g.setColour ((stepOn ? accent2 : faint).withAlpha (0.72f * alpha));
                    g.fillRoundedRectangle (gateLane.withWidth (gateLane.getWidth() * gn), 2.0f);
                }

                g.setColour (line.withAlpha (0.45f));
                g.drawRoundedRectangle (whole.reduced (0.5f), 6.0f, 1.0f);
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                if (! isEnabled()) return;   // Step Edit is off: the arp ignores the grid
                const int column = columnAt (e.position.x);
                if (column < 0) return;
                const int lane = laneAt (e.position.y);
                if (lane == 0)
                {
                    auto* parameter = onParameter[(size_t) column];
                    parameter->beginChangeGesture();
                    parameter->setValueNotifyingHost (on[(size_t) column]->load() > 0.5f ? 0.0f : 1.0f);
                    parameter->endChangeGesture();
                    repaint();
                    return;
                }
                beginGesture (column, lane);
                applyDrag (e);
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (! isEnabled()) return;
                const int column = columnAt (e.position.x);
                const int lane = laneAt (e.position.y);
                if (column < 0 || lane <= 0) return;
                if (column != gestureColumn || lane != gestureLane)
                    beginGesture (column, lane);
                applyDrag (e);
            }

            void mouseUp (const juce::MouseEvent&) override { endGesture(); }

        private:
            juce::Rectangle<int> gridBounds() const { return getLocalBounds().withTrimmedLeft (labelWidth); }

            int columnAt (float x) const
            {
                const auto grid = gridBounds();
                if (x < (float) grid.getX() || x >= (float) grid.getRight()) return -1;
                return juce::jlimit (0, 15, (int) ((x - (float) grid.getX()) * 16.0f / (float) grid.getWidth()));
            }

            int laneAt (float y) const
            {
                if (y < (float) headH) return 0;
                const float laneH = (float) (getHeight() - headH) / 3.0f;
                return juce::jlimit (1, 3, 1 + (int) ((y - (float) headH) / laneH));
            }

            juce::RangedAudioParameter* parameterFor (int column, int lane) const
            {
                if (lane == 1) return pitchParameter[(size_t) column];
                if (lane == 2) return velocityParameter[(size_t) column];
                return gateParameter[(size_t) column];
            }

            void beginGesture (int column, int lane)
            {
                endGesture();
                gestureColumn = column;
                gestureLane = lane;
                gestureParameter = parameterFor (column, lane);
                gestureParameter->beginChangeGesture();
            }

            void endGesture()
            {
                if (gestureParameter != nullptr) gestureParameter->endChangeGesture();
                gestureParameter = nullptr;
                gestureColumn = gestureLane = -1;
            }

            void applyDrag (const juce::MouseEvent& e)
            {
                if (gestureParameter == nullptr) return;
                const float laneH = (float) (getHeight() - headH) / 3.0f;
                const float top = (float) headH + (float) (gestureLane - 1) * laneH;
                const float normal = juce::jlimit (0.0f, 1.0f, 1.0f - (e.position.y - top) / laneH);
                float actual = 0.0f;
                if (gestureLane == 1) actual = std::round (-12.0f + normal * 24.0f);
                else if (gestureLane == 2) actual = 0.25f + normal * 1.25f;
                else actual = 0.1f + normal * 0.9f;
                gestureParameter->setValueNotifyingHost (gestureParameter->convertTo0to1 (actual));
                repaint();
            }

            static constexpr int labelWidth = 54;   // room for "Velocity" at 10 pt
            // The row of step on / off cells along the top is pressed, so it
            // is a full-size control; so is each of the sixteen columns.
            static constexpr int headH = pui::knobgrid::control;
            juce::AudioProcessorValueTreeState& state;
            ArpeggiatorProcessor& proc;
            std::atomic<float>* length = nullptr;
            std::atomic<float>* editEnabled = nullptr;
            std::array<std::atomic<float>*, 16> on {}, pitch {}, velocity {}, gate {};
            std::array<juce::RangedAudioParameter*, 16> onParameter {}, pitchParameter {},
                                                         velocityParameter {}, gateParameter {};
            juce::RangedAudioParameter* gestureParameter = nullptr;
            int gestureColumn = -1, gestureLane = -1;
        };

    public:
        explicit ArpeggiatorEditor (ArpeggiatorProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState()), stepGrid (state, p)
        {
            setLookAndFeel (&lnf);
            for (auto* c : { &rateBox, &modeBox })
            {
                c->setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
                c->setColour (juce::ComboBox::textColourId, pui::text);
                c->setColour (juce::ComboBox::outlineColourId, pui::line);
                addAndMakeVisible (*c);
            }
            rateBox.addItemList ({ "1/4", "1/4T", "1/8", "1/8.", "1/8T", "1/16", "1/16.", "1/16T", "1/32" }, 1);
            modeBox.addItemList ({ "Up", "Down", "Up-Down", "Down-Up", "As Played", "Random" }, 1);
            rateAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "rate", rateBox);
            modeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "mode", modeBox);

            configureToggle (holdButton, "HOLD");
            configureToggle (stepEditButton, "STEP EDIT");
            holdAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "hold", holdButton);
            stepEditAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "stepedit", stepEditButton);

            const char* ids[] = { "octaves", "gate", "swing", "velocity", "esteps",
                                  "epulses", "ratchet", "steplen", "chord", "strum" };
            // Steps and Pulses are the Euclidean rhythm; Length is how much
            // of the step grid plays; Chord is how many voices sound at once.
            const char* labels[] = { "Octaves", "Gate", "Swing", "Velocity", "Euclid steps",
                                     "Euclid hits", "Ratchet", "Grid length", "Chord voices", "Strum" };
            for (int i = 0; i < 10; ++i) addKnob (ids[i], labels[i]);

            // What each number is. Gate is the share of the step a note is
            // held for, Swing how far every second step is pushed late (as a
            // share of the step), Velocity a scale on the played velocity,
            // Strum the delay between a chord's voices. Octaves, Steps,
            // Pulses, Length and Chord are plain counts.
            pui::showAsPercent (*knobs["gate"].slider);
            pui::showAsPercent (*knobs["swing"].slider);
            pui::showAsPercent (*knobs["velocity"].slider);
            pui::showUnit (*knobs["ratchet"].slider, "x");
            pui::showUnit (*knobs["strum"].slider, " ms");

            // The step grid and its Length only play while STEP EDIT is on;
            // Pulses spreads its hits over Steps, so one step leaves nothing
            // to spread; Strum delays a chord's later voices, so one voice
            // leaves nothing to delay.
            stepEditParam = state.getRawParameterValue ("stepedit");
            euclidStepsParam = state.getRawParameterValue ("esteps");
            chordParam = state.getRawParameterValue ("chord");
            knobs["esteps"].slider->setTooltip ("Length of the Euclidean rhythm, in steps of Rate. 1 plays every step.");
            knobs["epulses"].slider->setTooltip ("How many of the Euclid steps play a note, spread as evenly as they go; the rest are rests. "
                                                 "Only used while Euclid steps is 2 or more.");
            knobs["ratchet"].slider->setTooltip ("How many times each step's note repeats within the step.");
            knobs["steplen"].slider->setTooltip ("How many of the step grid's 16 steps play. Only used while STEP EDIT is on.");
            knobs["chord"].slider->setTooltip ("How many of the held notes sound together on each step.");
            knobs["strum"].slider->setTooltip ("Delay between a chord's voices; negative reverses their order. Only used while Chord voices is 2 or more.");
            stepGrid.setTooltip ("The programmable steps. Only used while STEP EDIT is on.");
            updateActiveControls();

            addAndMakeVisible (stepGrid);
            // Wide enough for the grid's sixteen columns to be 36 px each:
            // margins 24, controls 326, gap 12, card padding 24, lane names 54.
            setSize (24 + 326 + 12 + 24 + 54 + 16 * pui::knobgrid::control, 534);
            startTimerHz (30);
        }

        ~ArpeggiatorEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActiveControls(); repaint(); stepGrid.repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Arpeggiator", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 MIDI"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, patternCard.toFloat());
            head (g, controlsCard, "PATTERN");
            head (g, patternCard, "NOTES PLAYING NOW, AND THE STEP GRID");

            for (auto& [id, k] : knobs)
            {
                juce::ignoreUnused (id);
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Rate", rateLabel, juce::Justification::centred);
            g.drawText ("Mode", modeLabel, juce::Justification::centred);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Click a step number to rest it  |  drag a lane up or down to set it",
                        legendArea, juce::Justification::centredLeft);

            paintPattern (g, patternArea);
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (326); body.removeFromLeft (12);
            patternCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (20);
            auto comboRow = cc.removeFromTop (52);
            auto rc = comboRow.removeFromLeft (comboRow.getWidth() / 2);
            rateLabel = rc.removeFromTop (13); rateBox.setBounds (rc.reduced (3, 0).withHeight (36));
            modeLabel = comboRow.removeFromTop (13); modeBox.setBounds (comboRow.reduced (3, 0).withHeight (36));
            cc.removeFromTop (10);

            const juce::String order[] = { "octaves", "gate", "swing", "velocity",
                                            "esteps", "epulses", "ratchet", "steplen",
                                            "chord", "strum" };
            // Each cell: the name, the dial straight under it, its read-out
            // straight under that, then the gap to the next row's name.
            auto knobRows = cc.removeFromTop (3 * 100);
            const int cw = knobRows.getWidth() / 4;
            const int rh = knobRows.getHeight() / 3;
            for (int i = 0; i < 10; ++i)
            {
                juce::Rectangle<int> cell (knobRows.getX() + (i % 4) * cw,
                                           knobRows.getY() + (i / 4) * rh, cw, rh);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (14);
                k.slider->setBounds (cell.removeFromTop (56 + 13).reduced (4, 0));
            }
            cc.removeFromTop (14);
            auto buttons = cc.removeFromTop (38).reduced (18, 1);
            holdButton.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (3, 0));
            stepEditButton.setBounds (buttons.reduced (3, 0));

            auto pc = patternCard.reduced (12); pc.removeFromTop (20);
            patternArea = pc.removeFromTop (154);
            pc.removeFromTop (8);
            legendArea = pc.removeFromTop (16);
            pc.removeFromTop (4);
            stepGrid.setBounds (pc);
        }

    private:
        // With STEP EDIT off the processor never reads the grid's steps or
        // its length, so both are disabled and faded; so are Pulses with one
        // Euclid step (every step fires) and Strum with one chord voice.
        void updateActiveControls()
        {
            const bool stepEdit = stepEditParam != nullptr && stepEditParam->load() > 0.5f;
            pui::setActive (stepGrid, stepEdit);
            pui::setActive (*knobs["steplen"].slider, stepEdit);
            pui::setActive (*knobs["epulses"].slider,
                            euclidStepsParam != nullptr && (int) euclidStepsParam->load() > 1);
            pui::setActive (*knobs["strum"].slider,
                            chordParam != nullptr && (int) chordParam->load() > 1);
        }

        void configureToggle (juce::TextButton& button, const juce::String& text)
        {
            button.setButtonText (text);
            button.setClickingTogglesState (true);
            button.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            button.setColour (juce::TextButton::buttonOnColourId, pui::accent2);
            button.setColour (juce::TextButton::textColourOffId, pui::dim);
            button.setColour (juce::TextButton::textColourOnId, pui::bg0);
            addAndMakeVisible (button);
        }

        void paintPattern (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto r = area.toFloat();
            displayPanel (g, r, 6.0f);

            const int len = juce::jlimit (0, ArpeggiatorProcessor::uiMax, proc.uiPatternLen.load (std::memory_order_relaxed));
            if (len == 0)
            {
                g.setColour (faint); g.setFont (juce::FontOptions (12.0f));
                g.drawText ("hold a chord to arpeggiate", r, juce::Justification::centred);
                return;
            }

            const int step = proc.uiStep.load (std::memory_order_relaxed);
            const int voiceCount = juce::jmin (proc.uiVoices.load (std::memory_order_relaxed), len);
            int lo = proc.uiLow.load (std::memory_order_relaxed);
            int hi = proc.uiHigh.load (std::memory_order_relaxed);
            if (hi <= lo) { lo -= 6; hi += 6; }
            const float span = (float) (hi - lo) + 2.0f;
            const float cellW = r.getWidth() / (float) len;
            const float top = r.getY() + 6.0f, bot = r.getBottom() - 6.0f, h = bot - top;

            for (int i = 0; i < len; ++i)
            {
                const int note = proc.uiPattern[(size_t) i].load (std::memory_order_relaxed);
                const float x = r.getX() + (float) i * cellW;
                const bool cur = (i == step);
                bool chordVoice = false;
                for (int v = 0; v < voiceCount; ++v) chordVoice = chordVoice || i == ((step + v) % len);

                if (cur) { g.setColour (accent.withAlpha (0.16f)); g.fillRect (x, r.getY(), cellW, r.getHeight()); }
                g.setColour (line.withAlpha (0.25f)); g.drawVerticalLine ((int) x, r.getY(), r.getBottom());

                const float ny = bot - ((float) (note - lo) + 1.0f) / span * h;
                auto cell = juce::Rectangle<float> (x + 2.0f, ny - 6.0f, juce::jmax (2.0f, cellW - 4.0f), 12.0f);
                g.setColour (chordVoice ? accent2 : accent.withAlpha (0.76f));
                g.fillRoundedRectangle (cell, 3.0f);
                if (chordVoice) { g.setColour (accent2.withAlpha (0.3f)); g.drawRoundedRectangle (cell.expanded (2.0f), 4.0f, 1.5f); }
            }

            const float px = r.getX() + ((float) step + 0.5f) * cellW;
            g.setColour (text.withAlpha (0.3f)); g.drawVerticalLine ((int) px, r.getY(), r.getBottom());
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String (len) + " notes  |  " + juce::String (voiceCount) + " voice" + (voiceCount == 1 ? "" : "s"),
                        (int) r.getX() + 5, (int) r.getY() + 2, 180, 13, juce::Justification::left);
        }

        void head (juce::Graphics& g, juce::Rectangle<int> c, const juce::String& t)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (t, c.getX() + 12, c.getY() + 7, c.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label; juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 58, 13);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        ArpeggiatorProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox rateBox, modeBox;
        juce::TextButton holdButton, stepEditButton;
        StepGrid stepGrid;
        std::atomic<float>* stepEditParam = nullptr;
        std::atomic<float>* euclidStepsParam = nullptr;
        std::atomic<float>* chordParam = nullptr;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> rateAttach, modeAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> holdAttach, stepEditAttach;
        juce::Rectangle<int> controlsCard, patternCard, rateLabel, modeLabel, patternArea, legendArea;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArpeggiatorEditor)
    };
}
