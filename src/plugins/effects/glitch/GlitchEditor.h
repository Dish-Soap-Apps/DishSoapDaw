#pragma once

#include "Glitch.h"
#include "core/PluginUI.h"
#include <array>
#include <cmath>
#include <vector>

namespace dishsoap
{
    // The Glitch editor is a step grid with one lane per effect. Tapping steps
    // places an effect; picking a lane shows that effect's own controls, a
    // picture of what it does, and a pad that plays it while held.
    class GlitchEditor : public juce::AudioProcessorEditor,
                         private juce::Timer
    {
    public:
        static constexpr int numLanes = GlitchProcessor::numLanes;
        static constexpr int numSteps = GlitchProcessor::maxSteps;
        static constexpr int rowHeight = 38;        // a 36 px cell and a 2 px gap
        static constexpr int laneLabelWidth = 150;
        static constexpr int pictureColumns = 64;

        static juce::Colour laneColour (int lane) noexcept
        {
            static const juce::Colour colours[numLanes] {
                juce::Colour (0xffAA68FF), juce::Colour (0xffFF5C6C), juce::Colour (0xff48D7FF),
                juce::Colour (0xffFFB454), juce::Colour (0xff6EE7A8), juce::Colour (0xffFF8AD8),
                juce::Colour (0xff7AA2FF), juce::Colour (0xffFFD166), juce::Colour (0xff4ADEDE),
                juce::Colour (0xffC4B5FD), juce::Colour (0xffFF9F6E) };
            return colours[juce::jlimit (0, numLanes - 1, lane)];
        }

        explicit GlitchEditor (GlitchProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState()), grid (*this)
        {
            setLookAndFeel (&lnf);
            preview.prepare (previewRate, 2.0);

            // Play: follow the pattern, or roll one.
            setupModeButton (patternButton, "Pattern", "Play the steps you place in the grid");
            setupModeButton (randomButton, "Random", "Roll a new pattern as the music plays");
            patternButton.onClick = [this] { setPlayMode (0); };
            randomButton.onClick = [this] { setPlayMode (1); };
            playAttachment = std::make_unique<juce::ParameterAttachment> (
                *state.getParameter ("playMode"), [this] (float) { refreshMode(); });

            setupBox (rateBox, { "1/4", "1/8", "1/16", "1/32", "1/8T", "1/16T" }, "Step length");
            rateAttachment = std::make_unique<BoxAttachment> (state, "stepRate", rateBox);
            juce::StringArray lengths;
            for (int steps = 1; steps <= numSteps; ++steps)
                lengths.add (juce::String (steps) + (steps == 1 ? " step" : " steps"));
            setupBox (lengthBox, lengths, "Pattern length");
            lengthAttachment = std::make_unique<BoxAttachment> (state, "length", lengthBox);

            setupActionButton (randomizeButton, "Randomize", "Fill the grid with a random pattern");
            setupActionButton (clearButton, "Clear", "Remove every step");
            randomizeButton.onClick = [this] { randomizePattern(); };
            clearButton.onClick = [this]
            {
                for (int lane = 0; lane < numLanes; ++lane)
                    proc.setLaneSteps (lane, 0);
                grid.announce();
            };

            for (int lane = 0; lane < numLanes; ++lane)
            {
                auto& button = laneButtons[(size_t) lane];
                button = std::make_unique<LaneButton> (*this, lane);
                button->onClick = [this, lane] { selectLane (lane); };
                addAndMakeVisible (*button);
            }
            addAndMakeVisible (grid);

            padButton.setButtonText ("Hold to glitch");
            padButton.setTooltip ("Plays the selected effect for as long as you hold this");
            padButton.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            padButton.setColour (juce::TextButton::textColourOffId, pui::text);
            padButton.setTriggeredOnMouseDown (true);
            padButton.onStateChange = [this] { proc.setHeld (selected, padButton.isDown()); };
            addAndMakeVisible (padButton);

            const auto& lanes = GlitchProcessor::lanes();
            for (int lane = 0; lane < numLanes; ++lane)
            {
                const auto& info = lanes[(size_t) lane];
                for (size_t i = 0; i < info.controls.size(); ++i)
                    if (info.controls[i] != nullptr)
                        laneKnobs[(size_t) lane].push_back (makeKnob (info.controls[i], info.controlNames[i], lane));
                laneKnobs[(size_t) lane].push_back (makeKnob (GlitchProcessor::chanceId (lane), "Chance", lane));
            }
            globalKnobs.push_back (makeKnob ("amount", "Busyness", -1));
            globalKnobs.push_back (makeKnob ("mix", "Mix", -1));
            globalKnobs.push_back (makeKnob ("output", "Output", -1));
            globalKnobs[0].slider->setTooltip ("Busyness: how many steps Random fills as it rolls a pattern (Random only)");

            setSize (1080, 686);
            selectLane (0);
            refreshMode();
            startTimerHz (30);
        }

        ~GlitchEditor() override
        {
            stopTimer();
            for (int lane = 0; lane < numLanes; ++lane)
                proc.setHeld (lane, false);
            setLookAndFeel (nullptr);
        }

        int selectedLane() const noexcept { return selected; }

        void selectLane (int lane)
        {
            lane = juce::jlimit (0, numLanes - 1, lane);
            if (lane != selected)
                proc.setHeld (selected, false);
            selected = lane;
            for (int i = 0; i < numLanes; ++i)
            {
                laneButtons[(size_t) i]->setToggleState (i == selected, juce::dontSendNotification);
                for (auto& knob : laneKnobs[(size_t) i])
                    knob.slider->setVisible (i == selected);
            }
            padButton.setColour (juce::TextButton::buttonOnColourId, laneColour (selected));
            layoutLaneKnobs();
            pictureSignature.clear();     // draw the new lane's picture
            repaint();
        }

        // Where a step's cell is, in the editor's own coordinates.
        juce::Rectangle<int> cellBounds (int lane, int step) const
        {
            return grid.cellBounds (lane, step) + grid.getPosition();
        }

        // The lane names, the pad and the dials are real controls; these are
        // the ones a test presses.
        juce::Button& laneButton (int lane) { return *laneButtons[(size_t) juce::jlimit (0, numLanes - 1, lane)]; }
        juce::Button& pad() noexcept        { return padButton; }
        juce::Component& stepGrid() noexcept { return grid; }

        void timerCallback() override
        {
            grid.keepCursorInPattern();
            // The picture follows the selected effect's settings.
            std::vector<float> signature;
            signature.push_back ((float) selected);
            for (const auto& knob : laneKnobs[(size_t) selected])
                signature.push_back ((float) knob.slider->getValue());
            if (signature != pictureSignature)
            {
                pictureSignature = std::move (signature);
                renderPicture();
            }
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0); g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Glitch", 38, 0, 300, 36, juce::Justification::centredLeft);

            g.setColour (dim); g.setFont (juce::FontOptions (12.0f));
            g.drawText ("Step", stepLabelArea, juce::Justification::centredRight);
            g.drawText ("Length", lengthLabelArea, juce::Justification::centredRight);
            g.setColour (faint); g.setFont (juce::FontOptions (11.5f));
            g.drawFittedText (proc.rollsItsPattern()
                                  ? "Random rolls a pattern as the music plays. Chance sets how often each effect is picked."
                                  : "Tap steps to place an effect. Steps side by side join into one longer event.",
                              hintArea, juce::Justification::centredLeft, 2);

            card (g, gridCard.toFloat());
            card (g, infoCard.toFloat());
            card (g, pictureCard.toFloat());
            card (g, laneCard.toFloat());
            card (g, globalCard.toFloat());

            const auto& info = GlitchProcessor::lanes()[(size_t) selected];
            const auto colour = laneColour (selected);
            g.setColour (colour);
            g.fillRoundedRectangle ((float) infoCard.getX() + 12.0f, (float) infoCard.getY() + 14.0f, 4.0f, 16.0f, 2.0f);
            g.setColour (text); g.setFont (juce::FontOptions (15.0f).withStyle ("Bold"));
            g.drawText (info.name, infoCard.getX() + 24, infoCard.getY() + 10, infoCard.getWidth() - 34, 22,
                        juce::Justification::centredLeft);
            g.setColour (dim); g.setFont (juce::FontOptions (11.5f));
            g.drawFittedText (info.description, infoCard.getX() + 12, infoCard.getY() + 34,
                              infoCard.getWidth() - 24, 30, juce::Justification::topLeft, 2);

            head (g, pictureCard, "WHAT IT DOES TO ONE STEP");
            head (g, laneCard, juce::String (info.name).toUpperCase() + " CONTROLS");
            head (g, globalCard, "OVERALL");
            paintPicture (g);

            g.setFont (juce::FontOptions (11.0f));
            for (const auto& knob : laneKnobs[(size_t) selected])
            {
                g.setColour (dim);
                g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            for (size_t i = 0; i < globalKnobs.size(); ++i)
            {
                g.setColour (i == 0 && ! proc.rollsItsPattern() ? faint : dim);
                g.drawText (globalKnobs[i].label, globalKnobs[i].labelArea, juce::Justification::centred);
            }
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (36);
            body.reduce (12, 0);
            body.removeFromTop (8);

            auto toolbar = body.removeFromTop (pui::knobgrid::control);
            patternButton.setBounds (toolbar.removeFromLeft (92));
            toolbar.removeFromLeft (4);
            randomButton.setBounds (toolbar.removeFromLeft (92));
            stepLabelArea = toolbar.removeFromLeft (46);
            toolbar.removeFromLeft (6);
            rateBox.setBounds (toolbar.removeFromLeft (92));
            lengthLabelArea = toolbar.removeFromLeft (58);
            toolbar.removeFromLeft (6);
            lengthBox.setBounds (toolbar.removeFromLeft (112));
            clearButton.setBounds (toolbar.removeFromRight (78));
            toolbar.removeFromRight (6);
            randomizeButton.setBounds (toolbar.removeFromRight (108));
            hintArea = toolbar.reduced (14, 0);

            body.removeFromTop (10);
            gridCard = body.removeFromTop (8 + 16 + numLanes * rowHeight + 8);
            auto gridArea = gridCard.reduced (8);
            auto labels = gridArea.removeFromLeft (laneLabelWidth);
            labels.removeFromTop (16);
            for (int lane = 0; lane < numLanes; ++lane)
                laneButtons[(size_t) lane]->setBounds (labels.removeFromTop (rowHeight).withTrimmedBottom (2));
            gridArea.removeFromLeft (6);
            grid.setBounds (gridArea);

            body.removeFromTop (10);
            auto detail = body.removeFromTop (124);
            infoCard = detail.removeFromLeft (204);
            detail.removeFromLeft (8);
            globalCard = detail.removeFromRight (pui::knobgrid::width (3) + 16);
            detail.removeFromRight (8);
            laneCard = detail.removeFromRight (pui::knobgrid::width (4) + 16);
            detail.removeFromRight (8);
            pictureCard = detail;

            padButton.setBounds (infoCard.getX() + 12, infoCard.getBottom() - 12 - 44, infoCard.getWidth() - 24, 44);
            layoutKnobs (globalKnobs, globalCard);
            layoutLaneKnobs();
        }

    private:
        using BoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;

        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<SliderAttachment> attachment;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        // A lane's name at the left of its row: press it to see that effect's
        // controls. It lights while the effect is sounding.
        class LaneButton : public juce::Button
        {
        public:
            LaneButton (GlitchEditor& ownerToUse, int laneToUse)
                : juce::Button (GlitchProcessor::lanes()[(size_t) laneToUse].name),
                  owner (ownerToUse), lane (laneToUse)
            {
                setTooltip (GlitchProcessor::lanes()[(size_t) lane].description);
                setClickingTogglesState (false);
            }

            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                using namespace pui;
                const auto area = getLocalBounds().toFloat();
                const auto colour = laneColour (lane);
                const bool on = getToggleState();
                const bool sounding = (owner.proc.uiActive.load (std::memory_order_relaxed)
                                       & dsp::glitch::bit (lane)) != 0;
                g.setColour (on ? panelHi.brighter (0.08f) : (over || down) ? panelHi : panel);
                g.fillRoundedRectangle (area, 5.0f);
                if (on)
                {
                    g.setColour (colour.withAlpha (0.9f));
                    g.drawRoundedRectangle (area.reduced (0.75f), 5.0f, 1.5f);
                }
                if (hasKeyboardFocus (true))
                {
                    g.setColour (warn);
                    g.drawRoundedRectangle (area.reduced (1.5f), 4.0f, 1.5f);
                }
                g.setColour (sounding ? colour : colour.withAlpha (0.45f));
                g.fillEllipse (area.getX() + 10.0f, area.getCentreY() - 5.0f, 10.0f, 10.0f);
                g.setColour (on ? pui::text : pui::dim);
                g.setFont (juce::FontOptions (13.0f).withStyle (on ? "Bold" : "Regular"));
                g.drawText (getName(), getLocalBounds().withTrimmedLeft (28).withTrimmedRight (6),
                            juce::Justification::centredLeft);
            }

        private:
            GlitchEditor& owner;
            int lane;
        };

