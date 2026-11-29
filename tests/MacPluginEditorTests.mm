#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "ui/PluginWindow.h"
#include <juce_gui_extra/juce_gui_extra.h>
#import <AppKit/AppKit.h>

namespace
{
    NSView* findHostedView (juce::Component& component)
    {
        if (auto* native = dynamic_cast<juce::NSViewComponent*> (&component))
            return static_cast<NSView*> (native->getView());
        for (auto* child : component.getChildren())
            if (auto* view = findHostedView (*child))
                return view;
        return nil;
    }

    void serviceNativeEvents()
    {
        [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: 0.08]];
    }

    std::vector<float> parameterSnapshot (juce::AudioPluginInstance& instance)
    {
        std::vector<float> values;
        for (auto* parameter : instance.getParameters())
            values.push_back (parameter->getValue());
        return values;
    }

    void checkParameterSnapshot (juce::AudioPluginInstance& instance, const std::vector<float>& values)
    {
        REQUIRE (instance.getParameters().size() == (int) values.size());
        for (int index = 0; index < instance.getParameters().size(); ++index)
        {
            CAPTURE (index);
            CHECK (instance.getParameters()[index]->getValue() == Catch::Approx (values[(size_t) index]));
        }
    }

    void checkEditorLifecycle (juce::AudioPluginInstance& instance)
    {
        auto& desktop = juce::Desktop::getInstance();
        struct RestoreScale
        {
            juce::Desktop& desktop;
            float previous;
            ~RestoreScale() { desktop.setGlobalScaleFactor (previous); }
        } restore { desktop, desktop.getGlobalScaleFactor() };

        const auto initialParameters = parameterSnapshot (instance);
        // All edits and processor state belong to this disposable test instance.
        for (const float scale : { 1.0f, 0.8f, 1.25f, 1.5f })
        {
            CAPTURE (scale);
            juce::AudioProcessorParameter* editedParameter = nullptr;
            float previousValue = 0.0f;
            desktop.setGlobalScaleFactor (scale);
            juce::Component host;
            host.setBounds (80, 80, 900, 600);
            host.addToDesktop (0);
            host.setVisible (true);
            {
                dishsoap::PluginWindow window (instance, [] {});
                window.onRedock = [&]
                {
                    host.addAndMakeVisible (window);
                    window.constrainToArea (host.getLocalBounds());
                    window.setTopLeftPosition (40, 40);
                };
                window.setTopLeftPosition (140, 140);
                window.toggleDetach();
                serviceNativeEvents();
                REQUIRE (instance.getActiveEditor() != nullptr);
                const auto expectedSize = instance.getActiveEditor()->getLocalBounds();
                REQUIRE_FALSE (expectedSize.isEmpty());
                checkParameterSnapshot (instance, initialParameters);

                // A changed automatable value must survive UI recreation too,
                // not just the factory state used by the AUDelay regression.
                for (auto* parameter : instance.getParameters())
                    if (parameter->isAutomatable() && ! parameter->isMetaParameter())
                    {
                        editedParameter = parameter;
                        previousValue = parameter->getValue();
                        parameter->beginChangeGesture();
                        parameter->setValueNotifyingHost (parameter->getValue() < 0.5f ? 0.75f : 0.25f);
                        parameter->endChangeGesture();
                        break;
                    }
                serviceNativeEvents();
                const auto editedParameters = parameterSnapshot (instance);
                CHECK (editedParameters != initialParameters);
                for (int transition = 0; transition < 5; ++transition)
                {
                    CAPTURE (transition);
                    serviceNativeEvents();
                    auto* editor = instance.getActiveEditor();
                    REQUIRE (editor != nullptr);
                    CHECK (editor->getLocalBounds() == expectedSize);
                    CHECK (window.isOnDesktop() == (transition % 2 == 0));
                    REQUIRE (window.getPeer() != nullptr);
                    NSView* nativeView = findHostedView (*editor);
                    REQUIRE (nativeView != nil);
                    REQUIRE ([nativeView window] != nil);
                    NSBitmapImageRep* bitmap = [nativeView bitmapImageRepForCachingDisplayInRect: [nativeView bounds]];
                    REQUIRE (bitmap != nil);
                    [nativeView cacheDisplayInRect: [nativeView bounds] toBitmapImageRep: bitmap];
                    const auto captureDirectory = juce::SystemStats::getEnvironmentVariable (
                        "DISHSOAP_NATIVE_EDITOR_CAPTURE_DIR", {});
                    if (transition == 0 && captureDirectory.isNotEmpty())
                    {
                        juce::File directory (captureDirectory);
                        REQUIRE (directory.createDirectory().wasOk());
                        const auto file = directory.getChildFile (juce::File::createLegalFileName (
                            instance.getPluginDescription().name + "-" + juce::String (juce::roundToInt (scale * 100.0f)) + ".png"));
                        auto* data = [bitmap representationUsingType: NSBitmapImageFileTypePNG properties: @{}];
                        REQUIRE (data != nil);
                        REQUIRE (file.replaceWithData ([data bytes], [data length]));
                    }
                    checkParameterSnapshot (instance, editedParameters);
                    if (transition < 4)
                        window.toggleDetach();
                }
                // Changing host zoom while an editor remains open must not
                // reintroduce native/logical resize feedback or lose edits.
                for (const float liveScale : { 1.5f, 0.8f, scale })
                {
                    CAPTURE (liveScale);
                    desktop.setGlobalScaleFactor (liveScale);
                    serviceNativeEvents();
                    auto* editor = instance.getActiveEditor();
                    REQUIRE (editor != nullptr);
                    CHECK (editor->getLocalBounds() == expectedSize);
                    NSView* nativeView = findHostedView (*editor);
                    REQUIRE (nativeView != nil);
                    const auto frame = [nativeView frame];
                    CHECK (frame.size.width == Catch::Approx (editor->getWidth() * (double) liveScale).margin (1.0));
                    CHECK (frame.size.height == Catch::Approx (editor->getHeight() * (double) liveScale).margin (1.0));
                    checkParameterSnapshot (instance, editedParameters);
                }
            }
            CHECK (instance.getActiveEditor() == nullptr);
            REQUIRE (editedParameter != nullptr);
            editedParameter->setValueNotifyingHost (previousValue);
            serviceNativeEvents();
        }
    }

    NSView* findDelayView (NSView* view)
    {
        if ([NSStringFromClass ([view class]) isEqualToString: @"AUDelayCustomView"])
            return view;
        for (NSView* child in [view subviews])
            if (auto* match = findDelayView (child))
                return match;
        return nil;
    }
}

