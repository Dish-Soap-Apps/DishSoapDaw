# Narrow-sidebar and accessibility fixes for the pinned JUCE generic editor.
# These context-checked replacements retain JUCE's parameter/gesture adapters,
# legacy compatibility and virtualised tree. Never overwrite unfamiliar upstream
# code on an upgrade. Covered by [generic-editor] and [mac-accessibility].
set(dishsoap_generic_editor "${juce_SOURCE_DIR}/modules/juce_audio_processors/processors/juce_GenericAudioProcessorEditor.cpp")

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "    using ParameterListener::ParameterListener;\n\n    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParameterComponent)"
    [=[    using ParameterListener::ParameterListener;

    void updateAccessibility()
    {
        for (auto* child : getChildren())
        {
            auto title = getParameter().getName (128);
            if (dynamic_cast<TextEditor*> (child) != nullptr)
            {
                title += " value";
                child->setName (title);
            }
            if (auto* button = dynamic_cast<TextButton*> (child))
                title += ": " + button->getButtonText();
            child->setTitle (title);
        }
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParameterComponent)]=])

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "        for (auto& button : buttons)\n            button.setBounds (area.removeFromLeft (80));"
    "        const auto buttonWidth = jmin (80, area.getWidth() / 2);\n        for (auto& button : buttons)\n            button.setBounds (area.removeFromLeft (buttonWidth));")

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "        slider.setDoubleClickReturnValue (true, param.getDefaultValue());"
    [=[        slider.setDoubleClickReturnValue (true, param.getDefaultValue());
        slider.setWantsKeyboardFocus (true);
        slider.textFromValueFunction = [this] (double value)
        {
            const auto text = getParameter().getText ((float) value, 64);
            const auto unit = getParameter().getLabel();
            return unit.isEmpty() || text.endsWithIgnoreCase (unit) ? text : text + " " + unit;
        };
        slider.valueFromTextFunction = [this] (const String& text)
        {
            const auto unit = getParameter().getLabel();
            const auto value = unit.isNotEmpty() && text.trimEnd().endsWithIgnoreCase (unit)
                ? text.trimEnd().dropLastCharacters (unit.length()).trimEnd() : text;
            return (double) getParameter().getValueForText (value);
        };]=])

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "class SliderParameterComponent final : public ParameterComponent"
    [=[// Inline entry avoids Label's modal editor, which hides its TreeView
// ancestry from native accessibility while typing.
class GenericParameterValueEditor final : public TextEditor
{
public:
    bool keyPressed (const KeyPress& key) override
    {
        if (key == KeyPress::escapeKey)
        {
            if (onEscapeKey) onEscapeKey();
            return false; // let the host's Back/Escape listener handle navigation
        }
        return TextEditor::keyPressed (key);
    }
};

class SliderParameterComponent final : public ParameterComponent]=])

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    [=[        valueLabel.setColour (Label::outlineColourId, slider.findColour (Slider::textBoxOutlineColourId));
        valueLabel.setBorderSize ({ 1, 1, 1, 1 });
        valueLabel.setJustificationType (Justification::centred);]=]
    [=[        valueLabel.setColour (TextEditor::outlineColourId, slider.findColour (Slider::textBoxOutlineColourId));
        valueLabel.setIndents (1, 1);
        valueLabel.setJustification (Justification::centred);
        valueLabel.setSelectAllWhenFocused (true);]=])

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "        slider.onDragEnd     = [this] { sliderStoppedDragging(); };"
    [=[        slider.onDragEnd     = [this] { sliderStoppedDragging(); };
        const auto commitValue = [this]
        {
            if (valueLabel.getText() != displayedValue)
                slider.setValue (slider.getValueFromText (valueLabel.getText()), sendNotificationSync);
            updateTextDisplay (true); // canonicalise even an unchanged or clamped entry
        };
        valueLabel.onReturnKey = commitValue;
        valueLabel.onFocusLost = commitValue;
        valueLabel.onEscapeKey = [this] { updateTextDisplay (true); };]=])

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    [=[    void updateTextDisplay()
    {
        valueLabel.setText (getParameter().getCurrentValueAsText(), dontSendNotification);
    }]=]
    [=[    void updateTextDisplay (bool force = false)
    {
        // Automation must not replace a partially typed value. Commit/escape
        // restores the canonical value explicitly on the message thread.
        if (force || ! valueLabel.hasKeyboardFocus (true))
        {
            displayedValue = getParameter().getCurrentValueAsText();
            valueLabel.setText (displayedValue, false);
        }
    }]=])

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "    Label valueLabel;"
    "    GenericParameterValueEditor valueLabel;\n    String displayedValue;")

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "        valueLabel.setBounds (area.removeFromRight (80));"
    "        valueLabel.setBounds (area.removeFromRight (jlimit (48, 80, roundToInt ((float) area.getWidth() * 0.45f))));")

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "        addAndMakeVisible (*(parameterComp = createParameterComp (editor.processor)));\n\n        setSize (400, 40);"
    [=[        addAndMakeVisible (*(parameterComp = createParameterComp (editor.processor)));
        parameterComp->updateAccessibility();
        // The named controls already expose their parameter and units. Avoid
        // separate unlabelled/static stops in screen-reader traversal.
        parameterName.setAccessible (false);
        parameterLabel.setAccessible (false);

        setSize (400, 64);]=])

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    [=[        parameterName.setBounds (area.removeFromLeft (100));
        parameterLabel.setBounds (area.removeFromRight (50));
        parameterComp->setBounds (area);]=]
    [=[        if (area.getWidth() < 360)
        {
            area.reduce (4, 0);
            auto heading = area.removeFromTop (22);
            parameterLabel.setBounds (heading.removeFromRight (jmin (60, heading.getWidth() / 3)));
            parameterName.setJustificationType (Justification::centredLeft);
            parameterName.setBounds (heading);
            parameterComp->setBounds (area);
        }
        else
        {
            area = area.withSizeKeepingCentre (area.getWidth(), 40);
            parameterName.setJustificationType (Justification::centredRight);
            parameterName.setBounds (area.removeFromLeft (100));
            parameterLabel.setBounds (area.removeFromRight (50));
            parameterComp->setBounds (area);
        }]=])

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "        if (auto* p = parameterComp.get())\n            p->handleNewParameterValue();"
    "        if (auto* p = parameterComp.get())\n        {\n            p->handleNewParameterValue();\n            p->updateAccessibility();\n        }")

dishsoap_patch_juce_literal("${dishsoap_generic_editor}"
    "    int getItemHeight() const override { return 40; }"
    "    int getItemHeight() const override { return 64; } // label above control in a narrow sidebar")

unset(dishsoap_generic_editor)