        // The steps. One component, drawn and hit-tested here, with a
        // keyboard cursor so it works without a pointer.
        class StepGrid : public juce::Component
        {
        public:
            explicit StepGrid (GlitchEditor& ownerToUse) : owner (ownerToUse)
            {
                setWantsKeyboardFocus (true);
                setTitle ("Glitch pattern");
                setDescription ("Arrow keys choose an effect and a step. Space or Return turns the step "
                                "on or off. Delete clears it.");
            }

            juce::Rectangle<int> cellBounds (int lane, int step) const
            {
                const float cellWidth = (float) getWidth() / (float) numSteps;
                const int x0 = (int) std::lround ((float) step * cellWidth);
                const int x1 = (int) std::lround ((float) (step + 1) * cellWidth);
                return { x0, 16 + lane * rowHeight, x1 - x0 - 2, rowHeight - 2 };
            }

            void announce()
            {
                if (auto* handler = getAccessibilityHandler())
                    handler->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
                repaint();
            }

            juce::String cursorText() const
            {
                auto& proc = owner.proc;
                juce::String text = juce::String (GlitchProcessor::lanes()[(size_t) cursorLane].name)
                                  + ", step " + juce::String (cursorStep + 1) + " of "
                                  + juce::String (proc.patternLength()) + ", ";
                text << (proc.stepIsOn (cursorLane, cursorStep) ? "on" : "off");
                return text;
            }

