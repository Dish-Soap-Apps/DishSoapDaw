#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "GenericEditorTestSupport.h"
#include "ui/AutomatableParameterEditor.h"
#include "HitTargetTestSupport.h"

using namespace generic_editor_test;

namespace
{
    class ManyParameterProcessor final : public juce::AudioProcessor
    {
    public:
        ManyParameterProcessor()
        {
            for (int index = 0; index < 40; ++index)
                addParameter (new juce::AudioParameterFloat (
                    { "many_" + juce::String (index), 1 },
                    "Parameter " + juce::String (index + 1),
                    { 0.0f, 1.0f }, 0.5f));
            addParameter (new juce::AudioParameterFloat (
                { "fixed", 1 }, "Read only", { 0.0f, 1.0f }, 0.5f,
                juce::AudioParameterFloatAttributes().withAutomatable (false)));
        }

        const juce::String getName() const override { return "Many parameter regression"; }
        void prepareToPlay (double, int) override {}
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
        double getTailLengthSeconds() const override { return 0.0; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        bool hasEditor() const override { return false; }
        juce::AudioProcessorEditor* createEditor() override { return nullptr; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override {}
        void setStateInformation (const void*, int) override {}
    };

    juce::MouseEvent popupEvent (juce::Component& component)
    {
        const auto point = juce::Point<float> (2.0f, 2.0f);
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), point,
                 juce::ModifierKeys::rightButtonModifier,
                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                 &component, &component, now, point, now, 1, false };
    }
}

TEST_CASE ("Generic parameter rows retain controls at narrow sidebar widths",
           "[generic-editor]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Processor processor;
    juce::GenericAudioProcessorEditor editor (processor);
    auto* tree = find<juce::TreeView> (editor);
    REQUIRE (tree != nullptr);
    auto* root = tree->getRootItem();
    REQUIRE (root != nullptr);
    REQUIRE (root->getNumSubItems() == 4);

    // Exercise JUCE's actual row factories without requiring a desktop peer or
    // pumping a GUI loop in ordinary CTest. Native tests cover the whole tree.
    for (int parameterIndex = 0; parameterIndex < 4; ++parameterIndex)
    {
        auto* item = root->getSubItem (parameterIndex);
        auto row = item->createItemComponent();
        REQUIRE (row != nullptr);
        for (int width : { 126, 166, 246, 406, 126 }) // sidebar minus tree/scroll gutters
        {
            CAPTURE (parameterIndex, width);
            row->setSize (width, item->getItemHeight());
            const auto name = processor.getParameters()[parameterIndex]->getName (128);
            juce::Component* control = nullptr;
            if (parameterIndex == 0) control = find<juce::Slider> (*row);
            if (parameterIndex == 1) control = find<juce::ToggleButton> (*row);
            if (parameterIndex == 2) control = find<juce::ComboBox> (*row);
            if (parameterIndex == 3) control = find<juce::TextButton> (*row);
            REQUIRE (control != nullptr);
            CHECK (control->getWidth() >= 40);
            CHECK (control->getHeight() >= 20);
            CHECK (row->getLocalBounds().contains (row->getLocalArea (control, control->getLocalBounds())));
            CHECK (control->getTitle().contains (name));
            CHECK (control->getWantsKeyboardFocus());
            CHECK (control->isAccessible()); // actual native handlers require a peer
            if (parameterIndex == 3)
            {
                auto* steep = find<juce::TextButton> (*row, "Filter slope: Steep");
                REQUIRE (steep != nullptr);
                CHECK (row->getLocalBounds().contains (row->getLocalArea (steep, steep->getLocalBounds())));
            }
        }
    }
}

