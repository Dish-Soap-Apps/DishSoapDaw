#pragma once

#include "OperatorArcade.h"
#include "core/PluginUI.h"

#include <array>
#include <map>
#include <memory>

namespace dishsoap
{
    class OperatorArcadeEditor final : public juce::AudioProcessorEditor,
                                       private juce::Timer
    {
    public:
        explicit OperatorArcadeEditor (OperatorArcadeProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), arcade (processorToUse), state (processorToUse.getState())
        {
            operatorLook.arc = operatorColours[0];
            globalLook.arc = amber;
            for (int index = 0; index < OperatorArcadeProcessor::operatorCount; ++index)
            {
                const auto prefix = "op" + juce::String (index + 1);
                routeValues[(size_t) index] = state.getRawParameterValue (prefix + "Route");
                levelValues[(size_t) index] = state.getRawParameterValue (prefix + "Level");
                amountValues[(size_t) index] = state.getRawParameterValue (prefix + "Amount");
            }

            configureCombo (pitchRange, { "2 ST", "12 ST", "24 ST", "48 ST" });
            configureCombo (route, { "NOTHING", "OPERATOR 1", "OPERATOR 2", "OPERATOR 3",
                                     "OPERATOR 4", "OPERATOR 5", "OPERATOR 6" });
            pitchAttachment = std::make_unique<ComboAttachment> (state, "pitchRange", pitchRange);

            for (int index = 0; index < OperatorArcadeProcessor::operatorCount; ++index)
            {
                auto& button = operatorButtons[(size_t) index];
                button.setButtonText ("OPERATOR " + juce::String (index + 1));
                button.setRadioGroupId (9417);
                button.setClickingTogglesState (true);
                button.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
                button.setColour (juce::TextButton::buttonOnColourId, juce::Colours::transparentBlack);
                button.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffEEE3C4));
                button.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
                // The node circle painted underneath is the button's face: the
                // stock rounded box would cut across it.
                button.setLookAndFeel (&nodeLook);
                button.onClick = [this, index] { selectOperator (index); };
                addAndMakeVisible (button);
            }

            constexpr std::array<const char*, 8> operatorLabels {{
                "RATIO", "OUTPUT", "MODULATION", "ATTACK", "DECAY", "SUSTAIN", "RELEASE", "VELOCITY"
            }};
            for (size_t index = 0; index < operatorKnobs.size(); ++index)
            {
                operatorLabelsText[index] = operatorLabels[index];
                operatorKnobs[index] = makeKnob (operatorLook);
                addAndMakeVisible (*operatorKnobs[index]);
            }

            configureToggle (lock, "LOCK OPERATOR");
            addAndMakeVisible (lock);
            addAndMakeVisible (route);

            addGlobalKnobs ({
                {"brightness","BRIGHTNESS"},{"motionRate","MOTION RATE"},{"motionDepth","MOTION DEPTH"},
                {"cutoff","FILTER CUTOFF"},{"resonance","RESONANCE"},{"drive","DRIVE"},
                {"chorus","CHORUS"},{"delay","DELAY"},{"reverb","REVERB"},
                {"width","WIDTH"},{"phaseSpread","PHASE SPREAD"},{"output","OUTPUT"},
                {"mutation","MUTATION"}
            });
            showGlobalUnits();
            operatorKnobs[2]->setTooltip ("How strongly this operator modulates the operator its Route "
                                          "points at (its FM index). Does nothing while it modulates nothing.");
            route.setTooltip ("Which operator this one also modulates (its route). Nothing: it only "
                              "plays into the output, by its Output amount.");
            for (const auto* id : { "motionRate", "motionDepth" })
                globalKnobs.at (id).slider->setTooltip ("Motion sways how strongly operators modulate each "
                                                        "other. Applies when at least one operator's Route "
                                                        "points at another operator.");