            void paint (juce::Graphics& g) override
            {
                using namespace pui;
                auto& proc = owner.proc;
                const int length = proc.patternLength();
                const int playing = proc.uiStep.load (std::memory_order_relaxed);
                const uint32_t sounding = proc.uiActive.load (std::memory_order_relaxed);
                const bool rolled = proc.rollsItsPattern();

                g.setFont (juce::FontOptions (11.0f));
                for (int step = 0; step < numSteps; ++step)
                {
                    const auto top = cellBounds (0, step);
                    g.setColour (step < length ? (step % 4 == 0 ? dim : faint) : line);
                    g.drawText (juce::String (step + 1), top.getX(), 0, top.getWidth(), 14,
                                juce::Justification::centred);
                }

                for (int lane = 0; lane < numLanes; ++lane)
                {
                    const auto colour = laneColour (lane);
                    const int steps = proc.laneSteps (lane);
                    for (int step = 0; step < numSteps; ++step)
                    {
                        auto cell = cellBounds (lane, step).toFloat();
                        const bool inPattern = step < length;
                        const bool on = inPattern && ((steps >> step) & 1) != 0;
                        const bool joinsNext = on && step + 1 < length && ((steps >> (step + 1)) & 1) != 0;

                        g.setColour (! inPattern ? bg0.withAlpha (0.6f)
                                                 : (step / 4) % 2 == 0 ? panelHi.withAlpha (0.75f)
                                                                       : panelHi.withAlpha (0.45f));
                        g.fillRoundedRectangle (cell, 4.0f);

                        if (on)
                        {
                            // Steps side by side are one event: draw them as one bar.
                            auto bar = cell.reduced (0.0f, 3.0f);
                            if (joinsNext) bar.setRight (bar.getRight() + 4.0f);
                            g.setColour (rolled ? colour.withAlpha (0.22f) : colour.withAlpha (0.92f));
                            g.fillRoundedRectangle (bar, 4.0f);
                        }
                        if (step == playing && inPattern)
                        {
                            if ((sounding & dsp::glitch::bit (lane)) != 0)
                            {
                                g.setColour (colour.brighter (0.3f));
                                g.fillRoundedRectangle (cell.reduced (0.0f, 3.0f), 4.0f);
                            }
                            g.setColour (juce::Colours::white.withAlpha (0.55f));
                            g.drawRoundedRectangle (cell.reduced (0.5f), 4.0f, 1.0f);
                        }
                        if (hasKeyboardFocus (true) && lane == cursorLane && step == cursorStep)
                        {
                            g.setColour (warn);
                            g.drawRoundedRectangle (cell.reduced (1.0f), 4.0f, 2.0f);
                        }
                    }
                }
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                grabKeyboardFocus();
                dragStep = -1;
                dragLane = -1;
                edit (e, true);
            }
            void mouseDrag (const juce::MouseEvent& e) override { edit (e, false); }
            void mouseUp (const juce::MouseEvent&) override { dragStep = dragLane = -1; }

