#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

#include "../model/ProjectModel.h"
#include "../model/ControlSurface.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    class MidiMappingsPanel : public juce::Component,
                              private juce::ValueTree::Listener
    {
    public:
        std::function<void (juce::String commandId)> onLearnCommand;
        std::function<void()> onConfigureSurface;

        MidiMappingsPanel (ProjectModel& projectModel,
                           std::function<juce::String (juce::ValueTree)> nameForTarget)
            : model (projectModel), targetName (std::move (nameForTarget))
        {
            setTitle ("MIDI mappings");
            setDescription ("Edit learned MIDI controller assignments and ranges");
            hint.setText ("Learn parameters from their controls, or choose a command here.",
                          juce::dontSendNotification);
            hint.setFont (theme::type::ui (12.0f));
            hint.setColour (juce::Label::textColourId, theme::colour::dim);
            addAndMakeVisible (hint);

            clearAll.setButtonText ("Clear all");
            clearAll.onClick = [this]
            {
                if (ProjectModel::getMidiMappings (model.state).getNumChildren() == 0) return;
                model.undo.beginNewTransaction ("Clear MIDI mappings");
                model.clearMidiMappings();
            };
            addAndMakeVisible (clearAll);

            configureSurface.setButtonText ("Control surface...");
            configureSurface.setTooltip ("Choose an MCU or HUI device and feedback port");
            configureSurface.onClick = [this]
            { if (onConfigureSurface) onConfigureSurface(); };
            addAndMakeVisible (configureSurface);

            learnCommand.setButtonText ("Learn command...");
            learnCommand.setTooltip ("Map a pedal, button, or controller switch to an app command");
            learnCommand.onClick = [this]
            {
                juce::PopupMenu menu;
                int item = 100;
                for (int value = (int) control_surface::Command::play;
                     value <= (int) control_surface::Command::redo; ++value)
                {
                    const auto command = static_cast<control_surface::Command> (value);
                    menu.addItem (item++, control_surface::commandName (command));
                }
                menu.showMenuAsync (juce::PopupMenu::Options(), [this] (int result)
                {
                    if (result < 100 || ! onLearnCommand) return;
                    const auto command = static_cast<control_surface::Command> (
                        (int) control_surface::Command::play + result - 100);
                    onLearnCommand (control_surface::commandId (command));
                });
            };
            addAndMakeVisible (learnCommand);

            empty.setText ("No learned MIDI mappings yet.", juce::dontSendNotification);
            empty.setJustificationType (juce::Justification::centred);
            empty.setFont (theme::type::ui (13.0f));
            empty.setColour (juce::Label::textColourId, theme::colour::dim);
            addAndMakeVisible (empty);

            viewport.setViewedComponent (&list, false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);

            model.state.addListener (this);
            rebuild();
            setSize (620, 430);
        }

        ~MidiMappingsPanel() override { model.state.removeListener (this); }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void resized() override
        {
            auto bounds = getLocalBounds().reduced (12);
            auto header = bounds.removeFromTop (26);
            clearAll.setBounds (header.removeFromRight (80));
            header.removeFromRight (8);
            configureSurface.setBounds (header.removeFromRight (126));
            header.removeFromRight (6);
            learnCommand.setBounds (header.removeFromRight (122));
            header.removeFromRight (8);
            hint.setBounds (header);
            bounds.removeFromTop (8);
            viewport.setBounds (bounds);
            empty.setBounds (bounds);
            layoutRows();
        }

    private:
        struct Row : public juce::Component
        {
            Row (MidiMappingsPanel& panel, juce::ValueTree mappingNode)
                : owner (panel), mapping (mappingNode)
            {
                target.setText (owner.targetName ? owner.targetName (mapping) : "Mapped target",
                                juce::dontSendNotification);
                target.setFont (theme::type::ui (12.5f));
                target.setColour (juce::Label::textColourId, theme::colour::text);
                addAndMakeVisible (target);

                auto sourceText = prettyController (mapping[ids::controllerRef].toString());
                const auto sourceDevice = mapping[ids::sourceDevice].toString();
                if (sourceDevice.isNotEmpty())
                {
                    juce::String deviceName = "saved device";
                    for (const auto& device : juce::MidiInput::getAvailableDevices())
                        if (device.identifier == sourceDevice)
                            deviceName = device.name;
                    sourceText += juce::String::fromUTF8 (" · ") + deviceName;
                    source.setTooltip ("Only from MIDI input: " + sourceDevice);
                }
                source.setText (sourceText, juce::dontSendNotification);
                source.setFont (theme::type::ui (11.5f));
                source.setColour (juce::Label::textColourId, theme::colour::accent2);
                addAndMakeVisible (source);

                channel.addItem ("Any ch", 1);
                for (int ch = 1; ch <= 16; ++ch)
                    channel.addItem ("Ch " + juce::String (ch), ch + 1);
                channel.setSelectedId ((int) mapping.getProperty (ids::channel, 0) + 1,
                                       juce::dontSendNotification);
                channel.onChange = [this]
                {
                    owner.model.undo.beginNewTransaction ("MIDI mapping channel");
                    owner.model.setMidiMappingChannel (mapping, channel.getSelectedId() - 1);
                };
                addAndMakeVisible (channel);

                configureRange (minimum, "Min", (float) mapping.getProperty (ids::minValue, 0.0f));
                configureRange (maximum, "Max", (float) mapping.getProperty (ids::maxValue, 1.0f));
                minimum.onValueChange = [this] { storeRange(); };
                maximum.onValueChange = [this] { storeRange(); };
                minimum.onDragStart = maximum.onDragStart = [this]
                { owner.model.undo.beginNewTransaction ("MIDI mapping range"); };
                addAndMakeVisible (minimum);
                addAndMakeVisible (maximum);

                remove.setButtonText (juce::String::fromUTF8 ("\xE2\x9C\x95"));
                remove.setTooltip ("Remove this MIDI mapping");
                remove.onClick = [safe = juce::Component::SafePointer<MidiMappingsPanel> (&owner),
                                  node = mapping]
                {
                    juce::MessageManager::callAsync ([safe, node]
                    {
                        if (safe == nullptr) return;
                        safe->model.undo.beginNewTransaction ("Remove MIDI mapping");
                        safe->model.removeMidiMapping (node);
                    });
                };
                addAndMakeVisible (remove);
            }

            void paint (juce::Graphics& g) override
            {
                auto b = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (theme::colour::surface2);
                g.fillRoundedRectangle (b, 4.0f);
                g.setColour (theme::colour::line);
                g.drawRoundedRectangle (b, 4.0f, 1.0f);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (8, 5);
                remove.setBounds (r.removeFromRight (24));
                maximum.setBounds (r.removeFromRight (98).reduced (3, 0));
                minimum.setBounds (r.removeFromRight (98).reduced (3, 0));
                channel.setBounds (r.removeFromRight (78).reduced (3, 0));
                auto left = r;
                target.setBounds (left.removeFromTop (19));
                source.setBounds (left);
            }

            static juce::String prettyController (const juce::String& ref)
            {
                if (ref.startsWith ("cc")) return "CC " + ref.substring (2);
                if (ref == "pitchbend") return "Pitch bend";
                if (ref == "chanpress") return "Channel pressure";
                if (ref.startsWith ("keypress")) return "Poly pressure " + ref.substring (8);
                if (ref.startsWith ("note")) return "Note " + ref.substring (4);
                return ref;
            }

            static void configureRange (juce::Slider& slider, const juce::String& prefix,
                                        float initial)
            {
                slider.setSliderStyle (juce::Slider::LinearHorizontal);
                slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 46, 18);
                slider.setRange (0.0, 1.0, 0.001);
                slider.setValue (initial, juce::dontSendNotification);
                slider.textFromValueFunction = [prefix] (double value)
                { return prefix + " " + juce::String ((int) std::round (value * 100.0)); };
            }

            void storeRange()
            {
                owner.model.setMidiMappingRange (mapping, (float) minimum.getValue(),
                                                 (float) maximum.getValue());
            }

            MidiMappingsPanel& owner;
            juce::ValueTree mapping;
            juce::Label target, source;
            juce::ComboBox channel;
            juce::Slider minimum, maximum;
            juce::TextButton remove;
        };

        void rebuild()
        {
            rows.clear();
            for (const auto mapping : ProjectModel::getMidiMappings (model.state))
                if (mapping.hasType (ids::MidiMapping))
                {
                    auto row = std::make_unique<Row> (*this, mapping);
                    list.addAndMakeVisible (*row);
                    rows.push_back (std::move (row));
                }
            const bool hasRows = ! rows.empty();
            empty.setVisible (! hasRows);
            clearAll.setEnabled (hasRows);
            layoutRows();
        }

        void layoutRows()
        {
            const int width = juce::jmax (10, viewport.getWidth() - 13);
            int y = 0;
            for (auto& row : rows)
            {
                row->setBounds (0, y, width, 52);
                y += 58;
            }
            list.setSize (width, juce::jmax (y, viewport.getHeight()));
        }

        void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree&) override
        { if (parent.hasType (ids::MidiMappings)) rebuild(); }
        void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree&, int) override
        { if (parent.hasType (ids::MidiMappings)) rebuild(); }
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override {}

        ProjectModel& model;
        std::function<juce::String (juce::ValueTree)> targetName;
        juce::Label hint, empty;
        juce::TextButton clearAll, configureSurface, learnCommand;
        juce::Viewport viewport;
        juce::Component list;
        std::vector<std::unique_ptr<Row>> rows;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiMappingsPanel)
    };
}