            mutate.setButtonText ("INSERT COIN / MUTATE");
            mutate.setTooltip ("Changes every operator that is not locked, by the Mutation amount. "
                               "Lock an operator in its own card to keep it as it is.");
            mutate.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff9E342B));
            mutate.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffD95C3D));
            mutate.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffFFF0C9));
            mutate.onClick = [safe = juce::Component::SafePointer<OperatorArcadeEditor> (this)]
            {
                if (safe != nullptr) safe->arcade.mutatePatch();
            };
            addAndMakeVisible (mutate);

            selectOperator (0);
            setResizable (false, false);
            setSize (1180, 780);
            startTimerHz (30);
        }

        ~OperatorArcadeEditor() override
        {
            stopTimer();
            for (auto& button : operatorButtons) button.setLookAndFeel (nullptr);
            for (auto& knob : operatorKnobs) knob->setLookAndFeel (nullptr);
            for (auto& [id, knob] : globalKnobs)
            {
                juce::ignoreUnused (id);
                knob.slider->setLookAndFeel (nullptr);
            }
        }

        void paint (juce::Graphics& graphics) override
        {
            paintCabinet (graphics);
            paintHeader (graphics);
            paintGraph (graphics);
            paintControlPanel (graphics);
        }

        void resized() override
        {
            pitchRange.setBounds (991, 21, 151, 36);
            graphArea = { 25, 77, 1130, 286 };
            operatorCard = { 25, 380, 476, 369 };
            globalCard = { 516, 380, 639, 369 };

            const auto nodes = nodeCentres();
            for (size_t index = 0; index < operatorButtons.size(); ++index)
                operatorButtons[index].setBounds (juce::Rectangle<int> (82, 36).withCentre (nodes[index].toInt()));

            auto operatorControls = operatorCard.reduced (15, 44);
            auto routeRow = operatorControls.removeFromTop (40);
            route.setBounds (routeRow.removeFromLeft (154).reduced (2, 2));
            routeRow.removeFromLeft (16);
            lock.setBounds (routeRow.removeFromLeft (220).reduced (0, 2));
            operatorControls.removeFromTop (8);
            layoutOperatorKnobs (operatorControls);

            auto globals = globalCard.reduced (14, 40);
            auto mutationRow = globals.removeFromBottom (86);
            layoutGlobalKnobs (globals);
            auto& mutationKnob = globalKnobs.at ("mutation");
            mutationKnob.labelArea = mutationRow.removeFromLeft (104).removeFromTop (15);
            mutationKnob.slider->setBounds (juce::Rectangle<int> (82, 70)
                .withCentre ({ mutationKnob.labelArea.getCentreX(), mutationKnob.labelArea.getBottom() + 35 }));
            // The button that mutates sits beside the amount it mutates by,
            // level with that dial (whose read-out takes the bottom 14 px).
            const int dialCentreY = mutationKnob.slider->getY() + (mutationKnob.slider->getHeight() - 14) / 2;
            mutationRow.removeFromLeft (12);
            const auto buttonColumn = mutationRow.removeFromLeft (200);
            mutate.setBounds (buttonColumn.getX(), dialCentreY - 18, buttonColumn.getWidth(), 36);
            mutationRow.removeFromLeft (16);
            mutationNote = { mutationRow.getX(), dialCentreY - 18, mutationRow.getWidth() - 6, 36 };
        }

    private:
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

        struct GlobalKnob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<SliderAttachment> attachment;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void timerCallback() override
        {
            updateControlStates();
            repaint();
        }

        // Every read-out says what its number is. These run after the
        // attachments are made: they install their own text functions.
        void showGlobalUnits()
        {
            for (const auto* id : { "brightness", "motionDepth", "resonance", "drive", "chorus", "delay",
                                    "reverb", "width", "phaseSpread", "mutation" })
                pui::showAsPercent (*globalKnobs.at (id).slider);
            pui::showUnit (*globalKnobs.at ("motionRate").slider, " Hz");
            pui::showAsFrequency (*globalKnobs.at ("cutoff").slider);
            pui::showUnit (*globalKnobs.at ("output").slider, " dB");
        }

        // The operator dials are attached again whenever another operator is
        // chosen, which resets their text, so this follows every attachment.
        void showOperatorUnits()
        {
            pui::showUnit (*operatorKnobs[0], "x");         // ratio: times the played note's frequency
            pui::showAsPercent (*operatorKnobs[1]);         // output
            // [2] FM index is a plain modulation index: a number with no unit.
            pui::showUnit (*operatorKnobs[3], " s");        // attack
            pui::showUnit (*operatorKnobs[4], " s");        // decay
            pui::showAsPercent (*operatorKnobs[5]);         // sustain
            pui::showUnit (*operatorKnobs[6], " s");        // release
            pui::showAsPercent (*operatorKnobs[7]);         // velocity
        }

        // What depends on the routing, kept up to date from the timer.
        void updateControlStates()
        {
            // An operator routed to OUT modulates nothing, so its FM index is
            // not used; and with no operator modulating another, Motion (which
            // only sways those modulation amounts) is not used either.
            bool anyModulates = false;
            for (const auto* route : routeValues)
                anyModulates = anyModulates || route->load() > .5f;
            pui::setActive (*operatorKnobs[2], routeValues[(size_t) selectedOperator]->load() > .5f);
            pui::setActive (*globalKnobs.at ("motionRate").slider, anyModulates);
            pui::setActive (*globalKnobs.at ("motionDepth").slider, anyModulates);
        }

        std::unique_ptr<juce::Slider> makeKnob (juce::LookAndFeel& look)
        {
            auto slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                          juce::Slider::TextBoxBelow);
            slider->setLookAndFeel (&look);
            slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 76, 14);
            slider->setColour (juce::Slider::textBoxTextColourId, juce::Colour (0xffD7D7C8));
            slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            return slider;
        }

        void configureCombo (juce::ComboBox& box, std::initializer_list<const char*> items)
        {
            for (auto* item : items) box.addItem (item, box.getNumItems() + 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff171A18));
            box.setColour (juce::ComboBox::textColourId, juce::Colour (0xffF4E3B7));
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff6E654C));
            box.setColour (juce::ComboBox::arrowColourId, amber);
            addAndMakeVisible (box);
        }

        void configureToggle (juce::ToggleButton& button, const juce::String& text)
        {
            button.setButtonText (text);
            button.setColour (juce::ToggleButton::textColourId, juce::Colour (0xffE5D7B8));
            button.setColour (juce::ToggleButton::tickColourId, amber);
            button.setColour (juce::ToggleButton::tickDisabledColourId, juce::Colour (0xff5B5546));
        }

        void addGlobalKnobs (std::initializer_list<std::pair<const char*, const char*>> specs)
        {
            for (const auto& [id, label] : specs)
            {
                GlobalKnob knob;
                knob.label = label;
                knob.slider = makeKnob (globalLook);
                addAndMakeVisible (*knob.slider);
                knob.attachment = std::make_unique<SliderAttachment> (state, id, *knob.slider);
                globalKnobs.emplace (id, std::move (knob));
            }
        }

        void selectOperator (int index)
        {
            selectedOperator = juce::jlimit (0, OperatorArcadeProcessor::operatorCount - 1, index);
            operatorLook.arc = operatorColours[(size_t) selectedOperator];
            for (size_t button = 0; button < operatorButtons.size(); ++button)
                operatorButtons[button].setToggleState ((int) button == selectedOperator,
                                                        juce::dontSendNotification);

            constexpr std::array<const char*, 8> suffixes {{
                "Ratio", "Level", "Amount", "Attack", "Decay", "Sustain", "Release", "Velocity"
            }};
            const auto prefix = "op" + juce::String (selectedOperator + 1);
            for (size_t control = 0; control < operatorKnobs.size(); ++control)
            {
                operatorAttachments[control].reset();
                operatorAttachments[control] = std::make_unique<SliderAttachment> (
                    state, prefix + suffixes[control], *operatorKnobs[control]);
            }
            routeAttachment.reset();
            lockAttachment.reset();
            routeAttachment = std::make_unique<ComboAttachment> (state, prefix + "Route", route);
            lockAttachment = std::make_unique<ButtonAttachment> (state, prefix + "Lock", lock);
            showOperatorUnits();
            updateControlStates();
            repaint();
        }

        void layoutOperatorKnobs (juce::Rectangle<int> area)
        {
            const int columns = 4;
            const int cellWidth = area.getWidth() / columns;
            const int cellHeight = area.getHeight() / 2;
            for (size_t index = 0; index < operatorKnobs.size(); ++index)
            {
                const int column = (int) index % columns;
                const int row = (int) index / columns;
                auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                                  area.getY() + row * cellHeight,
                                                  cellWidth, cellHeight);
                operatorLabelAreas[index] = cell.removeFromTop (17);
                cell.removeFromBottom (pui::knobgrid::rowGap);   // keeps a read-out off the next row's name
                operatorKnobs[index]->setBounds (cell.reduced (3, 0));
            }
        }

        void layoutGlobalKnobs (juce::Rectangle<int> area)
        {
            constexpr std::array<const char*, 12> ids {{
                "brightness", "motionRate", "motionDepth", "cutoff", "resonance", "drive",
                "chorus", "delay", "reverb", "width", "phaseSpread", "output"
            }};
            const int cellWidth = area.getWidth() / 6;
            const int cellHeight = area.getHeight() / 2;
            for (size_t index = 0; index < ids.size(); ++index)
            {
                auto& knob = globalKnobs.at (ids[index]);
                auto cell = juce::Rectangle<int> (area.getX() + ((int) index % 6) * cellWidth,
                                                  area.getY() + ((int) index / 6) * cellHeight,
                                                  cellWidth, cellHeight);
                knob.labelArea = cell.removeFromTop (16);
                cell.removeFromBottom (pui::knobgrid::rowGap);   // keeps a read-out off the next row's name
                knob.slider->setBounds (cell.reduced (2, 0));
            }
        }

        std::array<juce::Point<float>, OperatorArcadeProcessor::operatorCount> nodeCentres() const
        {
            const float x = (float) graphArea.getX(), y = (float) graphArea.getY();
            return {{
                {x + 122, y + 86}, {x + 302, y + 198}, {x + 481, y + 83},
                {x + 659, y + 199}, {x + 835, y + 82}, {x + 835, y + 215}
            }};
        }

        void paintCabinet (juce::Graphics& graphics)
        {
            auto bounds = getLocalBounds().toFloat();
            graphics.setGradientFill ({ juce::Colour (0xff332B22), bounds.getX(), bounds.getY(),
                                        juce::Colour (0xff0E1010), bounds.getRight(), bounds.getBottom(), false });
            graphics.fillRect (bounds);
            graphics.setColour (juce::Colour (0xffD1A451).withAlpha (.055f));
            for (int y = 4; y < getHeight(); y += 5)
                graphics.drawHorizontalLine (y, 0.0f, (float) getWidth());
            graphics.setColour (juce::Colour (0xff080807));
            graphics.fillRect (0, 63, getWidth(), 6);
            graphics.setColour (juce::Colour (0xffB7863F));
            graphics.fillRect (0, 63, getWidth(), 1);
        }

        void paintHeader (juce::Graphics& graphics)
        {
            graphics.setColour (juce::Colour (0xffF4D47E));
            graphics.setFont (juce::FontOptions (27).withStyle ("Bold"));
            graphics.drawText ("OPERATOR ARCADE", 25, 13, 385, 31, juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xffD65D43));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("6-OP FREQUENCY MODULATION GAME SYSTEM  //  MODEL OA-86",
                               27, 43, 520, 13, juce::Justification::centredLeft);

            graphics.setColour (juce::Colour (0xffAFA58C));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("VOICES " + juce::String (arcade.uiActiveVoices.load()),
                               868, 21, 105, 19, juce::Justification::centredRight);
            graphics.drawText ("PITCH BEND RANGE", 991, 8, 151, 14, juce::Justification::centredLeft);
        }

        // The routing picture follows what the voice does: every operator is
        // mixed into the output by its own OUTPUT amount whatever its ROUTE,
        // and ROUTE only says which operator it also modulates, by MODULATION.
        void paintGraph (juce::Graphics& graphics)
        {
            auto area = graphArea.toFloat();
            graphics.setColour (juce::Colours::black.withAlpha (.38f));
            graphics.fillRoundedRectangle (area.translated (0, 3), 11);
            graphics.setGradientFill ({ juce::Colour (0xff111A18), area.getX(), area.getY(),
                                        juce::Colour (0xff060908), area.getX(), area.getBottom(), false });
            graphics.fillRoundedRectangle (area, 11);
            graphics.setColour (juce::Colour (0xff6C745E));
            graphics.drawRoundedRectangle (area, 11, 1.2f);

            graphics.saveState();
            graphics.reduceClipRegion (graphArea.reduced (1));

            graphics.setColour (juce::Colour (0xff4F745E).withAlpha (.18f));
            for (int x = graphArea.getX() + 18; x < graphArea.getRight(); x += 24)
                graphics.drawVerticalLine (x, area.getY() + 1, area.getBottom() - 1);
            for (int y = graphArea.getY() + 18; y < graphArea.getBottom(); y += 24)
                graphics.drawHorizontalLine (y, area.getX() + 1, area.getRight() - 1);

            constexpr int count = OperatorArcadeProcessor::operatorCount;
            constexpr float nodeRadius = 34.0f;
            const auto nodes = nodeCentres();
            const float gx = area.getX(), gy = area.getY();
            const juce::Rectangle<float> portal (gx + 998.0f, gy + 90.0f, 60.0f, 106.0f);
            const auto unit = [] (juce::Point<float> v)
            {
                const float length = v.getDistanceFromOrigin();
                return length > .001f ? v / length : juce::Point<float> (1.0f, 0.0f);
            };

            // Output cables: one for every operator whose OUTPUT is above zero,
            // as thick as that amount. Each climbs to its own lane along the
            // top and drops into the OUT meter, so none passes behind a node.
            for (int source = 0; source < count; ++source)
            {
                const float level = juce::jlimit (0.0f, 1.0f, levelValues[(size_t) source]->load());
                if (level <= .0005f) continue;
                const float energy = juce::jlimit (0.0f, 1.0f, arcade.uiOperatorEnergy[(size_t) source].load());
                const auto centre = nodes[(size_t) source];
                const float laneY = gy + 8.0f + (float) source * 6.0f;
                const float dropX = portal.getRight() - 5.0f - (float) source * 10.0f;
                juce::Path cable;
                if (source == count - 1)
                {
                    // OP 6 sits right under OP 5, so it leaves sideways.
                    cable.startNewSubPath (centre.x + nodeRadius, centre.y);
                    cable.lineTo (gx + 888.0f, centre.y);
                    cable.lineTo (gx + 888.0f, laneY);
                }
                else
                {
                    cable.startNewSubPath (centre.x, centre.y - nodeRadius);
                    cable.lineTo (centre.x, laneY);
                }
                cable.lineTo (dropX, laneY);
                cable.lineTo (dropX, portal.getY());
                cable = cable.createPathWithRoundedCorners (6.0f);

                const auto colour = operatorColours[(size_t) source];
                const float thickness = 1.2f + level * 3.3f;
                if (energy > .01f)
                {
                    graphics.setColour (colour.withAlpha (energy * .22f));
                    graphics.strokePath (cable, juce::PathStrokeType (thickness + 3.0f, juce::PathStrokeType::curved,
                                                                      juce::PathStrokeType::butt));
                }
                graphics.setColour (colour.withAlpha (.5f + energy * .5f));
                graphics.strokePath (cable, juce::PathStrokeType (thickness, juce::PathStrokeType::curved,
                                                                  juce::PathStrokeType::butt));
                graphics.fillEllipse (dropX - 3.0f, portal.getY() - 3.0f, 6.0f, 6.0f);
            }

            // Modulation cables: dashed, with an arrow into the operator being
            // modulated, as thick as its MODULATION. At an amount of zero the
            // route does nothing, so it is left as a faint hairline.
            for (int source = 0; source < count; ++source)
            {
                const int routeTarget = juce::roundToInt (routeValues[(size_t) source]->load());
                if (routeTarget <= 0) continue;
                const int target = juce::jlimit (0, count - 1, routeTarget - 1);
                const float amount = amountValues[(size_t) source]->load();
                const bool live = amount > .0005f;
                const float energy = juce::jlimit (0.0f, 1.0f, arcade.uiOperatorEnergy[(size_t) source].load());
                const float thickness = live ? 1.2f + std::sqrt (juce::jlimit (0.0f, 1.0f, amount / 12.0f)) * 3.6f : 1.0f;
                const auto colour = operatorColours[(size_t) source].withAlpha (live ? .5f + energy * .5f : .3f);
                const auto start = nodes[(size_t) source];

                juce::Path cable;
                juce::Point<float> tip, heading;
                if (target == source)
                {
                    // Feedback: a loop that leaves the node and comes back in.
                    const juce::Point<float> loop (start.x - nodeRadius - 11.0f, start.y);
                    // It comes out under the node's left edge, goes round
                    // clockwise and points back in above it.
                    cable.addCentredArc (loop.x, loop.y, 17.0f, 17.0f, 0.0f,
                                         juce::MathConstants<float>::pi * .72f,
                                         juce::MathConstants<float>::pi * 2.16f, true);
                    tip = { start.x - nodeRadius + 1.0f, start.y - 11.5f };
                    heading = unit ({ .656f, .755f });
                }
                else
                {
                    const auto end = nodes[(size_t) target];
                    const auto delta = end - start;
                    const float length = juce::jmax (1.0f, delta.getDistanceFromOrigin());
                    const juce::Point<float> normal (-delta.y / length, delta.x / length);
                    const auto control = start + delta * .5f + normal * juce::jmin (46.0f, length * .22f);
                    heading = unit (end - control);
                    tip = end - heading * (nodeRadius + 3.0f);
                    cable.startNewSubPath (start + unit (control - start) * (nodeRadius + 2.0f));
                    cable.quadraticTo (control, tip - heading * 8.0f);
                }

                juce::Path dashed;
                const float dashes[] { 7.0f, 5.0f };
                juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::butt)
                    .createDashedStroke (dashed, cable, dashes, 2);
                graphics.setColour (colour);
                graphics.fillPath (dashed);

                const juce::Point<float> across (-heading.y, heading.x);
                const float half = 4.0f + thickness * .6f;
                juce::Path arrow;
                arrow.addTriangle (tip, tip - heading * 10.0f + across * half, tip - heading * 10.0f - across * half);
                graphics.fillPath (arrow);
            }

            for (size_t index = 0; index < nodes.size(); ++index)
            {
                const float energy = juce::jlimit (0.0f, 1.0f, arcade.uiOperatorEnergy[index].load());
                const auto centre = nodes[index];
                const auto colour = operatorColours[index];
                const bool selected = index == (size_t) selectedOperator;
                const bool over = operatorButtons[index].isOver();
                graphics.setColour (colour.withAlpha (.07f + energy * .24f));
                graphics.fillEllipse (centre.x - 42.0f - energy * 7.0f, centre.y - 42.0f - energy * 7.0f,
                                      84.0f + energy * 14.0f, 84.0f + energy * 14.0f);
                graphics.setGradientFill ({ colour.brighter (over ? .45f : .2f), centre.x, centre.y - 32.0f,
                                            juce::Colour (0xff25251F), centre.x, centre.y + 32.0f, false });
                graphics.fillEllipse (centre.x - nodeRadius, centre.y - nodeRadius, nodeRadius * 2.0f, nodeRadius * 2.0f);
                graphics.setColour (selected ? juce::Colours::white : (over ? colour.brighter (.6f) : colour));
                graphics.drawEllipse (centre.x - nodeRadius, centre.y - nodeRadius, nodeRadius * 2.0f, nodeRadius * 2.0f,
                                      selected ? 2.7f : (over ? 2.0f : 1.4f));
            }

            // The OUT meter: the peak of what leaves the plug-in, on a dB scale.
            const float outDb = juce::Decibels::gainToDecibels (arcade.uiOutputLevel.load(), -100.0f);
            graphics.setColour (juce::Colour (0xff141713));
            graphics.fillRoundedRectangle (portal, 7);
            graphics.setColour (amber.withAlpha (.55f));
            graphics.drawRoundedRectangle (portal, 7, 2);
            const float portalCentreY = portal.getCentreY();
            const auto ledY = [portalCentreY] (int led) { return portalCentreY + 34.0f - (float) led * 10.0f; };
            for (int led = 0; led < 8; ++led)
            {
                // One light for every 6 dB: -48 at the bottom, -6 at the top.
                const bool lit = outDb > -48.0f + (float) led * 6.0f;
                graphics.setColour ((led > 5 ? red : amber).withAlpha (lit ? .9f : .12f));
                graphics.fillRoundedRectangle (portal.getCentreX() - 18.0f, ledY (led), 36, 5, 1.5f);
            }
            graphics.setColour (juce::Colour (0xffE7D7AC));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("OUTPUT", (int) portal.getX() - 10, (int) portal.getBottom() + 4,
                               (int) portal.getWidth() + 20, 13, juce::Justification::centred);
            graphics.setColour (juce::Colour (0xff8D9984));
            graphics.setFont (juce::FontOptions (10));
            for (const auto& [led, name] : { std::pair<int, const char*> { 7, "-6" }, { 4, "-24" }, { 0, "-48" } })
            {
                const int y = (int) ledY (led) + 2;
                graphics.drawHorizontalLine (y, portal.getRight() + 3.0f, portal.getRight() + 8.0f);
                graphics.drawText (name, (int) portal.getRight() + 11, y - 6, 30, 12,
                                   juce::Justification::centredLeft);
            }
            graphics.drawText ("dB", (int) portal.getRight() + 11, (int) portal.getY() - 2, 30, 12,
                               juce::Justification::centredLeft);

            paintScope (graphics, juce::Rectangle<int> (graphArea.getX() + 902, graphArea.getY() + 110, 86, 60));

            // The key.
            auto key = juce::Rectangle<int> (graphArea.getX() + 14, graphArea.getBottom() - 21,
                                             graphArea.getWidth() - 28, 14);
            const juce::Colour keyText (0xff8D9984), keyLine (0xffE7D7AC);
            graphics.setColour (keyText);
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("CLICK AN OPERATOR TO EDIT", key.removeFromLeft (190), juce::Justification::centredLeft);
            const juce::Font keyFont (juce::FontOptions (10.5f));
            graphics.setFont (keyFont);
            const auto keyEntry = [&] (int kind, const juce::String& name)
            {
                auto sample = key.removeFromLeft (30).toFloat();
                const float y = sample.getCentreY();
                graphics.setColour (keyLine);
                if (kind == 0)
                    graphics.drawLine (sample.getX(), y, sample.getRight() - 4.0f, y, 2.4f);
                else if (kind == 1)
                {
                    const float dashes[] { 5.0f, 3.0f };
                    graphics.drawDashedLine ({ sample.getX(), y, sample.getRight() - 10.0f, y }, dashes, 2, 2.0f);
                    juce::Path arrow;
                    arrow.addTriangle (sample.getRight() - 3.0f, y, sample.getRight() - 11.0f, y - 4.0f,
                                       sample.getRight() - 11.0f, y + 4.0f);
                    graphics.fillPath (arrow);
                }
                else
                {
                    graphics.setColour (keyLine.withAlpha (.3f));
                    graphics.fillEllipse (sample.getX() + 6.0f, y - 7.0f, 14.0f, 14.0f);
                    graphics.setColour (keyLine);
                    graphics.drawEllipse (sample.getX() + 9.0f, y - 4.0f, 8.0f, 8.0f, 1.2f);
                }
                const int width = juce::GlyphArrangement::getStringWidthInt (keyFont, name) + 18;
                graphics.setColour (keyText);
                graphics.drawText (name, key.removeFromLeft (juce::jmin (width, key.getWidth())),
                                   juce::Justification::centredLeft);
            };
            keyEntry (0, "To the output, as thick as its Output");
            keyEntry (1, "Modulates that operator, as thick as its Modulation");
            keyEntry (2, "Glow: the operator is sounding");

            graphics.restoreState();
        }

        // The final left output, oldest on the left. The box is full scale
        // high, and the trace cannot leave it.
        void paintScope (juce::Graphics& graphics, juce::Rectangle<int> box)
        {
            const auto area = box.toFloat();
            graphics.setColour (juce::Colour (0xffE7D7AC));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("OUTPUT WAVE", box.getX() - 8, box.getY() - 15, box.getWidth() + 16, 13,
                               juce::Justification::centred);
            const double rate = arcade.getSampleRate() > 0.0 ? arcade.getSampleRate() : 48000.0;
            const double milliseconds = (double) OperatorArcadeProcessor::scopeSize * 8.0 * 1000.0 / rate;
            graphics.setColour (juce::Colour (0xff8D9984));
            graphics.setFont (juce::FontOptions (10));
            graphics.drawText ("last " + juce::String (juce::roundToInt (milliseconds)) + " ms, +/-1.0",
                               box.getX() - 8, box.getBottom() + 2, box.getWidth() + 16, 13,
                               juce::Justification::centred);

            graphics.setColour (juce::Colour (0xff020605));
            graphics.fillRoundedRectangle (area, 4);
            graphics.setColour (juce::Colour (0xff5EE7A6).withAlpha (.17f));
            graphics.drawHorizontalLine ((int) area.getCentreY(), area.getX(), area.getRight());
            juce::Path path;
            const int write = arcade.uiScopeWrite.load();
            for (int point = 0; point < OperatorArcadeProcessor::scopeSize; ++point)
            {
                const int index = (int) (((unsigned int) write + (unsigned int) point)
                                         % (unsigned int) OperatorArcadeProcessor::scopeSize);
                const float x = area.getX() + (float) point * area.getWidth()
                    / (float) (OperatorArcadeProcessor::scopeSize - 1);
                const float sample = juce::jlimit (-1.0f, 1.0f, arcade.uiScope[(size_t) index].load());
                const float y = area.getCentreY() - sample * area.getHeight() * .46f;
                if (point == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            graphics.saveState();
            graphics.reduceClipRegion (box);
            graphics.setColour (juce::Colour (0xff5EE7A6).withAlpha (.22f));
            graphics.strokePath (path, juce::PathStrokeType (4.0f));
            graphics.setColour (juce::Colour (0xff8DFFD0));
            graphics.strokePath (path, juce::PathStrokeType (1.1f));
            graphics.restoreState();
        }

        void paintControlPanel (juce::Graphics& graphics)
        {
            paintCard (graphics, operatorCard.toFloat());
            paintCard (graphics, globalCard.toFloat());
            graphics.setColour (operatorColours[(size_t) selectedOperator]);
            graphics.setFont (juce::FontOptions (13).withStyle ("Bold"));
            graphics.drawText ("OPERATOR " + juce::String (selectedOperator + 1),
                               operatorCard.getX() + 14, operatorCard.getY() + 12, 230, 18,
                               juce::Justification::centredLeft);
            graphics.setColour (juce::Colour (0xff8F8874));
            graphics.setFont (juce::FontOptions (10).withStyle ("Bold"));
            graphics.drawText ("ALSO MODULATES", route.getX(), route.getY() - 13, route.getWidth(), 12,
                               juce::Justification::centredLeft);

            graphics.setColour (juce::Colour (0xffF1D27B));
            graphics.setFont (juce::FontOptions (13).withStyle ("Bold"));
            graphics.drawText ("TONE, MOTION AND EFFECTS", globalCard.getX() + 14, globalCard.getY() + 12,
                               320, 18, juce::Justification::centredLeft);

            graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            for (size_t index = 0; index < operatorLabelAreas.size(); ++index)
            {
                graphics.setColour (operatorColours[(size_t) selectedOperator].withAlpha (.85f));
                graphics.drawText (operatorLabelsText[index], operatorLabelAreas[index],
                                   juce::Justification::centred);
            }
            for (const auto& [id, knob] : globalKnobs)
            {
                juce::ignoreUnused (id);
                graphics.setColour (juce::Colour (0xffCDBD96));
                graphics.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            graphics.setColour (juce::Colour (0xff877F6D));
            graphics.setFont (juce::FontOptions (10));
            graphics.drawFittedText ("Mutate changes every operator that is not locked, by the Mutation amount. "
                                     "Every cable, lock and control is saved with the project.",
                                     mutationNote, juce::Justification::centredLeft, 2);
        }

        void paintCard (juce::Graphics& graphics, juce::Rectangle<float> area)
        {
            graphics.setColour (juce::Colours::black.withAlpha (.35f));
            graphics.fillRoundedRectangle (area.translated (0, 3), 9);
            graphics.setGradientFill ({ juce::Colour (0xff29261F), area.getX(), area.getY(),
                                        juce::Colour (0xff171713), area.getX(), area.getBottom(), false });
            graphics.fillRoundedRectangle (area, 9);
            graphics.setColour (juce::Colour (0xff756849));
            graphics.drawRoundedRectangle (area, 9, 1);
            graphics.setColour (amber.withAlpha (.65f));
            graphics.fillRoundedRectangle (area.getX() + 1, area.getY() + 1, area.getWidth() - 2, 2, 1);
        }

        OperatorArcadeProcessor& arcade;
        juce::AudioProcessorValueTreeState& state;
        // An OP button has no face of its own: its node circle is painted in
        // the routing picture, which also shows when the pointer is over it.
        // Its name is set in two lines, "OPERATOR" over the number, to fit
        // inside the node.
        struct NodeButtonLook final : public juce::LookAndFeel_V4
        {
            void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override {}

            void drawButtonText (juce::Graphics& graphics, juce::TextButton& button, bool, bool) override
            {
                const auto text = button.getButtonText();
                auto area = button.getLocalBounds();
                graphics.setColour (button.findColour (button.getToggleState() ? juce::TextButton::textColourOnId
                                                                                : juce::TextButton::textColourOffId));
                graphics.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                graphics.drawText (text.upToLastOccurrenceOf (" ", false, false), area.removeFromTop (14),
                                   juce::Justification::centredBottom);
                graphics.setFont (juce::FontOptions (19.0f).withStyle ("Bold"));
                graphics.drawText (text.fromLastOccurrenceOf (" ", false, false), area,
                                   juce::Justification::centredTop);
            }
        };

        pui::ArcKnobLNF operatorLook, globalLook;
        NodeButtonLook nodeLook;
        const juce::Colour amber { 0xffE7B650 }, red { 0xffD85A48 };
        const std::array<juce::Colour, OperatorArcadeProcessor::operatorCount> operatorColours {{
            juce::Colour (0xff52D8B0), juce::Colour (0xffF1C453), juce::Colour (0xffED7354),
            juce::Colour (0xff63A9E8), juce::Colour (0xffC77CE8), juce::Colour (0xffE58DAD)
        }};

        juce::ComboBox pitchRange, route;
        juce::ToggleButton lock;
        juce::TextButton mutate;
        std::unique_ptr<ComboAttachment> pitchAttachment, routeAttachment;
        std::unique_ptr<ButtonAttachment> lockAttachment;
        std::array<juce::TextButton, OperatorArcadeProcessor::operatorCount> operatorButtons;
        std::array<std::unique_ptr<juce::Slider>, 8> operatorKnobs;
        std::array<std::unique_ptr<SliderAttachment>, 8> operatorAttachments;
        std::array<std::atomic<float>*, OperatorArcadeProcessor::operatorCount> routeValues {},
                                                                                levelValues {}, amountValues {};
        std::array<juce::String, 8> operatorLabelsText;
        std::array<juce::Rectangle<int>, 8> operatorLabelAreas;
        std::map<juce::String, GlobalKnob> globalKnobs;
        int selectedOperator = 0;
        juce::Rectangle<int> graphArea, operatorCard, globalCard, mutationNote;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OperatorArcadeEditor)
    };
}