            bool keyPressed (const juce::KeyPress& key) override
            {
                const int length = owner.proc.patternLength();
                bool moved = true;
                if (key.getKeyCode() == juce::KeyPress::leftKey)       --cursorStep;
                else if (key.getKeyCode() == juce::KeyPress::rightKey) ++cursorStep;
                else if (key.getKeyCode() == juce::KeyPress::upKey)    --cursorLane;
                else if (key.getKeyCode() == juce::KeyPress::downKey)  ++cursorLane;
                else if (key.getKeyCode() == juce::KeyPress::homeKey)  cursorStep = 0;
                else if (key.getKeyCode() == juce::KeyPress::endKey)   cursorStep = length - 1;
                else moved = false;

                if (moved)
                {
                    cursorStep = juce::jlimit (0, length - 1, cursorStep);
                    cursorLane = juce::jlimit (0, numLanes - 1, cursorLane);
                    owner.selectLane (cursorLane);
                    announce();
                    return true;
                }
                if (key == juce::KeyPress::spaceKey || key == juce::KeyPress::returnKey)
                {
                    toggleCursor();
                    return true;
                }
                if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
                {
                    owner.proc.setStep (cursorLane, cursorStep, false);
                    announce();
                    return true;
                }
                return false;
            }

            void focusGained (juce::Component::FocusChangeType) override { repaint(); }
            void focusLost (juce::Component::FocusChangeType) override   { repaint(); }