// A real Apple AU regression, opt-in because it creates visible native peers.
// Run with CFFIXED_USER_HOME pointing at a disposable profile (the CMake target
// does this). No audio device is opened and no sound is produced.
TEST_CASE ("AUDelay native editor survives initial pop-out and repeated docking",
           "[.][mac-plugin-editor]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto& desktop = juce::Desktop::getInstance();
    struct RestoreScale
    {
        juce::Desktop& desktop;
        float previous;
        ~RestoreScale() { desktop.setGlobalScaleFactor (previous); }
    } restore { desktop, desktop.getGlobalScaleFactor() };
    juce::AudioUnitPluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    format.findAllTypesForFile (descriptions, "AudioUnit:Effects/aufx,dely,appl");
    REQUIRE (descriptions.size() == 1);
    juce::String error;
    auto instance = format.createInstanceFromDescription (*descriptions[0], 48000, 512, error);
    INFO (error.toStdString());
    REQUIRE (instance != nullptr);
    instance->setPlayConfigDetails (2, 2, 48000, 512);
    instance->prepareToPlay (48000, 512);
    std::vector<float> parameterValues;
    for (auto* parameter : instance->getParameters())
        parameterValues.push_back (parameter->getValue());

    for (const float scale : { 1.0f, 0.8f, 1.25f, 1.5f })
    {
        CAPTURE (scale);
        desktop.setGlobalScaleFactor (scale);
        juce::Component host;
        host.setBounds (80, 80, 900, 600);
        host.addToDesktop (0);
        host.setVisible (true);
        {
            dishsoap::PluginWindow window (*instance, [] {});
            REQUIRE (instance->getActiveEditor() != nullptr);
            const auto naturalSize = instance->getActiveEditor()->getLocalBounds();
            window.onRedock = [&]
            {
                host.addAndMakeVisible (window);
                window.constrainToArea (host.getLocalBounds());
                window.setTopLeftPosition (60, 60);
            };
            window.setTopLeftPosition (140, 140);
            // Start directly on the desktop, without a transient in-app parent.
            window.toggleDetach();
            for (int transition = 0; transition < 5; ++transition)
            {
                CAPTURE (transition);
                // Service AU frame notifications; a raw native/logical conversion
                // error otherwise grows the editor again on each async update.
                [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: 0.08]];
                REQUIRE (instance->getActiveEditor() != nullptr);
                CHECK (instance->getActiveEditor()->getWidth() == naturalSize.getWidth());
                CHECK (instance->getActiveEditor()->getHeight() == naturalSize.getHeight());
                CHECK (window.isOnDesktop() == (transition % 2 == 0));
                NSView* peerView = static_cast<NSView*> (window.getPeer()->getNativeHandle());
                NSView* nativeView = findDelayView (peerView);
                REQUIRE (nativeView != nil);
                // Synchronous drawing reproduces AUDelayCustomView.mm:176 if the
                // host reuses a view after removeFromSuperview. Fresh views pass.
                NSBitmapImageRep* bitmap = [nativeView bitmapImageRepForCachingDisplayInRect: [nativeView bounds]];
                REQUIRE (bitmap != nil);
                [nativeView cacheDisplayInRect: [nativeView bounds] toBitmapImageRep: bitmap];
                for (int index = 0; index < instance->getParameters().size(); ++index)
                    CHECK (instance->getParameters()[index]->getValue()
                           == Catch::Approx (parameterValues[(size_t) index]));
                if (transition < 4)
                    window.toggleDetach();
            }
        }
        CHECK (instance->getActiveEditor() == nullptr);
    }
    instance->releaseResources();
}

