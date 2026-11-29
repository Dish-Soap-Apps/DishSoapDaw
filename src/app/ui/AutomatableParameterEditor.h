#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "theme/Tokens.h"

#include <cmath>
#include <functional>
#include <memory>
#include <utility>

namespace dishsoap
{
    // Host-owned plugin parameter list used in the Devices sidebar. Unlike
    // JUCE's GenericAudioProcessorEditor, every visible row owns the parameter
    // index it represents, so a context click can safely target automation
    // without depending on private component-tree ordering.
    class AutomatableParameterEditor final : public juce::AudioProcessorEditor,
                                               private juce::ListBoxModel
    {
    public:
        using AutomateCallback = std::function<void (int /* parameter index */)>;

        AutomatableParameterEditor (juce::AudioProcessor& processorToEdit,
                                    AutomateCallback automate)
            : juce::AudioProcessorEditor (processorToEdit),
              hostedProcessor (processorToEdit), onAutomate (std::move (automate))
        {
            parameterList.setName ("Plugin parameters");
            parameterList.setTitle ("Plugin parameters");
            parameterList.setModel (this);
            parameterList.setRowHeight (rowHeight);
            parameterList.setOutlineThickness (0);
            parameterList.setColour (juce::ListBox::backgroundColourId,
                                     theme::colour::surface);
            parameterList.setColour (juce::ListBox::outlineColourId,
                                     theme::colour::line);
            addAndMakeVisible (parameterList);
            setSize (400, 120); // The ListBox, not the outer viewport, scrolls.
        }

        ~AutomatableParameterEditor() override
        {
            parameterList.setModel (nullptr);
        }

        int getNumRows() override
        {
            return hostedProcessor.getParameters().size();
        }

        juce::Component* refreshComponentForRow (int rowNumber, bool,
                                                  juce::Component* existing) override
        {
            const auto& parameters = hostedProcessor.getParameters();
            if (! juce::isPositiveAndBelow (rowNumber, parameters.size())
                || parameters[rowNumber] == nullptr)
            {
                delete existing;
                return nullptr;
            }

            if (auto* row = dynamic_cast<ParameterRow*> (existing);
                row != nullptr && row->represents (*parameters[rowNumber], rowNumber))
                return row;

            delete existing;
            return new ParameterRow (
                *parameters[rowNumber], rowNumber,
                [safe = juce::Component::SafePointer<AutomatableParameterEditor> (this)] (int index)
                {
                    if (safe != nullptr && safe->onAutomate)
                        safe->onAutomate (index);
                });
        }

        void paintListBoxItem (int rowNumber, juce::Graphics& g, int width,
                               int height, bool) override
        {
            if ((rowNumber & 1) != 0)
                g.fillAll (theme::colour::surface2.withAlpha (0.32f));
            g.setColour (theme::colour::line.withAlpha (0.7f));
            g.fillRect (0, height - 1, width, 1);
        }

        void resized() override
        {
            parameterList.setBounds (getLocalBounds());
        }

        // A row is the parameter's name beside its Automate button, then its
        // control, each a full-size press target.
        static constexpr int rowHeight = 4 + theme::metrics::control + 4 + theme::metrics::control + 4;

    private:

        class ContextSlider final : public juce::Slider
        {
        public:
            std::function<void (juce::Component&)> onContext;
            void mouseDown (const juce::MouseEvent& event) override
            {
                if (event.mods.isPopupMenu())
                {
                    if (onContext) onContext (*this);
                    return;
                }
                juce::Slider::mouseDown (event);
            }
        };

        class ContextToggle final : public juce::ToggleButton
        {
        public:
            std::function<void (juce::Component&)> onContext;
            void mouseDown (const juce::MouseEvent& event) override
            {
                if (event.mods.isPopupMenu())
                {
                    if (onContext) onContext (*this);
                    return;
                }
                juce::ToggleButton::mouseDown (event);
            }
        };

        class ContextChoice final : public juce::ComboBox
        {
        public:
            std::function<void (juce::Component&)> onContext;
            void mouseDown (const juce::MouseEvent& event) override
            {
                if (event.mods.isPopupMenu())
                {
                    if (onContext) onContext (*this);
                    return;
                }
                juce::ComboBox::mouseDown (event);
            }
        };

        class ParameterRow final : public juce::Component,
                                   private juce::Timer
        {
        public:
            ParameterRow (juce::AudioProcessorParameter& parameterToEdit,
                          int parameterIndex, AutomateCallback automate)
                : parameter (parameterToEdit), index (parameterIndex),
                  onAutomate (std::move (automate)),
                  valueStrings (parameter.getAllValueStrings())
            {
                const auto rawName = parameter.getName (128).trim();
                name = rawName.isNotEmpty()
                    ? rawName : "Parameter " + juce::String (index + 1);
                setComponentID ("parameter-row-" + juce::String (index));
                setFocusContainerType (juce::Component::FocusContainerType::keyboardFocusContainer);

                nameLabel.setText (name, juce::dontSendNotification);
                nameLabel.setTooltip (name);
                nameLabel.setColour (juce::Label::textColourId, theme::colour::text);
                nameLabel.setFont (theme::type::body());
                nameLabel.setJustificationType (juce::Justification::centredLeft);
                nameLabel.setInterceptsMouseClicks (false, false);
                nameLabel.setAccessible (false);
                addAndMakeVisible (nameLabel);

                const bool automatable = parameter.isAutomatable();
                automateButton.setButtonText (automatable ? "Automate" : "Fixed");
                automateButton.setName ("Automate " + name);
                automateButton.setTitle ("Automate " + name);
                automateButton.setDescription (automatable
                    ? "Creates or reveals this parameter's automation lane"
                    : "This plugin marks the parameter as not automatable");
                automateButton.setTooltip (automateButton.getDescription());
                automateButton.setEnabled (automatable);
                automateButton.onClick = [this] { requestAutomation(); };
                addAndMakeVisible (automateButton);

                const auto showContext = [this] (juce::Component&)
                {
                    requestAutomation();
                };
                slider.onContext = showContext;
                toggle.onContext = showContext;
                choice.onContext = showContext;

                const auto controlTip = automatable
                    ? "Right-click to reveal the automation lane for " + name
                    : name + " cannot be automated";

                const auto steps = parameter.getNumSteps();
                if (parameter.isBoolean() || steps == 2)
                {
                    kind = Kind::toggle;
                    toggle.setName (name);
                    toggle.setTitle (name);
                    toggle.setTooltip (controlTip);
                    toggle.setWantsKeyboardFocus (true);
                    toggle.setClickingTogglesState (true);
                    toggle.onClick = [this]
                    {
                        float value = toggle.getToggleState() ? 1.0f : 0.0f;
                        if (valueStrings.size() >= 2)
                            value = parameter.getValueForText (
                                valueStrings[toggle.getToggleState() ? 1 : 0]);
                        setCompleteValue (value);
                    };
                    addAndMakeVisible (toggle);
                }
                else if (steps > 1 && steps < 1000 && ! valueStrings.isEmpty()
                         && std::abs (steps - valueStrings.size()) <= 1)
                {
                    kind = Kind::choice;
                    choice.setName (name);
                    choice.setTitle (name);
                    choice.setTooltip (controlTip);
                    choice.setWantsKeyboardFocus (true);
                    choice.addItemList (valueStrings, 1);
                    choice.onChange = [this]
                    {
                        if (updating || choice.getSelectedItemIndex() < 0)
                            return;
                        setCompleteValue (parameter.getValueForText (choice.getText()));
                    };
                    addAndMakeVisible (choice);
                }
                else
                {
                    kind = Kind::slider;
                    slider.setName (name);
                    slider.setTitle (name);
                    slider.setTooltip (controlTip);
                    slider.setWantsKeyboardFocus (true);
                    slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 92, 30);
                    slider.setScrollWheelEnabled (false);
                    const double interval = steps > 1
                        && steps != juce::AudioProcessor::getDefaultNumParameterSteps()
                            ? 1.0 / (double) (steps - 1) : 0.0;
                    slider.setRange (0.0, 1.0, interval);
                    slider.setDoubleClickReturnValue (true, parameter.getDefaultValue());
                    slider.textFromValueFunction = [this] (double value)
                    {
                        const auto text = parameter.getText ((float) value, 64);
                        const auto unit = parameter.getLabel();
                        return unit.isEmpty() || text.endsWithIgnoreCase (unit)
                            ? text : text + " " + unit;
                    };
                    slider.valueFromTextFunction = [this] (const juce::String& text)
                    {
                        const auto unit = parameter.getLabel();
                        const auto trimmed = text.trim();
                        const auto value = unit.isNotEmpty()
                                && trimmed.endsWithIgnoreCase (unit)
                            ? trimmed.dropLastCharacters (unit.length()).trimEnd()
                            : trimmed;
                        return (double) parameter.getValueForText (value);
                    };
                    slider.onDragStart = [this]
                    {
                        dragging = true;
                        parameter.beginChangeGesture();
                    };
                    slider.onValueChange = [this]
                    {
                        if (updating)
                            return;
                        const auto value = (float) slider.getValue();
                        if (dragging)
                        {
                            parameter.setValueNotifyingHost (value);
                            lastValue = value;
                        }
                        else
                            setCompleteValue (value);
                    };
                    slider.onDragEnd = [this]
                    {
                        if (dragging)
                            parameter.endChangeGesture();
                        dragging = false;
                    };
                    addAndMakeVisible (slider);
                }

                syncFromParameter (true);
                startTimerHz (20);
            }

            ~ParameterRow() override
            {
                // Closing/replacing the editor during a drag must not leave a
                // hosted parameter with an unterminated host gesture.
                if (dragging)
                    parameter.endChangeGesture();
            }

            bool represents (const juce::AudioProcessorParameter& candidate,
                             int candidateIndex) const noexcept
            {
                return &parameter == &candidate && index == candidateIndex;
            }

            void resized() override
            {
                auto area = getLocalBounds().reduced (6, 4);
                auto heading = area.removeFromTop (theme::metrics::control);
                automateButton.setBounds (heading.removeFromRight (84));
                heading.removeFromRight (6);
                nameLabel.setBounds (heading);
                area.removeFromTop (4);

                if (kind == Kind::toggle) toggle.setBounds (area);
                else if (kind == Kind::choice) choice.setBounds (area);
                else slider.setBounds (area);
            }

        private:
            enum class Kind { slider, toggle, choice };

            void timerCallback() override
            {
                if (! dragging && std::abs (parameter.getValue() - lastValue) > 1.0e-7f)
                    syncFromParameter (false);
            }

            void syncFromParameter (bool force)
            {
                const auto current = parameter.getValue();
                if (! force && dragging)
                    return;
                const juce::ScopedValueSetter<bool> guard (updating, true);
                if (kind == Kind::toggle)
                {
                    bool on = current >= 0.5f;
                    if (valueStrings.size() >= 2)
                    {
                        const auto textIndex = valueStrings.indexOf (
                            parameter.getCurrentValueAsText());
                        if (textIndex >= 0) on = textIndex != 0;
                    }
                    toggle.setToggleState (on, juce::dontSendNotification);
                    toggle.setButtonText (parameter.getCurrentValueAsText());
                }
                else if (kind == Kind::choice)
                {
                    auto selected = valueStrings.indexOf (parameter.getCurrentValueAsText());
                    if (selected < 0)
                        selected = juce::roundToInt (
                            current * (float) juce::jmax (0, valueStrings.size() - 1));
                    choice.setSelectedItemIndex (selected, juce::dontSendNotification);
                }
                else
                    slider.setValue (current, juce::dontSendNotification);
                lastValue = current;
            }

            void setCompleteValue (float value)
            {
                value = juce::jlimit (0.0f, 1.0f, value);
                if (std::abs (parameter.getValue() - value) <= 1.0e-7f)
                {
                    syncFromParameter (true);
                    return;
                }
                parameter.beginChangeGesture();
                parameter.setValueNotifyingHost (value);
                parameter.endChangeGesture();
                syncFromParameter (true);
            }

            void requestAutomation()
            {
                if (parameter.isAutomatable() && onAutomate)
                    onAutomate (index);
            }

            juce::AudioProcessorParameter& parameter;
            const int index;
            AutomateCallback onAutomate;
            const juce::StringArray valueStrings;
            juce::String name;
            Kind kind = Kind::slider;
            juce::Label nameLabel;
            juce::TextButton automateButton;
            ContextSlider slider;
            ContextToggle toggle;
            ContextChoice choice;
            float lastValue = -1.0f;
            bool updating = false;
            bool dragging = false;

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParameterRow)
        };

        juce::AudioProcessor& hostedProcessor;
        AutomateCallback onAutomate;
        juce::ListBox parameterList;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AutomatableParameterEditor)
    };
}