TEST_CASE ("Generic slider exposes parameter units and preserves edit gestures",
           "[generic-editor]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Processor processor;
    juce::GenericAudioProcessorEditor editor (processor);
    auto* tree = find<juce::TreeView> (editor);
    REQUIRE (tree != nullptr);
    auto row = tree->getRootItem()->getSubItem (0)->createItemComponent();
    row->setSize (180, 64);
    auto* slider = find<juce::Slider> (*row);
    REQUIRE (slider != nullptr);
    auto text = [&] { return slider->getTextFromValue (slider->getValue()); };
    CHECK (text() == "1000.0 Hz");
    auto& parameter = *processor.getParameters()[0];
    GestureProbe gestures (parameter);
    slider->setValue (slider->getValueFromText ("2500 Hz"), juce::sendNotificationSync);
    CHECK (parameter.getValue() == Catch::Approx (parameter.getValueForText ("2500")));
    CHECK (text() == "2500.0 Hz");
    CHECK (gestures.begins == 1);
    CHECK (gestures.ends == 1);
    CHECK (gestures.changes == 1);

    auto* entry = find<juce::TextEditor> (*row, "Filter frequency value");
    REQUIRE (entry != nullptr);
    CHECK_FALSE (entry->isReadOnly());
    CHECK (entry->getName() == "Filter frequency value");
    entry->setText ("3200", false);
    entry->onReturnKey();
    CHECK (parameter.getValue() == Catch::Approx (parameter.getValueForText ("3200")));
    CHECK (text() == "3200.0 Hz");
    CHECK (gestures.begins == 2);
    CHECK (gestures.ends == 2);
    CHECK (gestures.changes == 2);
    CHECK (slider->keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (parameter.getValue() > parameter.getValueForText ("3200"));
    CHECK (gestures.begins == gestures.ends);
    const auto beforeCancel = parameter.getValue();
    entry->setText ("5100", false);
    CHECK_FALSE (entry->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (parameter.getValue() == Catch::Approx (beforeCancel));
    CHECK (entry->getText() == parameter.getCurrentValueAsText());
}

TEST_CASE ("Sidebar parameter rows automate the exact slider toggle or choice",
           "[automatable-parameter-editor]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Processor processor;
    std::vector<int> automated;
    dishsoap::AutomatableParameterEditor editor (
        processor, [&] (int index) { automated.push_back (index); });
    REQUIRE (editor.getNumRows() == 4);

    const auto valuesBefore = [&]
    {
        std::vector<float> values;
        for (auto* parameter : processor.getParameters())
            values.push_back (parameter->getValue());
        return values;
    }();

    for (int index = 0; index < editor.getNumRows(); ++index)
    {
        std::unique_ptr<juce::Component> row (
            editor.refreshComponentForRow (index, false, nullptr));
        REQUIRE (row != nullptr);
        // As wide as the narrowest side panel leaves it, at the list's row height.
        row->setSize (220, dishsoap::AutomatableParameterEditor::rowHeight);
        {
            std::vector<hit_target_test::SmallTarget> small;
            hit_target_test::collectSmallTargets (*row, small);
            INFO (hit_target_test::summarise (small));
            CHECK (small.empty());
        }
        const auto name = processor.getParameters()[index]->getName (128);
        auto* button = find<juce::TextButton> (*row, "Automate " + name);
        REQUIRE (button != nullptr);
        CHECK (button->isEnabled());
        CHECK (button->getWantsKeyboardFocus());
        CHECK (button->isAccessible());
        button->onClick();
        REQUIRE_FALSE (automated.empty());
        CHECK (automated.back() == index);

        juce::Component* control = nullptr;
        if (index == 0) control = find<juce::Slider> (*row, name);
        if (index == 1 || index == 3) control = find<juce::ToggleButton> (*row, name);
        if (index == 2) control = find<juce::ComboBox> (*row, name);
        REQUIRE (control != nullptr);
        CHECK (control->getWantsKeyboardFocus());
        CHECK (control->isAccessible());
        auto* tooltip = dynamic_cast<juce::SettableTooltipClient*> (control);
        REQUIRE (tooltip != nullptr);
        CHECK (tooltip->getTooltip().containsIgnoreCase ("right-click"));
        const auto beforeContextClick = automated.size();
        control->mouseDown (popupEvent (*control));
        REQUIRE (automated.size() == beforeContextClick + 1);
        CHECK (automated.back() == index);
    }

    REQUIRE ((int) valuesBefore.size() == processor.getParameters().size());
    for (size_t index = 0; index < valuesBefore.size(); ++index)
        CHECK (processor.getParameters()[(int) index]->getValue()
               == Catch::Approx (valuesBefore[index]));
}

TEST_CASE ("Sidebar automation has no 32-parameter cap and disables fixed parameters",
           "[automatable-parameter-editor]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    ManyParameterProcessor processor;
    int automated = -1;
    dishsoap::AutomatableParameterEditor editor (
        processor, [&] (int index) { automated = index; });
    REQUIRE (editor.getNumRows() == 41);

    std::unique_ptr<juce::Component> lateRow (
        editor.refreshComponentForRow (39, false, nullptr));
    REQUIRE (lateRow != nullptr);
    lateRow->setSize (220, 68);
    auto* lateControl = find<juce::Slider> (*lateRow, "Parameter 40");
    REQUIRE (lateControl != nullptr);
    lateControl->mouseDown (popupEvent (*lateControl));
    CHECK (automated == 39);

    automated = -1;
    std::unique_ptr<juce::Component> fixedRow (
        editor.refreshComponentForRow (40, false, nullptr));
    REQUIRE (fixedRow != nullptr);
    fixedRow->setSize (220, 68);
    auto* fixedButton = find<juce::TextButton> (*fixedRow, "Automate Read only");
    auto* fixedControl = find<juce::Slider> (*fixedRow, "Read only");
    REQUIRE (fixedButton != nullptr);
    REQUIRE (fixedControl != nullptr);
    CHECK_FALSE (fixedButton->isEnabled());
    auto* fixedTooltip = dynamic_cast<juce::SettableTooltipClient*> (fixedControl);
    REQUIRE (fixedTooltip != nullptr);
    CHECK (fixedTooltip->getTooltip().containsIgnoreCase ("cannot be automated"));
    fixedControl->mouseDown (popupEvent (*fixedControl));
    CHECK (automated == -1);
}

TEST_CASE ("Sidebar parameter controls preserve complete host gestures",
           "[automatable-parameter-editor]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    Processor processor;
    dishsoap::AutomatableParameterEditor editor (processor, {});

    std::unique_ptr<juce::Component> sliderRow (
        editor.refreshComponentForRow (0, false, nullptr));
    REQUIRE (sliderRow != nullptr);
    auto* slider = find<juce::Slider> (*sliderRow, "Filter frequency");
    REQUIRE (slider != nullptr);
    GestureProbe sliderGestures (*processor.getParameters()[0]);
    slider->setValue (slider->getValueFromText ("2500 Hz"), juce::sendNotificationSync);
    CHECK (processor.getParameters()[0]->getValue()
           == Catch::Approx (processor.getParameters()[0]->getValueForText ("2500")));
    CHECK (sliderGestures.begins == 1);
    CHECK (sliderGestures.ends == 1);

    std::unique_ptr<juce::Component> toggleRow (
        editor.refreshComponentForRow (1, false, nullptr));
    REQUIRE (toggleRow != nullptr);
    auto* toggle = find<juce::ToggleButton> (*toggleRow, "Filter enabled");
    REQUIRE (toggle != nullptr);
    GestureProbe toggleGestures (*processor.getParameters()[1]);
    toggle->setToggleState (true, juce::sendNotificationSync);
    CHECK (processor.getParameters()[1]->getValue() == Catch::Approx (1.0f));
    CHECK (toggleGestures.begins == 1);
    CHECK (toggleGestures.ends == 1);

    std::unique_ptr<juce::Component> choiceRow (
        editor.refreshComponentForRow (2, false, nullptr));
    REQUIRE (choiceRow != nullptr);
    auto* choice = find<juce::ComboBox> (*choiceRow, "Filter mode");
    REQUIRE (choice != nullptr);
    GestureProbe choiceGestures (*processor.getParameters()[2]);
    choice->setSelectedItemIndex (2, juce::sendNotificationSync);
    CHECK (processor.getParameters()[2]->getCurrentValueAsText() == "High");
    CHECK (choiceGestures.begins == 1);
    CHECK (choiceGestures.ends == 1);
}

TEST_CASE ("Float parameters without a step show readable values", "[generic-editor]")
{
    // A continuous range has no step to take decimals from; JUCE showed seven
    // ("0.0000000", and 80 Hz stored as "79.9999847").
    juce::AudioParameterFloat cutoff (juce::ParameterID { "cutoff", 1 }, "Cutoff",
                                      juce::NormalisableRange<float> (20.0f, 20000.0f, 0.0f, 0.25f), 80.0f);
    // (getText is private in AudioParameterFloat; hosts call it through the base.)
    const auto text = [] (const juce::AudioProcessorParameter& p, float normalised)
    { return p.getText (normalised, 0); };
    CHECK (text (cutoff, cutoff.convertTo0to1 (79.9999847f)) == "80.00");
    CHECK (text (cutoff, cutoff.convertTo0to1 (150.0f)) == "150.0");
    CHECK (text (cutoff, cutoff.convertTo0to1 (2199.7f)) == "2200");

    juce::AudioParameterFloat amount (juce::ParameterID { "amount", 1 }, "Amount",
                                      juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f);
    CHECK (text (amount, 0.0f) == "0.000");
    CHECK (text (amount, 0.4f) == "0.400");

    // A range with a step keeps the decimals the step implies.
    juce::AudioParameterFloat gain (juce::ParameterID { "gain", 1 }, "Gain",
                                    juce::NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f);
    CHECK (text (gain, gain.convertTo0to1 (1.5f)) == "1.5");
}