            void keepCursorInPattern()
            {
                const int last = owner.proc.patternLength() - 1;
                if (cursorStep > last)
                {
                    cursorStep = last;
                    announce();
                }
            }

            std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
            {
                struct Value final : juce::AccessibilityTextValueInterface
                {
                    explicit Value (StepGrid& gridToUse) : grid (gridToUse) {}
                    bool isReadOnly() const override { return true; }
                    juce::String getCurrentValueAsString() const override { return grid.cursorText(); }
                    void setValueAsString (const juce::String&) override {}
                    StepGrid& grid;
                };
                juce::AccessibilityActions actions;
                actions.addAction (juce::AccessibilityActionType::focus, [this] { grabKeyboardFocus(); });
                actions.addAction (juce::AccessibilityActionType::press,
                                   [this] { grabKeyboardFocus(); toggleCursor(); });
                return std::make_unique<juce::AccessibilityHandler> (
                    *this, juce::AccessibilityRole::group, std::move (actions),
                    juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
            }

        private:
            void toggleCursor()
            {
                owner.proc.setStep (cursorLane, cursorStep, ! owner.proc.stepIsOn (cursorLane, cursorStep));
                announce();
            }

            // A press turns a step on or off; dragging along the lane gives
            // the steps passed over the same state. A right-click clears.
            void edit (const juce::MouseEvent& e, bool first)
            {
                const float cellWidth = (float) getWidth() / (float) numSteps;
                const int step = juce::jlimit (0, numSteps - 1, (int) ((float) e.x / cellWidth));
                if (step >= owner.proc.patternLength())
                    return;
                if (first)
                {
                    if (e.y < 16) return;
                    dragLane = juce::jlimit (0, numLanes - 1, (e.y - 16) / rowHeight);
                    dragOn = ! e.mods.isPopupMenu() && ! owner.proc.stepIsOn (dragLane, step);
                    cursorLane = dragLane;
                    owner.selectLane (dragLane);
                }
                if (dragLane < 0 || step == dragStep)
                    return;
                dragStep = step;
                cursorStep = step;
                owner.proc.setStep (dragLane, step, dragOn);
                announce();
            }

            GlitchEditor& owner;
            int cursorLane = 0, cursorStep = 0;
            int dragLane = -1, dragStep = -1;
            bool dragOn = true;
        };

