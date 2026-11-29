#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>
#include "../io/OfflineRender.h"
#include "theme/Tokens.h"
#include "ActionButton.h"

namespace dishsoap
{
    struct HardwareReturnOption
    {
        juce::String label;
        int firstChannel = 0;   // compact channel index in the device callback
        int numChannels = 2;
    };

    struct HardwareBounceParams
    {
        bool useLoopRegion = false;
        bool useSelection = false;
        int returnOption = 0;
        int bitDepth = 24;
        TailMode tail = TailMode::autoDetect;
    };

    // A deliberately small, separate sheet. Hardware bounce has constraints
    // that offline delivery does not: it always writes WAV at the live device
    // rate and must name the physical return being captured.
    class HardwareBouncePanel : public juce::Component
    {
    public:
        std::function<void (const HardwareBounceParams&)> onConfirm;
        std::function<void()> onCancel;

        HardwareBouncePanel (std::vector<HardwareReturnOption> returnChoices,
                             bool hasLoopRegion, bool hasSelection,
                             double sampleRate, double latencyMs)
            : choices (std::move (returnChoices))
        {
            auto row = [this] (juce::Label& label, const char* text, juce::ComboBox& box)
            {
                addAndMakeVisible (label);
                label.setText (text, juce::dontSendNotification);
                label.setColour (juce::Label::textColourId, theme::colour::dim);
                label.setFont (theme::type::body());
                addAndMakeVisible (box);
            };

            addAndMakeVisible (explanation);
            explanation.setText (
                "Plays Master through the current hardware output and records the selected return.",
                juce::dontSendNotification);
            explanation.setColour (juce::Label::textColourId, theme::colour::text);
            explanation.setJustificationType (juce::Justification::centredLeft);

            row (rangeLabel, "Range", rangeBox);
            rangeBox.addItem ("Whole song", 1);
            rangeBox.addItem ("Loop region", 2);
            rangeBox.addItem ("Selected clips", 3);
            rangeBox.setItemEnabled (2, hasLoopRegion);
            rangeBox.setItemEnabled (3, hasSelection);
            rangeBox.setSelectedId (1, juce::dontSendNotification);

            row (returnLabel, "Return", returnBox);
            for (int i = 0; i < (int) choices.size(); ++i)
                returnBox.addItem (choices[(size_t) i].label, i + 1);
            returnBox.setSelectedId (choices.empty() ? 0 : 1, juce::dontSendNotification);
            returnBox.setTooltip (
                "The interface input receiving your external processor's output.");

            row (depthLabel, "WAV", depthBox);
            depthBox.addItem ("24-bit", 1);
            depthBox.addItem ("32-bit float", 2);
            depthBox.setSelectedId (1, juce::dontSendNotification);

            row (tailLabel, "Tail", tailBox);
            tailBox.addItem ("Auto (wait for the return to fall silent)", 1);
            tailBox.addItem ("Fixed 3 seconds", 2);
            tailBox.addItem ("None", 3);
            tailBox.setSelectedId (1, juce::dontSendNotification);

            addAndMakeVisible (details);
            details.setText ("Device rate: " + juce::String (sampleRate / 1000.0, 1)
                                 + " kHz  |  latency trim: " + juce::String (latencyMs, 1) + " ms",
                             juce::dontSendNotification);
            details.setColour (juce::Label::textColourId, theme::colour::dim);

            addAndMakeVisible (bounceButton);
            bounceButton.setEnabled (! choices.empty());
            bounceButton.onClick = [this]
            {
                HardwareBounceParams p;
                p.useLoopRegion = rangeBox.getSelectedId() == 2;
                p.useSelection = rangeBox.getSelectedId() == 3;
                p.returnOption = juce::jmax (0, returnBox.getSelectedId() - 1);
                p.bitDepth = depthBox.getSelectedId() == 2 ? 32 : 24;
                p.tail = tailBox.getSelectedId() == 1 ? TailMode::autoDetect
                       : tailBox.getSelectedId() == 2 ? TailMode::fixedThree
                                                      : TailMode::none;
                if (onConfirm) onConfirm (p);
            };

            addAndMakeVisible (cancelButton);
            cancelButton.onClick = [this] { if (onCancel) onCancel(); };
            setSize (480, 300);
        }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void resized() override
        {
            namespace sp = theme::space;
            auto area = getLocalBounds().reduced (sp::lg);
            explanation.setBounds (area.removeFromTop (38));
            area.removeFromTop (sp::sm);
            auto layoutRow = [&area] (juce::Label& label, juce::ComboBox& box)
            {
                auto line = area.removeFromTop (28);
                area.removeFromTop (theme::space::sm);
                label.setBounds (line.removeFromLeft (70));
                box.setBounds (line);
            };
            layoutRow (rangeLabel, rangeBox);
            layoutRow (returnLabel, returnBox);
            layoutRow (depthLabel, depthBox);
            layoutRow (tailLabel, tailBox);
            details.setBounds (area.removeFromTop (24));

            auto buttons = getLocalBounds().reduced (sp::lg).removeFromBottom (30);
            bounceButton.setBounds (buttons.removeFromRight (130));
            buttons.removeFromRight (sp::sm);
            cancelButton.setBounds (buttons.removeFromRight (90));
        }

    private:
        std::vector<HardwareReturnOption> choices;
        juce::Label explanation, details;
        juce::Label rangeLabel, returnLabel, depthLabel, tailLabel;
        juce::ComboBox rangeBox, returnBox, depthBox, tailBox;
        ActionButton bounceButton { "Bounce...", ActionRole::primary };
        ActionButton cancelButton { "Cancel", ActionRole::quiet };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HardwareBouncePanel)
    };
}
