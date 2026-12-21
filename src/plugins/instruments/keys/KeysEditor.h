#pragma once

#include "Keys.h"
#include "core/PluginUI.h"

#include <array>
#include <memory>
#include <vector>

namespace dishsoap
{
    class KeysEditor final : public juce::AudioProcessorEditor,
                             private juce::Timer
    {
    public:
        explicit KeysEditor (KeysProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), keysProcessor (processorToUse),
              parameters (processorToUse.apvts), graph (parameters), rotaryDisplay (processorToUse)
        {
            setLookAndFeel (&look);
            setTitle ("Dish Soap Keys");
            setDescription ("Six-operator FM and tonewheel keyboard instrument");

            setupChoice (engine, "engine", engineAttachment);
            engine.setTitle ("Engine");
            engine.onChange = [this] { updatePage(); };
            setupChoice (algorithm, "algorithm", algorithmAttachment);
            setupChoice (percussionHarmonic, "percharm", percussionAttachment);
            setupChoice (rotaryMode, "rotary", rotaryAttachment);

            common.push_back (std::make_unique<Knob> (parameters, "tone", "TONE", pui::accent2));
            common.push_back (std::make_unique<Knob> (parameters, "width", "WIDTH", pui::accent));
            common.push_back (std::make_unique<Knob> (parameters, "drive", "WARMTH", pui::warn));
            common.push_back (std::make_unique<Knob> (parameters, "fxchorus", "CHORUS", pui::accent));
            common.push_back (std::make_unique<Knob> (parameters, "room", "ROOM", pui::accent2));
            common.push_back (std::make_unique<Knob> (parameters, "level", "OUTPUT", juce::Colour (0xff54E6A5)));
            for (auto& control : common) addAndMakeVisible (*control);

            feedback = std::make_unique<Knob> (parameters, "feedback", "FEEDBACK", pui::warn);
            addAndMakeVisible (*feedback);
            addAndMakeVisible (graph);
            for (int op = 1; op <= 6; ++op)
            {
                operators[(size_t) (op - 1)] = std::make_unique<OperatorCard> (parameters, op);
                addAndMakeVisible (*operators[(size_t) (op - 1)]);
            }
            detail = std::make_unique<OperatorDetail> (parameters);
            addAndMakeVisible (*detail);

            const juce::String footage[] { "16'", juce::String::fromUTF8 ("5⅓'"), "8'", "4'", juce::String::fromUTF8 ("2⅔'"), "2'", juce::String::fromUTF8 ("1⅗'"), juce::String::fromUTF8 ("1⅓'"), "1'" };
            for (int i = 0; i < 9; ++i)
            {
                drawbars[(size_t) i] = std::make_unique<Drawbar> (parameters, i + 1, footage[i]);
                addAndMakeVisible (*drawbars[(size_t) i]);
            }
            organControls.push_back (std::make_unique<Knob> (parameters, "click", "KEY CLICK", pui::warn));
            organControls.push_back (std::make_unique<Knob> (parameters, "leakage", "LEAKAGE", pui::dim));
            organControls.push_back (std::make_unique<Knob> (parameters, "percussion", "PERCUSSION", pui::accent2));
            organControls.push_back (std::make_unique<Knob> (parameters, "chorus", "CHORUS VIBRATO", pui::accent));
            organControls.push_back (std::make_unique<Knob> (parameters, "rotarymix", "ROTARY MIX", juce::Colour (0xff54E6A5)));
            for (auto& control : organControls) addAndMakeVisible (*control);
            addAndMakeVisible (rotaryDisplay);

            common[1]->setTooltip ("Stereo width of the FM engine. Applies when Engine is FM; the tonewheel engine is mono into its rotary cabinet");
            common[2]->setTooltip ("Analog preamp warmth and subtle tube saturation.");
            common[3]->setTooltip ("Built-in stereo ensemble chorus for wide lush electric pianos and bells.");
            common[4]->setTooltip ("Built-in studio room reverb.");
            feedback->setTooltip ("Feedback on operator 6. Applies when operator 6 reaches the output: its Index (its Level in Additive) and the operators it feeds are above zero");
            percussionHarmonic.setTooltip ("Percussion harmonic: applies when Percussion is above zero");
            algorithm.setTooltip ("How the six operators are connected: which ones modulate others and which are heard");
            rotaryMode.setTooltip ("Rotary speed: applies when Rotary Mix is above zero");

            updatePage();
            updateActive();
            setResizable (false, false);
            setSize (1040, 686);
            startTimerHz (30);
        }

        ~KeysEditor() override
        {
            stopTimer();
            setLookAndFeel (nullptr);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());

            // The header card first, then the logo, name and tagline on top
            // of it, with the ENGINE caption beside its drop-down.
            pui::card (g, engineBounds.toFloat());
            g.setColour (showFm ? pui::accent : pui::accent2);
            g.fillRoundedRectangle (engineBounds.toFloat().withWidth (4.0f), 2.0f);

            const int headerY = engineBounds.getY(), headerH = engineBounds.getHeight();
            const float logoX = (float) engineBounds.getX() + 14.0f;
            const float logoY = (float) engineBounds.getCentreY() - 11.0f;
            g.setGradientFill ({ pui::accent2, logoX + 1.0f, logoY + 1.0f,
                                 pui::accent, logoX + 22.0f, logoY + 22.0f, false });
            g.fillRoundedRectangle (logoX, logoY, 22.0f, 22.0f, 5.0f);
            g.setColour (pui::bg0);
            for (int key = 0; key < 4; ++key)
                g.fillRect (logoX + 4.0f + (float) key * 4.0f, logoY + 5.0f, 3.0f, 12.0f);
            g.setColour (pui::text);
            g.setFont (juce::FontOptions (20.0f).withStyle ("Bold"));
            g.drawText ("Keys", engineBounds.getX() + 46, headerY, 120, headerH,
                        juce::Justification::centredLeft);

            const int captionRight = engine.getX() - 8;
            g.setColour (pui::dim);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("ENGINE", captionRight - 60, headerY, 60, headerH,
                        juce::Justification::centredRight);
            g.setColour (pui::faint);
            const int taglineX = engineBounds.getX() + 170;
            g.drawText (showFm ? juce::String::fromUTF8 ("SIX OPERATOR FM  •  VELOCITY SCULPTED  •  MPE READY")
                               : juce::String::fromUTF8 ("NINE DRAWBARS  •  TONEWHEEL  •  DUAL ROTOR"),
                        taglineX, headerY, captionRight - 60 - 14 - taglineX, headerH,
                        juce::Justification::centredRight);

            pui::card (g, mainBounds.toFloat());
            pui::card (g, commonBounds.toFloat());
            drawTitle (g, mainBounds, showFm ? "FM ALGORITHM" : "DRAWBARS",
                       showFm ? pui::accent : pui::accent2);
            drawTitle (g, commonBounds, "MASTER", juce::Colour (0xff54E6A5));

            if (showFm)
            {
                pui::card (g, operatorBounds.toFloat());
                pui::card (g, detailBounds.toFloat());
                drawTitle (g, operatorBounds, juce::String::fromUTF8 ("OPERATORS — RATIO / INDEX / LEVEL"), pui::accent);
                drawTitle (g, detailBounds, "ONE OPERATOR: PITCH, ENVELOPE AND RESPONSE", pui::accent2);
                g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText ("ALGORITHM", algorithm.getX() + 2, algorithm.getY() - 14,
                            algorithm.getWidth(), 12, juce::Justification::centredLeft);
            }
            else
            {
                pui::card (g, organControlBounds.toFloat());
                drawTitle (g, organControlBounds, "CLICK, PERCUSSION, CHORUS AND ROTARY", pui::accent2);
                // What the two drop-downs choose.
                g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f));
                g.drawText ("Percussion harmonic", percussionHarmonic.getX(), percussionHarmonic.getY() - 13,
                            percussionHarmonic.getWidth(), 12, juce::Justification::centredLeft);
                g.drawText ("Rotary speed", rotaryMode.getX(), rotaryMode.getY() - 12,
                            rotaryMode.getWidth(), 12, juce::Justification::centredLeft);
                drawKeyboard (g, keyboardBounds);
            }
        }

        void resized() override
        {
            auto area = getLocalBounds();
            auto header = area.removeFromTop (54);
            engine.setBounds (header.removeFromRight (190).reduced (12, 9));
            area.reduce (12, 8);
            engineBounds = { 12, 8, getWidth() - 24, 46 };

            commonBounds = area.removeFromRight (198);
            area.removeFromRight (10);
            mainBounds = area.removeFromTop (184);
            auto commonInner = commonBounds.reduced (10, 30);
            layoutVertical (common, commonInner);

            if (showFm)
            {
                // The algorithm under its caption, the feedback dial, then
                // the picture of the algorithm.
                auto graphArea = mainBounds.reduced (12, 0).withTrimmedTop (24).withTrimmedBottom (10);
                auto choiceArea = graphArea.removeFromLeft (170);
                choiceArea.removeFromTop (14);
                algorithm.setBounds (choiceArea.removeFromTop (36));
                choiceArea.removeFromTop (6);
                feedback->setBounds (choiceArea);
                graph.setBounds (graphArea.reduced (4, 0).withTrimmedLeft (4));

                area.removeFromTop (10);
                operatorBounds = area.removeFromTop (240);
                auto ops = operatorBounds.reduced (10, 28);
                const int width = (ops.getWidth() - 40) / 6;
                for (int i = 0; i < 6; ++i)
                {
                    operators[(size_t) i]->setBounds (ops.removeFromLeft (width));
                    if (i < 5) ops.removeFromLeft (8);
                }
                area.removeFromTop (10);
                detailBounds = area;
                detail->setBounds (detailBounds.reduced (10, 28));
                organControlBounds = keyboardBounds = {};
            }
            else
            {
                auto bars = mainBounds.reduced (12, 28);
                const int width = (bars.getWidth() - 40) / 9;
                for (int i = 0; i < 9; ++i)
                {
                    drawbars[(size_t) i]->setBounds (bars.removeFromLeft (width));
                    if (i < 8) bars.removeFromLeft (5);
                }
                area.removeFromTop (10);
                organControlBounds = area.removeFromTop (210);
                auto controls = organControlBounds.reduced (12, 30);
                auto left = controls.removeFromLeft (controls.getWidth() * 62 / 100);
                const int knobWidth = left.getWidth() / (int) organControls.size();
                for (auto& control : organControls) control->setBounds (left.removeFromLeft (knobWidth));
                auto choices = controls.removeFromLeft (124);
                percussionHarmonic.setBounds (choices.removeFromTop (36));
                choices.removeFromTop (12);
                rotaryMode.setBounds (choices.removeFromTop (36));
                rotaryDisplay.setBounds (controls.reduced (8, 0));
                area.removeFromTop (10);
                keyboardBounds = area;
                operatorBounds = detailBounds = {};
            }
        }

    private:
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

        class Knob final : public juce::Component
        {
        public:
            Knob (juce::AudioProcessorValueTreeState& state, const char* id,
                  juce::String name, juce::Colour colour) : label (std::move (name))
            {
                look.arc = colour;
                slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, 15);
                slider.setLookAndFeel (&look);
                slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
                slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    state, id, slider);
                showUnits (id);
                addAndMakeVisible (slider);
                setTitle (label);
            }
            ~Knob() override { slider.setLookAndFeel (nullptr); }
            // Fades the dial while the current settings leave it unused.
            void setActive (bool active) { pui::setActive (slider, active); }
            void setTooltip (const juce::String& tip) { slider.setTooltip (tip); }
            void paint (juce::Graphics& g) override
            {
                g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (label, 0, labelTop, getWidth(), 14, juce::Justification::centred);
            }
            // The name, the dial and its read-out stacked with no gaps, as
            // big as the room allows (less a row gap, so a read-out never
            // touches the next knob's name) and centred in it, so the
            // read-out is always right under its dial.
            void resized() override
            {
                const int dial = juce::jmax (0, juce::jmin (getWidth(),
                                                            getHeight() - 12 - 15 - pui::knobgrid::rowGap));
                labelTop = juce::jmax (0, (getHeight() - (12 + dial + 15)) / 2);
                slider.setBounds (0, labelTop + 12, getWidth(), dial + 15);
            }
        private:
            // What the read-out's number is, as the processor uses it. Called
            // once the attachment exists, since that installs the plain number.
            void showUnits (const juce::String& id)
            {
                if (id == "tone")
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
                else if (id == "leakage")
                {
                    // Runs 0 to 15%, so it keeps a decimal.
                    slider.textFromValueFunction = [] (double value) { return juce::String (value * 100.0, 1) + "%"; };
                    slider.valueFromTextFunction = [] (const juce::String& text)
                    {
                        return text.retainCharacters ("-0123456789.").getDoubleValue() / 100.0;
                    };
                    slider.updateText();
                }
                else
                    pui::showAsPercent (slider);
            }
            pui::ArcKnobLNF look;
            juce::Slider slider;
            juce::String label;
            int labelTop = 0;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
        };

        class OperatorCard final : public juce::Component
        {
        public:
            OperatorCard (juce::AudioProcessorValueTreeState& state, int number) : op (number)
            {
                const auto base = "op" + juce::String (op);
                setup (ratio, base + "ratio", state, 60);
                setup (index, base + "index", state, 48);
                setup (level, base + "level", state, 42);
                // Ratio multiplies the played note's frequency; Level is how
                // much of the operator is heard. Index is a bare modulation
                // index and stays a plain number.
                pui::showUnit (ratio, "x");
                pui::showAsPercent (level);
                ratio.setTooltip ("Ratio: applies when this operator's mode is Ratio; in Fixed mode it runs at its Fixed Hz");
                index.setTooltip ("Index: how hard this operator modulates the one it feeds. Applies when the algorithm uses it as a modulator");
                level.setTooltip ("Level: how loud this operator is heard. Applies when the algorithm sends it to the output");
            }

            // Fades what the algorithm and the operator's mode leave unused:
            // a modulator's Level, a carrier's Index, and Ratio in Fixed mode.
            void updateActive (bool isCarrier, bool isModulator, bool fixedMode)
            {
                pui::setActive (ratio, ! fixedMode);
                pui::setActive (index, isModulator);
                pui::setActive (level, isCarrier);
            }
            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                g.setGradientFill ({ pui::panelHi, r.getX(), r.getY(), pui::panel, r.getX(), r.getBottom(), false });
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (op % 2 ? pui::accent : pui::accent2);
                g.fillRoundedRectangle (r.withHeight (3.0f), 2.0f);
                g.setFont (juce::FontOptions (11.0f).withStyle ("Bold"));
                g.drawText ("OPERATOR " + juce::String (op), 0, 7, getWidth(), 16, juce::Justification::centred);
                g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
                g.drawText ("RATIO", 0, 28, getWidth(), 12, juce::Justification::centred);
                g.drawText ("INDEX", 0, 78, getWidth(), 12, juce::Justification::centred);
                g.drawText ("LEVEL", 0, 128, getWidth(), 12, juce::Justification::centred);
            }
            void resized() override
            {
                ratio.setBounds (8, 40, getWidth() - 16, 36);
                index.setBounds (8, 90, getWidth() - 16, 36);
                level.setBounds (8, 140, getWidth() - 16, 36);
            }
        private:
            void setup (juce::Slider& slider, const juce::String& id,
                        juce::AudioProcessorValueTreeState& state, int textWidth)
            {
                slider.setSliderStyle (juce::Slider::LinearHorizontal);
                slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, textWidth, 14);
                slider.setColour (juce::Slider::trackColourId, op % 2 ? pui::accent : pui::accent2);
                slider.setColour (juce::Slider::backgroundColourId, pui::line);
                addAndMakeVisible (slider);
                attachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    state, id, slider));
            }
            int op = 1;
            juce::Slider ratio, index, level;
            std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> attachments;
        };

        class OperatorDetail final : public juce::Component
        {
        public:
            explicit OperatorDetail (juce::AudioProcessorValueTreeState& stateToUse) : state (stateToUse)
            {
                for (int i = 1; i <= 6; ++i) selector.addItem ("Operator " + juce::String (i), i);
                selector.setSelectedId (1, juce::dontSendNotification);
                selector.onChange = [this] { bind(); };
                addAndMakeVisible (selector);
                const char* labels[] { "FIXED PITCH", "ATTACK", "DECAY", "SUSTAIN", "RELEASE", "VELOCITY", "KEY SCALE" };
                for (int i = 0; i < 7; ++i)
                {
                    knobs[(size_t) i].setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                    knobs[(size_t) i].setTextBoxStyle (juce::Slider::TextBoxBelow, false, 68, 14);
                    knobs[(size_t) i].setColour (juce::Slider::rotarySliderFillColourId,
                                                 i % 2 ? pui::accent : pui::accent2);
                    // Read-outs like every other dial's: dim text, no box.
                    knobs[(size_t) i].setColour (juce::Slider::textBoxTextColourId, pui::dim);
                    knobs[(size_t) i].setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                    labelsText[(size_t) i] = labels[i];
                    addAndMakeVisible (knobs[(size_t) i]);
                }
                mode.addItemList ({ "Ratio", "Fixed" }, 1);
                addAndMakeVisible (mode);
                selector.setTooltip ("Which operator the controls on the right edit");
                mode.setTooltip ("Ratio: the operator's pitch follows the played note times its Ratio. Fixed: it stays at its Fixed pitch");
                knobs[0].setTooltip ("Fixed pitch, in Hz: applies when this operator's tuning is Fixed; in Ratio it follows the played note");
                bind();
            }

            // Fixed Hz is only used by an operator in Fixed mode.
            void updateActive()
            {
                const auto base = "op" + juce::String (selector.getSelectedId());
                pui::setActive (knobs[0], state.getRawParameterValue (base + "mode")->load() > 0.5f);
            }
            void paint (juce::Graphics& g) override
            {
                g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                // What the two drop-downs choose.
                g.drawText ("OPERATOR", selector.getX() + 2, selector.getY() - 14, selector.getWidth(), 12,
                            juce::Justification::centredLeft);
                g.drawText ("TUNING", mode.getX() + 2, mode.getY() - 14, mode.getWidth(), 12,
                            juce::Justification::centredLeft);
                const int x0 = 250, width = (getWidth() - x0) / 7;
                for (int i = 0; i < 7; ++i)
                    g.drawText (labelsText[(size_t) i], x0 + i * width, 0, width, 13,
                                juce::Justification::centred);
            }
            void resized() override
            {
                selector.setBounds (0, 16, 130, 36);
                mode.setBounds (140, 16, 100, 36);
                const int x0 = 250, width = (getWidth() - x0) / 7;
                for (int i = 0; i < 7; ++i)
                    knobs[(size_t) i].setBounds (x0 + i * width, 10, width, getHeight() - 10);
            }
        private:
            void bind()
            {
                sliderAttachments = {};
                modeAttachment.reset();
                const auto base = "op" + juce::String (selector.getSelectedId());
                const char* suffix[] { "freq", "att", "dec", "sus", "rel", "vel", "key" };
                for (int i = 0; i < 7; ++i)
                    sliderAttachments[(size_t) i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                        state, base + suffix[i], knobs[(size_t) i]);
                modeAttachment = std::make_unique<ComboAttachment> (state, base + "mode", mode);
                // Each new attachment installs the plain number again, so the
                // units go back on after every rebinding.
                pui::showAsFrequency (knobs[0]);                         // fixed Hz
                pui::showUnit (knobs[1], " s");                          // attack
                pui::showUnit (knobs[2], " s");                          // decay
                pui::showAsPercent (knobs[3]);                           // sustain
                pui::showUnit (knobs[4], " s");                          // release
                pui::showAsPercent (knobs[5]);                           // velocity
                pui::showAsPercent (knobs[6]);                           // key scale
                updateActive();
            }
            juce::AudioProcessorValueTreeState& state;
            juce::ComboBox selector, mode;
            std::array<juce::Slider, 7> knobs;
            std::array<juce::String, 7> labelsText;
            std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 7> sliderAttachments;
            std::unique_ptr<ComboAttachment> modeAttachment;
        };

        class Drawbar final : public juce::Component
        {
        public:
            Drawbar (juce::AudioProcessorValueTreeState& state, int number, juce::String footage)
                : label (std::move (footage))
            {
                slider.setSliderStyle (juce::Slider::LinearVertical);
                slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                slider.setRange (0.0, 1.0);
                slider.setColour (juce::Slider::trackColourId,
                    number == 1 || number == 2 ? juce::Colour (0xff7B4A35)
                                               : number == 3 ? juce::Colours::black : pui::faint);
                slider.setColour (juce::Slider::thumbColourId,
                    number == 1 || number == 2 ? juce::Colour (0xffB96A45)
                                               : number == 3 ? pui::text : pui::dim);
                attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    state, "draw" + juce::String (number), slider);
                // The read-out is painted here, so it follows the drawbar.
                slider.onValueChange = [this] { repaint(); };
                addAndMakeVisible (slider);
            }
            void paint (juce::Graphics& g) override
            {
                // The pipe length on the left, how far the bar is out on the right.
                const int half = getWidth() / 2;
                g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (label, 0, 0, half - 3, 16, juce::Justification::centredRight);
                g.setColour (pui::text); g.setFont (juce::FontOptions (10.5f));
                g.drawText (juce::String (juce::roundToInt (slider.getValue() * 100.0)) + "%",
                            half + 3, 0, getWidth() - half - 3, 16, juce::Justification::centredLeft);

                // Nine ticks, eighths of the travel, placed where the handle
                // really sits: the bottom tick is 0% and the top one 100%.
                if (slider.getHeight() <= 0) return;
                for (int i = 0; i <= 8; ++i)
                {
                    const int y = slider.getY() + juce::roundToInt (slider.getPositionOfValue ((double) i / 8.0));
                    g.setColour (i == 0 || i == 8 ? pui::faint : pui::line);
                    g.drawHorizontalLine (y, 5.0f, (float) getWidth() - 5.0f);
                }
            }
            void resized() override { slider.setBounds (3, 18, getWidth() - 6, getHeight() - 22); }
        private:
            juce::String label;
            juce::Slider slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
        };

        // ── The algorithm, as the voice runs it ──────────────────────────────
        // Sound flows left to right: an operator modulates the one on its
        // right, and the last operator of each row goes to the output. The
        // loop on operator 6 is the FEEDBACK dial. An arrow is faded while its
        // amount (the Index of a modulator, the Level of a carrier, Feedback)
        // is at zero, so the graph shows what is reaching the sound.
        class AlgorithmGraph final : public juce::Component
        {
        public:
            explicit AlgorithmGraph (juce::AudioProcessorValueTreeState& stateToUse) : state (stateToUse) {}
            void paint (juce::Graphics& g) override
            {
                static const juce::Colour outColour (0xff54E6A5);
                const auto bounds = getLocalBounds();
                pui::displayPanel (g, bounds.toFloat(), 6.0f);
                g.saveState();
                g.reduceClipRegion (bounds.reduced (1));

                // The key.
                auto keyColumn = bounds.reduced (10, 8).removeFromLeft (112);
                const auto key = [&] (juce::Colour colour, const char* name)
                {
                    auto row = keyColumn.removeFromTop (16);
                    pui::legendKey (g, row, colour, name);
                };
                key (pui::accent, "Modulates");
                key (outColour, "To output");
                key (pui::warn, "Feedback");
                g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
                g.drawText ("Faded: set to zero", keyColumn.removeFromTop (16), juce::Justification::centredLeft);

                const int algorithmIndex = juce::jlimit (0, 3, (int) state.getRawParameterValue ("algorithm")->load());
                const float feedbackAmount = state.getRawParameterValue ("feedback")->load();
                std::array<float, 6> level {}, index {};
                for (int i = 0; i < 6; ++i)
                {
                    const auto base = "op" + juce::String (i + 1);
                    level[(size_t) i] = state.getRawParameterValue (base + "level")->load();
                    index[(size_t) i] = state.getRawParameterValue (base + "index")->load();
                }

                // Each row is one chain, first modulator to carrier (0-based).
                struct Chain { int count; int ops[4]; };
                static constexpr int chainCounts[4] { 3, 2, 2, 6 };
                static constexpr Chain chains[4][6] {
                    { { 2, { 1, 0 } }, { 2, { 3, 2 } }, { 2, { 5, 4 } } },                     // three pairs
                    { { 3, { 2, 1, 0 } }, { 3, { 5, 4, 3 } } },                                // two stacks
                    { { 4, { 5, 2, 1, 0 } }, { 2, { 4, 3 } } },                                // metal stack
                    { { 1, { 0 } }, { 1, { 1 } }, { 1, { 2 } }, { 1, { 3 } }, { 1, { 4 } }, { 1, { 5 } } } };  // additive

                auto plot = bounds.reduced (8, 4);
                plot.removeFromLeft (118);
                const int rows = chainCounts[algorithmIndex];
                const float rowHeight = (float) plot.getHeight() / (float) rows;
                const float boxH = juce::jmin (26.0f, rowHeight - 4.0f), boxW = 40.0f, pitch = 78.0f;
                // The whole drawing (the feedback loop and its read-out, the
                // longest chain, the output line and its name) sits in the
                // middle of the space beside the key.
                int longest = 1;
                for (int row = 0; row < rows; ++row)
                    longest = juce::jmax (longest, chains[algorithmIndex][row].count);
                const float drawingWidth = 60.0f + (float) (longest - 1) * pitch + boxW + 34.0f + 40.0f;
                const float busX = juce::jmin ((float) plot.getRight() - 40.0f,
                                               (float) plot.getCentreX() + drawingWidth * 0.5f - 40.0f);
                const auto rowY = [&] (int row) { return (float) plot.getY() + ((float) row + 0.5f) * rowHeight; };
                const auto arrow = [&g] (float x0, float x1, float y, juce::Colour colour, bool on)
                {
                    g.setColour (colour.withAlpha (on ? 0.95f : 0.28f));
                    g.drawArrow ({ x0, y, x1, y }, 1.6f, 7.0f, 6.0f);
                };

                // The output: one line every carrier runs into.
                g.setColour (outColour);
                g.fillRect (juce::Rectangle<float> (busX - 1.0f, rowY (0) - boxH * 0.5f, 2.0f,
                                                    rowY (rows - 1) - rowY (0) + boxH));
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText ("OUT", (int) busX + 7, plot.getY(), 32, plot.getHeight(), juce::Justification::centredLeft);

                for (int row = 0; row < rows; ++row)
                {
                    const auto& chain = chains[algorithmIndex][row];
                    const float y = rowY (row);
                    for (int i = 0; i < chain.count; ++i)
                    {
                        const int op = chain.ops[i];
                        const float centreX = busX - 54.0f - (float) (chain.count - 1 - i) * pitch;
                        const juce::Rectangle<float> box (centreX - boxW * 0.5f, y - boxH * 0.5f, boxW, boxH);

                        if (i < chain.count - 1)        // a modulator: into the next operator
                            arrow (box.getRight() + 1.0f, box.getRight() + pitch - boxW - 1.0f, y,
                                   pui::accent, index[(size_t) op] > 0.0f);
                        else                            // the carrier: into the output
                            arrow (box.getRight() + 1.0f, busX - 2.0f, y, outColour, level[(size_t) op] > 0.0f);

                        const auto colour = op % 2 ? pui::accent2 : pui::accent;
                        g.setColour (colour.withAlpha (0.24f)); g.fillRoundedRectangle (box, 4.0f);
                        g.setColour (colour); g.drawRoundedRectangle (box, 4.0f, 1.2f);
                        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                        g.drawText (juce::String (op + 1), box, juce::Justification::centred);

                        if (op == 5)                    // operator 6 feeds itself
                        {
                            const float reach = juce::jmin (5.0f, boxH * 0.25f), left = box.getX() - 1.0f;
                            g.setColour (pui::warn.withAlpha (feedbackAmount > 0.0f ? 1.0f : 0.3f));
                            juce::Path loop;
                            loop.startNewSubPath (left, y - reach);
                            loop.lineTo (left - 13.0f, y - reach);
                            loop.lineTo (left - 13.0f, y + reach);
                            loop.lineTo (left - 5.0f, y + reach);
                            g.strokePath (loop.createPathWithRoundedCorners (3.0f), juce::PathStrokeType (1.6f));
                            juce::Path head;
                            head.addTriangle (left, y + reach, left - 6.0f, y + reach - 3.5f, left - 6.0f, y + reach + 3.5f);
                            g.fillPath (head);
                            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                            g.drawText (juce::String (juce::roundToInt (feedbackAmount * 100.0f)) + "%",
                                        juce::Rectangle<float> (left - 17.0f - 44.0f, y - 7.0f, 44.0f, 14.0f),
                                        juce::Justification::centredRight);
                        }
                    }
                }
                g.restoreState();
            }
        private:
            juce::AudioProcessorValueTreeState& state;
        };

        // ── The rotary cabinet and the output level ──────────────────────────
        // Top: the two rotors, each hand turning at the speed the cabinet
        // model reports (the model only publishes speeds, so the angle is the
        // editor's own count of them). Bottom: the plug-in's left and right
        // output peaks on a dB scale.
        class RotaryDisplay final : public juce::Component, private juce::Timer
        {
        public:
            explicit RotaryDisplay (KeysProcessor& p) : processor (p)
            {
                lastTick = juce::Time::getMillisecondCounterHiRes();
                startTimerHz (30);
            }
            ~RotaryDisplay() override { stopTimer(); }
            void paint (juce::Graphics& g) override
            {
                static const juce::Colour hornColour = pui::accent, drumColour = pui::warn;
                pui::displayPanel (g, getLocalBounds().toFloat(), 6.0f);
                g.saveState();
                g.reduceClipRegion (getLocalBounds().reduced (1));
                auto area = getLocalBounds().reduced (8, 6);

                // With Rotary Mix at zero the cabinet is not in the sound.
                const bool heard = processor.apvts.getRawParameterValue ("rotarymix")->load() > 0.0005f;
                const float alive = heard ? 1.0f : 0.35f;

                // ── Rotors ──
                auto rotorRow = area.removeFromTop (64);
                const auto dial = rotorRow.removeFromLeft (64).toFloat().reduced (2.0f);
                rotorRow.removeFromLeft (8);
                const auto centre = dial.getCentre();
                const float radius = dial.getWidth() * 0.5f;
                g.setColour (pui::panelHi.withAlpha (0.6f)); g.fillEllipse (dial);
                g.setColour (pui::line); g.drawEllipse (dial, 1.2f);
                g.setColour (hornColour.withAlpha (alive));
                g.drawLine (centre.x, centre.y, centre.x + std::cos (phaseHorn) * (radius - 2.0f),
                            centre.y + std::sin (phaseHorn) * (radius - 2.0f), 3.0f);
                g.setColour (drumColour.withAlpha (alive));
                g.drawLine (centre.x, centre.y, centre.x + std::cos (phaseDrum) * radius * 0.62f,
                            centre.y + std::sin (phaseDrum) * radius * 0.62f, 4.5f);
                g.setColour (pui::text.withAlpha (alive)); g.fillEllipse (centre.x - 2.5f, centre.y - 2.5f, 5.0f, 5.0f);

                const auto rotor = [&] (juce::Colour colour, const char* name, float hz)
                {
                    auto nameRow = rotorRow.removeFromTop (15);
                    pui::legendKey (g, nameRow, colour.withAlpha (alive), name);
                    g.setColour (heard ? pui::text : pui::faint); g.setFont (juce::FontOptions (10.5f));
                    g.drawText (! heard ? juce::String ("unused") : hz < 0.005f ? juce::String ("stopped")
                                                                               : juce::String (hz, 2) + " Hz",
                                rotorRow.removeFromTop (15).withTrimmedLeft (15), juce::Justification::centredLeft);
                };
                rotorRow.removeFromTop (2);
                rotor (hornColour, "Horn", processor.uiHornHz.load (std::memory_order_relaxed));
                rotor (drumColour, "Drum", processor.uiDrumHz.load (std::memory_order_relaxed));

                // ── Output level ──
                area.removeFromTop (8);
                g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText ("OUTPUT LEVEL", area.removeFromTop (14), juce::Justification::centredLeft);
                const auto meter = [&] (const char* name, float peak)
                {
                    auto row = area.removeFromTop (12);
                    g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                    g.drawText (name, row.removeFromLeft (14), juce::Justification::centredLeft);
                    const auto track = row.toFloat().reduced (0.0f, 2.0f);
                    g.setColour (pui::panelHi); g.fillRoundedRectangle (track, 2.0f);
                    const float db = juce::Decibels::gainToDecibels (peak, meterBottomDb);
                    const float frac = juce::jlimit (0.0f, 1.0f, (db - meterBottomDb) / -meterBottomDb);
                    if (frac > 0.0f)
                    {
                        g.setColour (pui::after);
                        g.fillRoundedRectangle (track.withWidth (juce::jmax (2.0f, frac * track.getWidth())), 2.0f);
                    }
                    g.setColour (pui::bg0.withAlpha (0.7f));
                    for (int tick = 1; tick < 4; ++tick)     // -36, -24, -12 dB
                        g.fillRect (track.getX() + track.getWidth() * (float) tick / 4.0f - 0.5f, track.getY(), 1.0f, track.getHeight());
                    return track;
                };
                meter ("L", levelLeft);
                area.removeFromTop (3);
                const auto track = meter ("R", levelRight);
                area.removeFromTop (1);
                const auto scale = area.removeFromTop (12).withX ((int) track.getX()).withWidth ((int) track.getWidth());
                g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
                g.drawText ("-48", scale, juce::Justification::centredLeft);
                g.drawText ("-24", scale, juce::Justification::centred);
                g.drawText ("0 dB", scale, juce::Justification::centredRight);
                g.restoreState();
            }
        private:
            static constexpr float meterBottomDb = -48.0f;

            void timerCallback() override
            {
                const double now = juce::Time::getMillisecondCounterHiRes();
                const float seconds = (float) juce::jlimit (0.0, 0.25, (now - lastTick) * 0.001);
                lastTick = now;
                const float hornHz = processor.uiHornHz.load (std::memory_order_relaxed);
                const float drumHz = processor.uiDrumHz.load (std::memory_order_relaxed);
                phaseHorn = std::fmod (phaseHorn + hornHz * juce::MathConstants<float>::twoPi * seconds,
                                       juce::MathConstants<float>::twoPi);
                phaseDrum = std::fmod (phaseDrum + drumHz * juce::MathConstants<float>::twoPi * seconds,
                                       juce::MathConstants<float>::twoPi);

                // Peak meters: up at once, down over about a third of a second.
                const auto fall = [] (float shown, float peak)
                {
                    const float next = juce::jmax (peak, shown * 0.86f);
                    return next < 0.003f ? 0.0f : next;         // below the -48 dB floor
                };
                const float left = fall (levelLeft, processor.uiOutputLeft.load (std::memory_order_relaxed));
                const float right = fall (levelRight, processor.uiOutputRight.load (std::memory_order_relaxed));
                const bool heard = processor.apvts.getRawParameterValue ("rotarymix")->load() > 0.0005f;

                // Nothing turning and nothing sounding: leave the picture alone.
                const bool turning = hornHz > 0.005f || drumHz > 0.005f;
                const auto moved = [] (float a, float b) { return std::abs (a - b) > 1.0e-4f; };
                const bool changed = moved (left, levelLeft) || moved (right, levelRight) || heard != lastHeard
                                  || moved (hornHz, lastHornHz) || moved (drumHz, lastDrumHz);
                levelLeft = left; levelRight = right;
                lastHeard = heard; lastHornHz = hornHz; lastDrumHz = drumHz;
                if (isShowing() && (turning || changed))
                    repaint();
            }
            KeysProcessor& processor;
            double lastTick = 0.0;
            float phaseHorn = 0.0f, phaseDrum = 1.2f;
            float levelLeft = 0.0f, levelRight = 0.0f, lastHornHz = -1.0f, lastDrumHz = -1.0f;
            bool lastHeard = true;
        };

        void setupChoice (juce::ComboBox& box, const char* id, std::unique_ptr<ComboAttachment>& attachment)
        {
            if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (parameters.getParameter (id)))
                box.addItemList (parameter->choices, 1);
            box.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            box.setColour (juce::ComboBox::outlineColourId, pui::line);
            box.setColour (juce::ComboBox::textColourId, pui::text);
            attachment = std::make_unique<ComboAttachment> (parameters, id, box);
            addAndMakeVisible (box);
        }

        void updatePage()
        {
            showFm = engine.getSelectedItemIndex() <= 0;
            graph.setVisible (showFm); algorithm.setVisible (showFm); feedback->setVisible (showFm);
            detail->setVisible (showFm);
            for (auto& item : operators) item->setVisible (showFm);
            for (auto& item : drawbars) item->setVisible (! showFm);
            for (auto& item : organControls) item->setVisible (! showFm);
            percussionHarmonic.setVisible (! showFm); rotaryMode.setVisible (! showFm);
            rotaryDisplay.setVisible (! showFm);
            resized(); repaint();
        }

        void timerCallback() override
        {
            if (showFm) graph.repaint();
            updateActive();
            if (pullNotes() && ! showFm) repaint (keyboardBounds);
        }

        // Fades the controls the processor is not using right now.
        void updateActive()
        {
            auto value = [this] (const juce::String& id) { return parameters.getRawParameterValue (id)->load(); };
            const bool fm = (int) value ("engine") == 0;
            // Width spreads the FM voices across the stereo field; the
            // tonewheel engine is mono into its rotary cabinet.
            common[1]->setActive (fm);

            // Which operators the algorithm sends to the output (carriers)
            // and which it uses to modulate another (modulators).
            const int algorithmIndex = juce::jlimit (0, 3, (int) value ("algorithm"));
            static constexpr bool carriers[4][6] {
                { true, false, true, false, true, false },      // three pairs
                { true, false, false, true, false, false },     // two stacks
                { true, false, false, true, false, false },     // metal stack
                { true, true, true, true, true, true } };       // additive
            std::array<float, 6> level {}, index {};
            for (int i = 0; i < 6; ++i)
            {
                const auto base = "op" + juce::String (i + 1);
                const bool carrier = carriers[algorithmIndex][i];
                operators[(size_t) i]->updateActive (carrier, ! carrier, value (base + "mode") > 0.5f);
                level[(size_t) i] = value (base + "level");
                index[(size_t) i] = value (base + "index");
            }
            detail->updateActive();

            // Feedback acts on operator 6 alone, so it needs operator 6 to
            // reach the output through the algorithm's chain.
            bool sixHeard = false;
            switch (algorithmIndex)
            {
                case 0:  sixHeard = index[5] > 0.0f && level[4] > 0.0f; break;
                case 1:  sixHeard = index[5] > 0.0f && index[4] > 0.0f && level[3] > 0.0f; break;
                case 2:  sixHeard = index[5] > 0.0f && index[2] > 0.0f && index[1] > 0.0f && level[0] > 0.0f; break;
                default: sixHeard = level[5] > 0.0f; break;
            }
            feedback->setActive (sixHeard);

            // Tonewheel page: the harmonic switch shapes the percussion, and
            // the rotary speed shapes the cabinet, whose levels are these.
            pui::setActive (percussionHarmonic, value ("percussion") > 0.0005f);
            pui::setActive (rotaryMode, value ("rotarymix") > 0.0005f);
        }

        static void drawTitle (juce::Graphics& g, juce::Rectangle<int> bounds,
                               const juce::String& text, juce::Colour colour)
        {
            g.setColour (colour); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (text, bounds.getX()+10, bounds.getY()+5, bounds.getWidth()-20, 14,
                        juce::Justification::left);
        }

        static void layoutVertical (std::vector<std::unique_ptr<Knob>>& controls, juce::Rectangle<int> area)
        {
            const int height = area.getHeight() / (int) controls.size();
            for (auto& control : controls) control->setBounds (area.removeFromTop (height));
        }

        // ── The notes being played ───────────────────────────────────────────
        // Five octaves, C1 to C6 (MIDI 36 to 96). A key is lit while one of
        // the instrument's voices is sounding that note: held, or still
        // ringing after release. It is a display, not something to play.
        static constexpr int keyboardLowNote = 36, keyboardWhiteKeys = 36;

        bool noteSounding (int note) const noexcept
        {
            return note >= 0 && note < 128
                && (notesShown[(size_t) (note >> 5)] & ((juce::uint32) 1 << (note & 31))) != 0;
        }

        void drawKeyboard (juce::Graphics& g, juce::Rectangle<int> bounds) const
        {
            if (bounds.isEmpty()) return;
            pui::card (g, bounds.toFloat());
            drawTitle (g, bounds, "NOTES SOUNDING", pui::accent2);

            // Notes beyond the picture are counted in words instead.
            const int highNote = keyboardLowNote + (keyboardWhiteKeys / 7) * 12;      // the top C
            int below = 0, above = 0;
            for (int note = 0; note < 128; ++note)
                if (noteSounding (note)) { below += note < keyboardLowNote; above += note > highNote; }
            juce::String caption ("A display: a key lights while its note sounds");
            if (below + above > 0)
            {
                caption = "Also sounding:";
                if (below > 0) caption << " " << below << " below " << juce::MidiMessage::getMidiNoteName (keyboardLowNote, true, true, 3);
                if (above > 0) caption << (below > 0 ? "," : "") << " " << above << " above "
                                       << juce::MidiMessage::getMidiNoteName (highNote, true, true, 3);
            }
            g.setColour (below + above > 0 ? pui::accent2 : pui::dim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText (caption, bounds.getX() + 160, bounds.getY() + 5, bounds.getWidth() - 172, 14,
                        juce::Justification::centredRight);

            const auto r = bounds.reduced (10, 0).withTrimmedTop (26).withTrimmedBottom (10).toFloat();
            g.saveState();
            g.reduceClipRegion (r.getSmallestIntegerContainer());
            const float keyWidth = r.getWidth() / (float) keyboardWhiteKeys;
            static constexpr int whiteSteps[7] { 0, 2, 4, 5, 7, 9, 11 };
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            for (int i = 0; i < keyboardWhiteKeys; ++i)
            {
                const int note = keyboardLowNote + (i / 7) * 12 + whiteSteps[i % 7];
                const juce::Rectangle<float> key (r.getX() + (float) i * keyWidth, r.getY(), keyWidth - 1.0f, r.getHeight());
                g.setColour (noteSounding (note) ? pui::accent2 : pui::text.withAlpha (0.86f));
                g.fillRoundedRectangle (key, 2.0f);
                if (i % 7 == 0)        // name every C
                {
                    g.setColour (pui::bg0.withAlpha (0.8f));
                    g.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, 3),
                                key.withTop (key.getBottom() - 16.0f), juce::Justification::centred);
                }
            }
            for (int i = 0; i < keyboardWhiteKeys - 1; ++i)
            {
                const int step = i % 7;
                if (step == 2 || step == 6) continue;          // no black key after E or B
                const int note = keyboardLowNote + (i / 7) * 12 + whiteSteps[step] + 1;
                const juce::Rectangle<float> key (r.getX() + (float) (i + 1) * keyWidth - keyWidth * 0.30f - 0.5f,
                                                  r.getY(), keyWidth * 0.60f, r.getHeight() * 0.60f);
                g.setColour (pui::bg0); g.fillRoundedRectangle (key, 2.0f);
                if (noteSounding (note))
                {
                    g.setColour (pui::accent2);
                    g.fillRoundedRectangle (key.reduced (1.5f), 1.5f);
                }
            }
            g.restoreState();
        }

        // Reads the notes the processor reports; true when they have changed.
        bool pullNotes()
        {
            bool changed = false;
            for (size_t i = 0; i < notesShown.size(); ++i)
            {
                const auto now = keysProcessor.uiNotesSounding[i].load (std::memory_order_relaxed);
                changed = changed || now != notesShown[i];
                notesShown[i] = now;
            }
            return changed;
        }

        KeysProcessor& keysProcessor;
        std::array<juce::uint32, 4> notesShown {};
        juce::AudioProcessorValueTreeState& parameters;
        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };
        pui::ArcKnobLNF look;
        juce::ComboBox engine, algorithm, percussionHarmonic, rotaryMode;
        std::unique_ptr<ComboAttachment> engineAttachment, algorithmAttachment, percussionAttachment, rotaryAttachment;
        std::vector<std::unique_ptr<Knob>> common, organControls;
        std::unique_ptr<Knob> feedback;
        std::array<std::unique_ptr<OperatorCard>, 6> operators;
        std::array<std::unique_ptr<Drawbar>, 9> drawbars;
        std::unique_ptr<OperatorDetail> detail;
        AlgorithmGraph graph;
        RotaryDisplay rotaryDisplay;
        bool showFm = true;
        juce::Rectangle<int> engineBounds, mainBounds, commonBounds, operatorBounds,
                             detailBounds, organControlBounds, keyboardBounds;
    };
}
