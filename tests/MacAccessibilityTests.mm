#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_gui_basics/juce_gui_basics.h>
#include "GenericEditorTestSupport.h"
#include "ui/AutomatableParameterEditor.h"
#import <AppKit/AppKit.h>

// Opt-in: requires a logged-in macOS desktop, not part of headless ctest.
TEST_CASE ("Native accessibility uses interface-scaled window coordinates",
           "[.][mac-accessibility]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto& desktop = juce::Desktop::getInstance();
    struct RestoreScale
    {
        juce::Desktop& desktop;
        float previous;
        ~RestoreScale() { desktop.setGlobalScaleFactor (previous); }
    } restore { desktop, desktop.getGlobalScaleFactor() };

    for (const float scale : { 1.0f, 0.8f, 1.25f, 1.5f })
    {
        CAPTURE (scale);
        desktop.setGlobalScaleFactor (scale);
        juce::Component root;
        root.setName ("Dish Soap accessibility regression");
        root.setFocusContainerType (juce::Component::FocusContainerType::keyboardFocusContainer);
        root.setBounds (80, 80, 800, 500);
        root.addToDesktop (0);
        root.setVisible (true);
        root.setAlwaysOnTop (true);
        [NSApp activateIgnoringOtherApps: YES];
        root.toFront (true);

        juce::TextButton button ("Visible bottom-right control"), offscreen ("Clipped control");
        juce::TextEditor text;
        root.addAndMakeVisible (button);
        root.addAndMakeVisible (offscreen);
        root.addAndMakeVisible (text);
        button.setBounds (700, 440, 80, 32);
        offscreen.setBounds (850, 440, 80, 32);
        text.setBounds (80, 180, 220, 40);
        text.setText ("Scale-safe editor");
        [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: 0.05]];
        auto* handler = button.getAccessibilityHandler();
        REQUIRE (handler != nullptr);
        CHECK (handler->isVisibleWithinParent());
        CHECK_FALSE (offscreen.getAccessibilityHandler()->isVisibleWithinParent());

        const auto children = root.getAccessibilityHandler()->getChildren();
        CHECK (std::find (children.begin(), children.end(), handler) != children.end());

        // Compare with Cocoa's actual window conversion, independently of
        // JUCE's accessibility coordinate conversion.
        NSView* view = static_cast<NSView*> (root.getPeer()->getNativeHandle());
        const auto local = NSMakeRect (700 * scale, 440 * scale, 80 * scale, 32 * scale);
        const auto expected = [[view window] convertRectToScreen: [view convertRect: local toView: nil]];
        id native = reinterpret_cast<id> (handler->getNativeImplementation());
        const auto frame = [native accessibilityFrame];
        CHECK (frame.origin.x == Catch::Approx (expected.origin.x).margin (1.0));
        CHECK (frame.origin.y == Catch::Approx (expected.origin.y).margin (1.0));
        CHECK (frame.size.width == Catch::Approx (expected.size.width).margin (1.0));
        CHECK (frame.size.height == Catch::Approx (expected.size.height).margin (1.0));

        id rootNative = reinterpret_cast<id> (root.getAccessibilityHandler()->getNativeImplementation());
        REQUIRE (desktop.findComponentAt (button.localPointToGlobal (button.getLocalBounds().getCentre())) == &button);
        CHECK ([rootNative accessibilityHitTest: NSMakePoint (NSMidX (expected), NSMidY (expected))] == native);

        // Text selections/caret hit-testing use the same screen boundary.
        auto* textHandler = text.getAccessibilityHandler();
        auto* textInterface = textHandler->getTextInterface();
        REQUIRE (textInterface != nullptr);
        const auto character = root.getLocalArea (nullptr, textInterface->getTextBounds ({ 0, 1 }).getBounds()).toFloat();
        const auto characterLocal = NSMakeRect (character.getX() * scale, character.getY() * scale,
                                               character.getWidth() * scale, character.getHeight() * scale);
        const auto expectedCharacter = [[view window] convertRectToScreen: [view convertRect: characterLocal toView: nil]];
        id nativeText = reinterpret_cast<id> (textHandler->getNativeImplementation());
        const auto characterFrame = [nativeText accessibilityFrameForRange: NSMakeRange (0, 1)];
        CHECK (characterFrame.origin.x == Catch::Approx (expectedCharacter.origin.x).margin (1.0));
        CHECK (characterFrame.origin.y == Catch::Approx (expectedCharacter.origin.y).margin (1.0));
        CHECK (characterFrame.size.width == Catch::Approx (expectedCharacter.size.width).margin (1.0));
        CHECK (characterFrame.size.height == Catch::Approx (expectedCharacter.size.height).margin (1.0));
        const auto characterRange = [nativeText accessibilityRangeForPosition:
            NSMakePoint (NSMinX (expectedCharacter) + 1, NSMidY (expectedCharacter))];
        CHECK (characterRange.location == 0);
        CHECK (characterRange.length == 1);
    }
}