        void setupModeButton (juce::TextButton& button, const juce::String& text, const juce::String& tooltip)
        {
            button.setButtonText (text);
            button.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            button.setColour (juce::TextButton::buttonOnColourId, pui::accent);
            button.setColour (juce::TextButton::textColourOffId, pui::dim);
            button.setColour (juce::TextButton::textColourOnId, pui::bg0);
            button.setTooltip (tooltip);
            addAndMakeVisible (button);
        }

        void setupActionButton (juce::TextButton& button, const juce::String& text, const juce::String& tooltip)
        {
            button.setButtonText (text);
            button.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            button.setColour (juce::TextButton::textColourOffId, pui::text);
            button.setTooltip (tooltip);
            addAndMakeVisible (button);
        }

        void setupBox (juce::ComboBox& box, const juce::StringArray& items, const juce::String& title)
        {
            box.addItemList (items, 1);
            box.setTitle (title);
            box.setTooltip (title);
            box.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            box.setColour (juce::ComboBox::textColourId, pui::text);
            box.setColour (juce::ComboBox::outlineColourId, pui::line);
            addAndMakeVisible (box);
        }

        Knob makeKnob (const juce::String& id, const juce::String& label, int lane)
        {
            Knob knob;
            knob.label = label;
            knob.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                          juce::Slider::TextBoxBelow);
            knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, pui::knobgrid::value);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            knob.slider->setTitle (lane >= 0 ? juce::String (GlitchProcessor::lanes()[(size_t) lane].name) + " " + label
                                             : label);
            if (label == "Chance")
                knob.slider->setTooltip ("How often this effect's steps play, and how often Random picks it");
            addChildComponent (*knob.slider);
            if (lane < 0)
                knob.slider->setVisible (true);
            knob.attachment = std::make_unique<SliderAttachment> (state, id, *knob.slider);
            return knob;
        }

        void layoutKnobs (std::vector<Knob>& knobs, juce::Rectangle<int> card)
        {
            auto area = card.reduced (8, 0);
            area.removeFromTop (24);
            for (auto& knob : knobs)
            {
                auto cell = area.removeFromLeft (pui::knobgrid::cellWidth);
                knob.labelArea = cell.removeFromTop (pui::knobgrid::label);
                knob.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

        void layoutLaneKnobs()
        {
            for (int lane = 0; lane < numLanes; ++lane)
                layoutKnobs (laneKnobs[(size_t) lane], laneCard);
        }

        void head (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& title)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (11.0f).withStyle ("Bold"));
            g.drawText (title, bounds.getX() + 12, bounds.getY() + 7, bounds.getWidth() - 24, 13,
                        juce::Justification::centredLeft);
        }

        void setPlayMode (int mode)
        {
            if (playAttachment != nullptr)
                playAttachment->setValueAsCompleteGesture ((float) mode);
            refreshMode();
        }

        void refreshMode()
        {
            const bool rolled = proc.rollsItsPattern();
            patternButton.setToggleState (! rolled, juce::dontSendNotification);
            randomButton.setToggleState (rolled, juce::dontSendNotification);
            if (! globalKnobs.empty())
                globalKnobs[0].slider->setEnabled (rolled);
            repaint();
        }

        void randomizePattern()
        {
            // A sparse pattern: a few hits, some two or three steps long, on
            // a handful of the effects.
            auto& random = juce::Random::getSystemRandom();
            const int length = proc.patternLength();
            for (int lane = 0; lane < numLanes; ++lane)
            {
                int mask = 0;
                if (random.nextFloat() < 0.6f)
                    for (int step = 0; step < length; ++step)
                        if (random.nextFloat() < 0.13f)
                        {
                            const int run = 1 + (random.nextFloat() < 0.4f ? 1 : 0) + (random.nextFloat() < 0.15f ? 1 : 0);
                            for (int i = 0; i < run && step + i < length; ++i)
                                mask |= 1 << (step + i);
                            step += run;
                        }
                proc.setLaneSteps (lane, mask);
            }
            grid.announce();
        }

        // The picture: one step of a test rhythm run through the real engine
        // with only the selected effect on, so it always shows what the
        // current settings do.
        static float pictureSignal (int n) noexcept
        {
            constexpr float heights[] { 1.0f, 0.55f, 0.8f, 0.4f };
            const int step = n / previewStep;
            const int inStep = n % previewStep;
            const int hit = inStep * 4 / previewStep;
            const float t = (float) (inStep % (previewStep / 4)) / (float) (previewStep / 4);
            const float level = heights[hit] * (0.55f + 0.45f * (float) ((step * 3) % 4) / 3.0f);
            return level * std::exp (-4.0f * t) * std::sin ((float) n * 0.3456f);
        }

        void renderPicture()
        {
            constexpr int leadIn = 8;
            auto settings = proc.settingsNow();
            settings.held = 0;
            settings.random = false;
            settings.length = numSteps;
            settings.steps.fill (0);
            settings.chance.fill (1.0f);
            settings.steps[(size_t) selected] = (uint16_t) (1u << leadIn);

            preview.reset();
            pictureIn.fill (0.0f);
            pictureOut.fill (0.0f);
            for (int n = 0; n < (leadIn + 1) * previewStep; ++n)
            {
                const int tick = n / previewStep;
                const float x = pictureSignal (n);
                const auto frame = preview.process (x, x, settings, tick, (double) previewStep,
                                                    (double) (n % previewStep) / (double) previewStep);
                if (tick == leadIn)
                {
                    const auto column = (size_t) ((n - leadIn * previewStep) * pictureColumns / previewStep);
                    pictureIn[column] = juce::jmax (pictureIn[column], std::abs (x));
                    pictureOut[column] = juce::jmax (pictureOut[column], std::abs (frame.left));
                }
            }

            // Crush is heard more than it is seen at this scale, so its
            // picture shows the idea: wider, coarser blocks.
            if (selected == dsp::glitch::crush)
            {
                const int hold = 1 + (int) std::lround (settings.crushRate * settings.crushRate * 7.0f);
                const float levels = juce::jmax (2.0f, std::round (settings.crushBits));
                for (size_t i = 0; i < pictureOut.size(); ++i)
                {
                    const float held = pictureIn[i - i % (size_t) hold];
                    pictureOut[i] = std::ceil (held * levels - 0.25f) / levels;
                }
            }
        }

        void paintPicture (juce::Graphics& g)
        {
            using namespace pui;
            auto area = pictureCard.reduced (12, 0);
            area.removeFromTop (26);
            area.removeFromBottom (10);
            const int rowH = (area.getHeight() - 6) / 2;
            const auto colour = laneColour (selected);
            const auto drawRow = [&] (juce::Rectangle<int> row, const std::array<float, pictureColumns>& values,
                                      juce::Colour barColour, const char* name)
            {
                g.setColour (faint); g.setFont (juce::FontOptions (11.0f));
                g.drawText (name, row.removeFromLeft (26), juce::Justification::centredLeft);
                displayPanel (g, row.toFloat(), 4.0f);
                const auto inner = row.reduced (3, 3).toFloat();
                const float width = inner.getWidth() / (float) pictureColumns;
                g.setColour (barColour);
                for (int i = 0; i < pictureColumns; ++i)
                {
                    const float h = juce::jmax (1.0f, juce::jmin (1.0f, values[(size_t) i]) * inner.getHeight());
                    g.fillRect (inner.getX() + (float) i * width, inner.getBottom() - h,
                                juce::jmax (1.0f, width - 1.0f), h);
                }
                return inner;
            };
            drawRow (area.removeFromTop (rowH), pictureIn, dim.withAlpha (0.7f), "In");
            area.removeFromTop (6);
            const auto out = drawRow (area.removeFromTop (rowH), pictureOut, colour, "Out");

            // The filter's picture also shows where its cutoff goes.
            if (selected == dsp::glitch::filter)
            {
                const float direction = (float) state.getRawParameterValue ("filterDirection")->load();
                const float depth = std::abs (direction);
                juce::Path sweep;
                for (int i = 0; i <= 32; ++i)
                {
                    const float phase = (float) i / 32.0f;
                    const float open = direction < 0.0f ? 1.0f - depth * phase : 1.0f - depth * (1.0f - phase);
                    const float x = out.getX() + phase * out.getWidth();
                    const float y = out.getBottom() - 2.0f - open * (out.getHeight() - 4.0f);
                    if (i == 0) sweep.startNewSubPath (x, y); else sweep.lineTo (x, y);
                }
                g.setColour (juce::Colours::white.withAlpha (0.8f));
                g.strokePath (sweep, juce::PathStrokeType (1.5f));
            }
        }

        static constexpr double previewRate = 16000.0;
        static constexpr int previewStep = 2000;

        GlitchProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;

        juce::TextButton patternButton, randomButton, randomizeButton, clearButton, padButton;
        juce::ComboBox rateBox, lengthBox;
        std::unique_ptr<juce::ParameterAttachment> playAttachment;
        std::unique_ptr<BoxAttachment> rateAttachment, lengthAttachment;
        std::array<std::unique_ptr<LaneButton>, numLanes> laneButtons;
        StepGrid grid;
        std::array<std::vector<Knob>, numLanes> laneKnobs;
        std::vector<Knob> globalKnobs;

        juce::Rectangle<int> stepLabelArea, lengthLabelArea, hintArea;
        juce::Rectangle<int> gridCard, infoCard, pictureCard, laneCard, globalCard;
        int selected = 0;

        dsp::GlitchEngine preview;
        std::vector<float> pictureSignature;
        std::array<float, pictureColumns> pictureIn {}, pictureOut {};

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GlitchEditor)
    };
}