TEST_CASE ("Apple AU editor matrix preserves edited values across scaled peer changes",
           "[.][mac-plugin-editor][mac-au-editor-matrix]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::AudioUnitPluginFormat format;
    for (const auto* identifier : { "AudioUnit:Effects/aufx,lpas,appl",
                                   "AudioUnit:Effects/aufx,hpas,appl",
                                   "AudioUnit:Effects/aufx,pmeq,appl",
                                   "AudioUnit:Effects/aufx,greq,appl",
                                   "AudioUnit:Effects/aufx,dcmp,appl",
                                   "AudioUnit:Effects/aufx,mcmp,appl",
                                   "AudioUnit:Effects/aufx,mrev,appl" })
    {
        DYNAMIC_SECTION (identifier)
        {
            juce::OwnedArray<juce::PluginDescription> descriptions;
            format.findAllTypesForFile (descriptions, identifier);
            REQUIRE (descriptions.size() == 1);
            INFO (descriptions[0]->name.toStdString());
            juce::String error;
            auto instance = format.createInstanceFromDescription (*descriptions[0], 48000, 512, error);
            INFO (error.toStdString());
            REQUIRE (instance != nullptr);
            instance->setPlayConfigDetails (2, 2, 48000, 512);
            instance->prepareToPlay (48000, 512);
            checkEditorLifecycle (*instance);
            instance->releaseResources();
        }
    }
}

TEST_CASE ("Bundled VST3 editors preserve edited values across scaled peer changes",
           "[.][mac-plugin-editor][mac-vst3-editor-matrix]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::VST3PluginFormat format;
    for (const auto* path : { DISHSOAP_NATIVE_EQ_VST3_PATH,
                             DISHSOAP_NATIVE_COMPRESSOR_VST3_PATH,
                             DISHSOAP_NATIVE_SYNTH_VST3_PATH })
    {
        DYNAMIC_SECTION (path)
        {
            REQUIRE (juce::File (path).isDirectory());
            juce::OwnedArray<juce::PluginDescription> descriptions;
            format.findAllTypesForFile (descriptions, path);
            REQUIRE (descriptions.size() == 1);
            juce::String error;
            auto instance = format.createInstanceFromDescription (*descriptions[0], 48000, 512, error);
            INFO (error.toStdString());
            REQUIRE (instance != nullptr);
            instance->setPlayConfigDetails (descriptions[0]->isInstrument ? 0 : 2, 2, 48000, 512);
            instance->prepareToPlay (48000, 512);
            checkEditorLifecycle (*instance);
            instance->releaseResources();
        }
    }
}