TEST_CASE ("Native generic editor controls stay named visible and operable in the sidebar",
           "[.][mac-accessibility]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto& desktop = juce::Desktop::getInstance();
    struct RestoreScale
    {
        juce::Desktop& desktop;
        float previous;
        ~RestoreScale() { desktop.setGlobalScaleFactor (previous); }
    } restore { desktop, desktop.getGlobalScaleFactor() };

    for (const float scale : { 0.8f, 1.0f, 1.25f, 1.5f })
    {
        CAPTURE (scale);
        desktop.setGlobalScaleFactor (scale);
        generic_editor_test::Processor processor;
        juce::GenericAudioProcessorEditor editor (processor);
        juce::Component root;
        root.setBounds (80, 80, 520, 440);
        root.addAndMakeVisible (editor);
        root.addToDesktop (0);
        root.setVisible (true);
        root.setAlwaysOnTop (true);
        [NSApp activateIgnoringOtherApps: YES];
        root.toFront (true);
        for (const int width : { 160, 200, 320, 440, 160 })
        {
            CAPTURE (width);
            editor.setBounds (10, 10, width, 400);
            [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: 0.06]];
            for (const auto& title : { "Filter frequency", "Filter enabled", "Filter mode",
                                       "Filter slope: Gentle", "Filter slope: Steep" })
            {
                CAPTURE (title);
                auto* control = generic_editor_test::find<juce::Component> (editor, title);
                REQUIRE (control != nullptr);
                CHECK (control->getWidth() >= 40);
                CHECK (control->getHeight() >= 20);
                CHECK (control->getWantsKeyboardFocus());
                CHECK (editor.getLocalBounds().contains (editor.getLocalArea (control, control->getLocalBounds())));
                auto* handler = control->getAccessibilityHandler();
                REQUIRE (handler != nullptr);
                CHECK (handler->getTitle() == title);
                CHECK (handler->isVisibleWithinParent());
                NSView* view = static_cast<NSView*> (root.getPeer()->getNativeHandle());
                const auto bounds = root.getLocalArea (control, control->getLocalBounds()).toFloat();
                const auto local = NSMakeRect (bounds.getX() * scale, bounds.getY() * scale,
                                               bounds.getWidth() * scale, bounds.getHeight() * scale);
                const auto expected = [[view window] convertRectToScreen: [view convertRect: local toView: nil]];
                id native = reinterpret_cast<id> (handler->getNativeImplementation());
                const auto frame = [native accessibilityFrame];
                CHECK (frame.origin.x == Catch::Approx (expected.origin.x).margin (1.0));
                CHECK (frame.origin.y == Catch::Approx (expected.origin.y).margin (1.0));
                CHECK (frame.size.width == Catch::Approx (expected.size.width).margin (1.0));
                CHECK (frame.size.height == Catch::Approx (expected.size.height).margin (1.0));
            }
            auto* slider = generic_editor_test::find<juce::Slider> (editor, "Filter frequency");
            REQUIRE (slider != nullptr);
            auto* value = slider->getAccessibilityHandler()->getValueInterface();
            REQUIRE (value != nullptr);
            generic_editor_test::GestureProbe gestures (*processor.getParameters()[0]);
            value->setValueAsString (width == 160 ? "2500 Hz" : "3200 Hz");
            CHECK (value->getCurrentValueAsString() == (width == 160 ? "2500.0 Hz" : "3200.0 Hz"));
            CHECK (gestures.begins == gestures.ends);
            CHECK (processor.getParameters()[0]->getValue()
                   == Catch::Approx (processor.getParameters()[0]->getValueForText (width == 160 ? "2500" : "3200")));

            auto* entry = generic_editor_test::find<juce::TextEditor> (editor, "Filter frequency value");
            REQUIRE (entry != nullptr);
            REQUIRE (entry->getAccessibilityHandler() != nullptr);
            CHECK (entry->getAccessibilityHandler()->getTitle() == "Filter frequency value");
            CHECK (generic_editor_test::isReachable (*root.getAccessibilityHandler(), entry->getAccessibilityHandler()));
            entry->grabKeyboardFocus();
            CHECK (entry->hasKeyboardFocus (true));
            CHECK (juce::Component::getCurrentlyModalComponent() == nullptr);
            entry->setText ("4100", false);
            CHECK (generic_editor_test::isReachable (*root.getAccessibilityHandler(), entry->getAccessibilityHandler()));
            entry->onReturnKey();
            CHECK (value->getCurrentValueAsString() == "4100.0 Hz");
            CHECK (gestures.begins == gestures.ends);
            entry->setText ("5500", false);
            CHECK_FALSE (entry->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            CHECK (entry->getText() == "4100.0");
            CHECK (value->getCurrentValueAsString() == "4100.0 Hz");
            processor.getParameters()[0]->setValueNotifyingHost (
                processor.getParameters()[0]->getValueForText ("6100"));
            [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: 0.3]];
            CHECK (entry->getText() == "4100.0"); // focused text is not overwritten by automation
            entry->onFocusLost(); // untouched entry must not overwrite that automation
            CHECK (processor.getParameters()[0]->getValue()
                   == Catch::Approx (processor.getParameters()[0]->getValueForText ("6100")));
            CHECK (entry->getText() == "6100.0");
        }
    }
}

TEST_CASE ("Native automatable parameter rows expose exact controls and lane actions",
           "[.][mac-accessibility]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto& desktop = juce::Desktop::getInstance();
    struct RestoreScale
    {
        juce::Desktop& desktop;
        float previous;
        ~RestoreScale() { desktop.setGlobalScaleFactor (previous); }
    } restore { desktop, desktop.getGlobalScaleFactor() };

    for (const float scale : { 0.8f, 1.0f, 1.25f, 1.5f })
    {
        CAPTURE (scale);
        desktop.setGlobalScaleFactor (scale);
        generic_editor_test::Processor processor;
        std::vector<int> automated;
        dishsoap::AutomatableParameterEditor editor (
            processor, [&] (int index) { automated.push_back (index); });
        juce::Component root;
        root.setName ("Dish Soap automation accessibility regression");
        root.setFocusContainerType (juce::Component::FocusContainerType::keyboardFocusContainer);
        root.setBounds (80, 80, 520, 440);
        root.addAndMakeVisible (editor);
        root.addToDesktop (0);
        root.setVisible (true);
        root.setAlwaysOnTop (true);
        [NSApp activateIgnoringOtherApps: YES];
        root.toFront (true);

        const auto originalValues = [&]
        {
            std::vector<float> result;
            for (auto* parameter : processor.getParameters())
                result.push_back (parameter->getValue());
            return result;
        }();

        for (const int width : { 180, 260, 420 })
        {
            CAPTURE (width);
            editor.setBounds (10, 10, width, 400);
            [[NSRunLoop currentRunLoop] runUntilDate:
                [NSDate dateWithTimeIntervalSinceNow: 0.06]];

            for (const auto& title : { "Filter frequency", "Filter enabled",
                                       "Filter mode", "Filter slope" })
            {
                CAPTURE (title);
                auto* control = generic_editor_test::find<juce::Component> (editor, title);
                REQUIRE (control != nullptr);
                CHECK (control->getWantsKeyboardFocus());
                auto* handler = control->getAccessibilityHandler();
                REQUIRE (handler != nullptr);
                CHECK (handler->getTitle() == title);
                CHECK (handler->isVisibleWithinParent());
                CHECK (generic_editor_test::isReachable (
                    *root.getAccessibilityHandler(), handler));

                auto* automate = generic_editor_test::find<juce::TextButton> (
                    editor, "Automate " + juce::String (title));
                REQUIRE (automate != nullptr);
                CHECK (automate->getWantsKeyboardFocus());
                CHECK (automate->getAccessibilityHandler()->isVisibleWithinParent());
            }

            auto* slider = generic_editor_test::find<juce::Slider> (
                editor, "Filter frequency");
            auto* automate = generic_editor_test::find<juce::TextButton> (
                editor, "Automate Filter frequency");
            REQUIRE (slider != nullptr);
            REQUIRE (automate != nullptr);

            const auto beforeButton = automated.size();
            automate->onClick();
            REQUIRE (automated.size() == beforeButton + 1);
            CHECK (automated.back() == 0);

            const auto point = juce::Point<float> (2.0f, 2.0f);
            const auto now = juce::Time::getCurrentTime();
            juce::MouseEvent event (
                juce::Desktop::getInstance().getMainMouseSource(), point,
                juce::ModifierKeys::rightButtonModifier,
                0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                slider, slider, now, point, now, 1, false);
            const auto beforeContext = automated.size();
            slider->mouseDown (event);
            REQUIRE (automated.size() == beforeContext + 1);
            CHECK (automated.back() == 0);

            for (size_t index = 0; index < originalValues.size(); ++index)
                CHECK (processor.getParameters()[(int) index]->getValue()
                       == Catch::Approx (originalValues[index]));
        }
    }
}
