#include <catch2/catch_test_macros.hpp>

#include "ui/ComputerKeyboardPlayer.h"
#include "ui/DesktopWindowOwnership.h"
#include "ui/PluginEditorDrops.h"

#if DISHSOAP_NATIVE_X11_TESTS
 #include "X11TestClient.h"
 #include "hosting/PluginSandboxProcess.h"
 #include "ui/PluginWindow.h"
 #include <juce_audio_utils/juce_audio_utils.h>
 #include <cmath>
#endif

using namespace dishsoap;

namespace
{
    // An ordinary file, as the samples browser offers it.
    struct TemporarySample
    {
        explicit TemporarySample (const juce::String& name = "kick.wav")
            : folder (juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap drops", "", false)),
              file (folder.getChildFile (name))
        {
            folder.createDirectory();
            file.replaceWithText ("not audio");
        }
        ~TemporarySample() { folder.deleteRecursively(); }

        juce::File folder, file;
    };

    // What any non-JUCE receiver (GTK, Qt) does with a file URI: percent
    // decoding only, then UTF-8.
    juce::String percentDecodeFileUri (const juce::String& uri)
    {
        REQUIRE (uri.startsWith ("file://"));
        const auto encoded = uri.substring (7).toStdString();
        std::string bytes;
        for (size_t i = 0; i < encoded.size(); ++i)
        {
            if (encoded[i] == '%' && i + 2 < encoded.size())
            {
                bytes.push_back ((char) std::stoi (encoded.substr (i + 1, 2), nullptr, 16));
                i += 2;
            }
            else
            {
                bytes.push_back (encoded[i]);
            }
        }
        return juce::String::fromUTF8 (bytes.data(), (int) bytes.size());
    }

    // What JUCE's own X11 receiver does (juce_DragAndDrop_linux.cpp).
    juce::String juceDecodeFileUri (const juce::String& uri)
    {
        return juce::URL::removeEscapeChars (uri.replace ("+", "%2B").replace ("file://", {}, true));
    }
}

TEST_CASE ("Sample drags offer plug-ins only existing files", "[plugin-editor-drops]")
{
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    TemporarySample sample;
    const auto path = sample.file.getFullPathName();

    CHECK (plugin_editor_drops::filesFor ("file:" + path) == juce::StringArray (path));
    CHECK (plugin_editor_drops::filesFor ("file:" + path + ".missing").isEmpty());
    CHECK (plugin_editor_drops::filesFor ("file:" + sample.folder.getFullPathName()).isEmpty());
    CHECK (plugin_editor_drops::filesFor ("preset:" + path).isEmpty());
    CHECK (plugin_editor_drops::filesFor ("lslot:3").isEmpty());
    CHECK (plugin_editor_drops::filesFor (juce::var()).isEmpty());
    CHECK (plugin_editor_drops::filesFor (42).isEmpty());
}

TEST_CASE ("A plug-in editor's drop zone covers everything inside it", "[plugin-editor-drops]")
{
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    juce::Component window, viewport, editor, presetBar;
    window.addAndMakeVisible (viewport);
    window.addAndMakeVisible (presetBar);
    viewport.addAndMakeVisible (editor);

    CHECK_FALSE (plugin_editor_drops::isInDropZone (&editor));
    plugin_editor_drops::markDropZone (viewport, true);
    CHECK (plugin_editor_drops::isInDropZone (&editor));
    CHECK (plugin_editor_drops::isInDropZone (&viewport));
    CHECK_FALSE (plugin_editor_drops::isInDropZone (&presetBar));
    CHECK_FALSE (plugin_editor_drops::isInDropZone (&window));
    CHECK_FALSE (plugin_editor_drops::isInDropZone (nullptr));

    // Generic controls replace the plug-in's editor: they take no files.
    plugin_editor_drops::markDropZone (viewport, false);
    CHECK_FALSE (plugin_editor_drops::isInDropZone (&editor));
}

TEST_CASE ("System drag items reach every receiver as the same path", "[plugin-editor-drops]")
{
    const juce::StringArray paths {
        "/home/user/Samples/kick.wav",
        "/home/user/Dish Soap/My Kit/snare 01.wav",
        "/tmp/a+b/50%/#1 ?/c;d&e=f.wav",
        juce::String::fromUTF8 ("/home/user/\xc3\xa9t\xc3\xa9/na\xc3\xafve \xe2\x99\xab.aif")
    };

    for (const auto& path : paths)
    {
        CAPTURE (path);
        const auto item = plugin_editor_drops::systemDragItem (path);
        CAPTURE (item);
       #if JUCE_LINUX || JUCE_BSD
        // JUCE passes URIs through to its uri-list untouched ("?*://*").
        CHECK (item.matchesWildcard ("?*://*", false));
        CHECK (item.startsWith ("file:///"));
        CHECK_FALSE (item.containsAnyOf (" #?"));
        CHECK_FALSE (item.containsIgnoreCase ("%2F"));   // separators stay slashes
        CHECK (percentDecodeFileUri (item) == path);
        CHECK (juceDecodeFileUri (item) == path);
       #else
        CHECK (item == path);   // OLE and NSPasteboard take plain paths
       #endif
    }
}

TEST_CASE ("The drag hand-off asks the host where the plug-in editors are", "[plugin-editor-drops]")
{
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    TemporarySample sample ("loop 120 bpm.wav");
    juce::Component container;

    // The JUCE patch (cmake/JuceDragDropFixes.cmake) reads this exact name.
    CHECK (juce::String (plugin_editor_drops::handOffProperty) == "dishsoapSystemDragHandOff");
    CHECK_FALSE (container.getProperties()[plugin_editor_drops::handOffProperty].isMethod());

    std::vector<juce::Point<int>> asked;
    plugin_editor_drops::installHandOff (container, [&] (juce::Point<int> where)
    {
        asked.push_back (where);
        return where.x >= 500;
    });
    const auto hook = container.getProperties()[plugin_editor_drops::handOffProperty];
    REQUIRE (hook.isMethod());

    const auto call = [&] (std::initializer_list<juce::var> arguments)
    {
        std::vector<juce::var> list (arguments);
        return hook.getNativeFunction() (juce::var::NativeFunctionArgs (juce::var(), list.data(),
                                                                         (int) list.size()));
    };

    const auto overEditor = call ({ 640, 300, "file:" + sample.file.getFullPathName() });
    REQUIRE (overEditor.isArray());
    REQUIRE (overEditor.size() == 1);
    CHECK (overEditor[0].toString() == plugin_editor_drops::systemDragItem (sample.file.getFullPathName()));
    REQUIRE (asked.size() == 1);
    CHECK (asked.back() == juce::Point<int> (640, 300));

    CHECK (call ({ 120, 300, "file:" + sample.file.getFullPathName() }).isVoid());
    CHECK (asked.size() == 2);

    // Presets, the app's own items and vanished files never leave the app,
    // and the host is not even asked.
    CHECK (call ({ 640, 300, "preset:" + sample.file.getFullPathName() }).isVoid());
    CHECK (call ({ 640, 300, "lslot:4" }).isVoid());
    CHECK (call ({ 640, 300, "file:" + sample.file.getFullPathName() + "x" }).isVoid());
    CHECK (call ({ 640, 300 }).isVoid());
    CHECK (asked.size() == 2);
}

TEST_CASE ("Windows without a native window are left alone", "[desktop-windows]")
{
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    juce::Component window, owner;
    CHECK (desktop_windows::nativeWindowId (window) == 0);
    CHECK_FALSE (desktop_windows::keepAboveOwner (window, owner));
    desktop_windows::restoreAboveInDesktopOrder (window);   // no peer: nothing to do
    desktop_windows::releaseFromOwner (window);
    CHECK_FALSE (desktop_windows::isUnderPointer (0));
}

// ── Real X11 windows, input and plug-ins ─────────────────────────────────────
// Hidden: ctest runs these (DesktopWindowNativeX11Tests) on a private Xvfb
// server it starts for them, with no window manager. They also refuse to run
// without DISHSOAP_X11_TEST_SERVER=1, so they can never take over a desktop.
#if DISHSOAP_NATIVE_X11_TESTS
namespace
{
    using x11_test::ForeignClient;

    bool onTestServer()
    {
        return juce::SystemStats::getEnvironmentVariable ("DISHSOAP_X11_TEST_SERVER", {}) == "1";
    }

    #define DISHSOAP_REQUIRE_TEST_SERVER() \
        if (! onTestServer()) SKIP ("Runs only on the private X server ctest starts for it"); \
        x11_test::createDesktopAtoms(); \
        x11_test::ignoreXErrorsLikeTheApp()

    void pumpApp (int milliseconds)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
    }

    template <typename Done>
    bool pumpUntil (Done done, int timeoutMs, ForeignClient* client = nullptr)
    {
        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
        while (! done())
        {
            if (juce::Time::getMillisecondCounter() > deadline)
                return false;
            pumpApp (5);
            if (client != nullptr)
                client->pump();
        }
        return true;
    }

    juce::Point<int> physical (juce::Point<int> logical)
    {
        return juce::Desktop::getInstance().getDisplays().logicalToPhysical (logical.toFloat()).roundToInt();
    }

    juce::Point<int> logical (juce::Point<int> physicalPoint)
    {
        return juce::Desktop::getInstance().getDisplays().physicalToLogical (physicalPoint.toFloat()).roundToInt();
    }

    // Real pointer movement (XTest) in small steps, as a hand would, with the
    // app and the foreign client answering between steps.
    void moveRealPointer (ForeignClient& client, juce::Point<int> from, juce::Point<int> to, int steps = 24)
    {
        for (int step = 1; step <= steps; ++step)
        {
            const auto at = from + (to - from) * step / steps;
            const auto p = physical (at);
            client.moveTo (p.x, p.y);
            pumpApp (12);
            client.pump();
        }
    }

    // Stands in for the main window: a drag container holding a drag source
    // (the samples browser) and an area marked as a plug-in's editor.
    struct DragHost final : juce::Component, juce::DragAndDropContainer
    {
        struct Source final : juce::Component
        {
            juce::var description;
            bool started = false;

            // As the browser's list box starts one: the dragged row's image
            // in a window of its own, under the pointer (it may leave the
            // main window).
            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (started || e.getDistanceFromDragStart() < 6)
                    return;
                started = true;
                juce::Image row (juce::Image::ARGB, 180, 24, true);
                juce::Graphics (row).fillAll (juce::Colours::slategrey.withAlpha (0.6f));
                const juce::Point<int> offsetFromMouse (-90, -12);
                if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
                    container->startDragging (description, this, juce::ScaledImage (row), true, &offsetFromMouse);
            }
            void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::slategrey); }
        };

        Source source;
        juce::Component zone;

        DragHost()
        {
            setOpaque (true);
            addAndMakeVisible (source);
            addAndMakeVisible (zone);
            // Exactly the app's rule (MainComponent::isOverPluginEditor),
            // minus its isolated editors, which tests add where they need.
            plugin_editor_drops::installHandOff (*this, [this] (juce::Point<int> p)
            {
                return plugin_editor_drops::isOverMarkedEditor (p)
                    || (overOtherWindow != nullptr && overOtherWindow());
            });
        }

        std::function<bool()> overOtherWindow;
        // As the main window: re-fronts its popped-out plug-in windows in
        // JUCE's list when a click brings it forward.
        std::function<void()> onBroughtToFront;

        void broughtToFront() override { if (onBroughtToFront) onBroughtToFront(); }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }

        void show (juce::Rectangle<int> bounds)
        {
            setBounds (bounds);
            addToDesktop (0);
            setVisible (true);
        }
    };

    juce::File writeSample (const juce::File& folder, const juce::String& name)
    {
        folder.createDirectory();
        auto file = folder.getChildFile (name);
        file.deleteFile();
        juce::AudioBuffer<float> buffer (1, 8820);
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (0, i, 0.5f * std::sin ((float) i * 0.07f)
                                        * (1.0f - (float) i / (float) buffer.getNumSamples()));
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
            .withSampleRate (44100).withNumChannels (1).withBitsPerSample (16));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples()));
        return file;
    }

    // A minimal plug-in whose editor lives in this copy of JUCE: enough for
    // the window behaviour, which does not depend on what the editor is.
    class StubPlugin final : public juce::AudioPluginInstance
    {
    public:
        StubPlugin() : AudioPluginInstance (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo())) {}

        void fillInPluginDescription (juce::PluginDescription& d) const override
        {
            d.name = "Window Test Stub";
            d.pluginFormatName = "Test";
            d.manufacturerName = "Dish Soap tests";
            d.uniqueId = 7;
        }
        const juce::String getName() const override                 { return "Window Test Stub"; }
        void prepareToPlay (double, int) override                    {}
        void releaseResources() override                             {}
        using AudioPluginInstance::processBlock;
        void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { b.clear(); }
        double getTailLengthSeconds() const override                 { return 0.0; }
        bool acceptsMidi() const override                            { return false; }
        bool producesMidi() const override                           { return false; }
        bool hasEditor() const override                              { return true; }
        juce::AudioProcessorEditor* createEditor() override          { return new Editor (*this); }
        int getNumPrograms() override                                { return 1; }
        int getCurrentProgram() override                             { return 0; }
        void setCurrentProgram (int) override                        {}
        const juce::String getProgramName (int) override             { return {}; }
        void changeProgramName (int, const juce::String&) override   {}
        void getStateInformation (juce::MemoryBlock&) override       {}
        void setStateInformation (const void*, int) override         {}

    private:
        struct Editor final : juce::AudioProcessorEditor
        {
            explicit Editor (juce::AudioProcessor& p) : AudioProcessorEditor (p) { setSize (420, 300); }
            void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::darkolivegreen); }
        };
    };

    std::unique_ptr<juce::AudioPluginInstance> loadVst3 (const juce::String& bundlePath,
                                                         juce::AudioPluginFormatManager& formats,
                                                         juce::PluginDescription* descriptionOut = nullptr)
    {
        juce::addDefaultFormatsToManager (formats);
        juce::AudioPluginFormat* vst3 = nullptr;
        for (auto* format : formats.getFormats())
            if (format->getName() == "VST3")
                vst3 = format;
        REQUIRE (vst3 != nullptr);

        juce::OwnedArray<juce::PluginDescription> descriptions;
        vst3->findAllTypesForFile (descriptions, juce::File (bundlePath).getFullPathName());
        INFO (bundlePath);
        REQUIRE (descriptions.size() > 0);
        if (descriptionOut != nullptr)
            *descriptionOut = *descriptions[0];

        juce::String error;
        auto instance = formats.createPluginInstance (*descriptions[0], 48000.0, 512, error);
        INFO (error);
        REQUIRE (instance != nullptr);
        return instance;
    }

    // A hosted VST3's state is JUCE's host envelope (<VST3PluginState> with
    // the plug-in's component state in base64); the plug-in's own state is
    // inside. The isolated worker already hands back the plug-in's own.
    std::unique_ptr<juce::XmlElement> pluginXml (const juce::MemoryBlock& state)
    {
        auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
        if (xml != nullptr && xml->hasTagName ("VST3PluginState"))
        {
            juce::MemoryBlock component;
            if (auto* element = xml->getChildByName ("IComponent"))
                component.fromBase64Encoding (element->getAllSubText().trim());
            return juce::AudioProcessor::getXmlFromBinary (component.getData(), (int) component.getSize());
        }
        return xml;
    }

    // Names of every <tag name="..."> in a plug-in's state, in order.
    juce::StringArray namesInState (const juce::MemoryBlock& state, const juce::String& tag)
    {
        auto xml = pluginXml (state);
        if (xml == nullptr)
            xml = juce::parseXML (state.toString());
        juce::StringArray names;
        if (xml == nullptr)
            return names;

        std::function<void (const juce::XmlElement&)> visit = [&] (const juce::XmlElement& element)
        {
            if (element.hasTagName (tag))
                names.add (element.getStringAttribute ("name"));
            for (auto* child : element.getChildIterator())
                visit (*child);
        };
        visit (*xml);
        return names;
    }

    // Names of the layers on one pad (Beats, DrumMachine).
    juce::StringArray padLayerNames (const juce::MemoryBlock& state, int pad)
    {
        auto xml = pluginXml (state);
        juce::StringArray names;
        if (xml == nullptr)
            return names;
        int index = 0;
        for (auto* padElement : xml->getChildWithTagNameIterator ("Pad"))
            if (index++ == pad)
                for (auto* layer : padElement->getChildWithTagNameIterator ("Layer"))
                    names.add (layer->getStringAttribute ("name"));
        return names;
    }

    // Drags a sample from the host's source onto `target` (logical screen
    // point) with real input and drops it there.
    void dragSampleTo (ForeignClient& client, DragHost& host, juce::Point<int> target)
    {
        const auto start = host.source.getScreenBounds().getCentre();
        moveRealPointer (client, start + juce::Point<int> (-30, 0), start, 4);
        pumpApp (60);
        client.press();
        pumpApp (60);
        moveRealPointer (client, start, target, 40);
        pumpApp (150);
        client.pump();
        // Sit still a moment, then a last nudge: the plug-in has answered the
        // first position before the button goes up, as with a real hand.
        moveRealPointer (client, target, target + juce::Point<int> (1, 1), 2);
        pumpApp (250);
        client.release();
    }
}

TEST_CASE ("A popped-out plug-in window belongs to the main window before it is shown", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    StubPlugin plugin;

    juce::Component mainWindow;
    mainWindow.setBounds (30, 30, 1000, 760);
    mainWindow.addToDesktop (juce::ComponentPeer::windowHasTitleBar);
    mainWindow.setVisible (true);
    const auto ownerId = desktop_windows::nativeWindowId (mainWindow);
    REQUIRE (ownerId != 0);

    auto client = ForeignClient::open();
    REQUIRE (client != nullptr);

    {
        PluginWindow window (plugin, [] {});
        mainWindow.addAndMakeVisible (window);
        window.setTopLeftPosition (80, 80);

        int poppedOut = 0;
        bool mappedWhenOwned = true;
        std::uint64_t ownerWhenShown = 0;
        window.onPoppedOut = [&]
        {
            ++poppedOut;
            // As MainComponent does.
            CHECK (desktop_windows::keepAboveOwner (window, mainWindow));
            x11_test::syncAppDisplay();
            mappedWhenOwned = client->isMapped (desktop_windows::nativeWindowId (window));
            ownerWhenShown = desktop_windows::ownerWindowId (desktop_windows::nativeWindowId (window));
        };
        window.onRedock = [&] { mainWindow.addAndMakeVisible (window); };

        window.toggleDetach();
        pumpApp (100);
        REQUIRE (window.isOnDesktop());
        CHECK (poppedOut == 1);
        // Window managers read WM_TRANSIENT_FOR when a window is first mapped.
        CHECK_FALSE (mappedWhenOwned);
        CHECK (ownerWhenShown == ownerId);
        x11_test::syncAppDisplay();
        CHECK (client->isMapped (desktop_windows::nativeWindowId (window)));
        CHECK (desktop_windows::ownerWindowId (desktop_windows::nativeWindowId (window)) == ownerId);

        // Docked back into the main window and out again: owned again, by a
        // fresh native window.
        window.toggleDetach();
        pumpApp (50);
        CHECK_FALSE (window.isOnDesktop());
        CHECK (window.getParentComponent() == &mainWindow);
        window.toggleDetach();
        pumpApp (100);
        REQUIRE (window.isOnDesktop());
        CHECK (poppedOut == 2);
        CHECK_FALSE (mappedWhenOwned);
        CHECK (desktop_windows::ownerWindowId (desktop_windows::nativeWindowId (window)) == ownerId);
    }
}

namespace
{
    // A built-in device like the master's EQ: a plain processor, not a hosted
    // plug-in, with an editor wider than the Devices column.
    class BuiltInStub final : public juce::AudioProcessor
    {
    public:
        BuiltInStub() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                                         .withOutput ("Out", juce::AudioChannelSet::stereo())) {}
        const juce::String getName() const override                 { return "Built-in stub"; }
        void prepareToPlay (double, int) override                    {}
        void releaseResources() override                             {}
        using AudioProcessor::processBlock;
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
        double getTailLengthSeconds() const override                 { return 0.0; }
        bool acceptsMidi() const override                            { return false; }
        bool producesMidi() const override                           { return false; }
        bool hasEditor() const override                              { return true; }
        juce::AudioProcessorEditor* createEditor() override          { return new Editor (*this); }
        int getNumPrograms() override                                { return 1; }
        int getCurrentProgram() override                             { return 0; }
        void setCurrentProgram (int) override                        {}
        const juce::String getProgramName (int) override             { return {}; }
        void changeProgramName (int, const juce::String&) override   {}
        void getStateInformation (juce::MemoryBlock&) override       {}
        void setStateInformation (const void*, int) override         {}

    private:
        struct Editor final : juce::AudioProcessorEditor
        {
            explicit Editor (juce::AudioProcessor& p) : AudioProcessorEditor (p) { setSize (900, 420); }
            void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::darkslateblue); }
        };
    };

    template <typename Type>
    Type* findChild (juce::Component& root)
    {
        if (auto* found = dynamic_cast<Type*> (&root))
            return found;
        for (auto* child : root.getChildren())
            if (auto* found = findChild<Type> (*child))
                return found;
        return nullptr;
    }

    bool showsMidiButton (juce::Component& root)
    {
        if (auto* button = dynamic_cast<juce::Button*> (&root);
            button != nullptr && button->getButtonText() == "MIDI" && button->isVisible()
            && ! button->getBounds().isEmpty())
            return true;
        for (auto* child : root.getChildren())
            if (child->isVisible() && showsMidiButton (*child))
                return true;
        return false;
    }
}

TEST_CASE ("The master's built-in devices open in a plug-in window of their own", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;

    juce::Component mainWindow;
    mainWindow.setBounds (30, 30, 1200, 800);
    mainWindow.addToDesktop (juce::ComponentPeer::windowHasTitleBar);
    mainWindow.setVisible (true);
    const auto ownerId = desktop_windows::nativeWindowId (mainWindow);
    REQUIRE (ownerId != 0);

    BuiltInStub builtIn;
    int closed = 0;
    {
        PluginWindow window (builtIn, "Master EQ", [&closed] { ++closed; });
        mainWindow.addAndMakeVisible (window);

        // Its own editor, at the size it asks for, with nothing a hosted
        // plug-in has that a built-in device cannot use.
        auto* editor = findChild<juce::AudioProcessorEditor> (window);
        REQUIRE (editor != nullptr);
        CHECK (dynamic_cast<juce::GenericAudioProcessorEditor*> (editor) == nullptr);
        CHECK (editor->getWidth() == 900);
        CHECK (editor->getHeight() == 420);
        CHECK (window.getWidth() >= 900);
        CHECK (findChild<PresetBar> (window) == nullptr);
        CHECK_FALSE (showsMidiButton (window));
        CHECK (window.getTitle().startsWith ("Master EQ"));

        // It pops out like a plug-in's window, owned by the main window.
        window.onPoppedOut = [&] { CHECK (desktop_windows::keepAboveOwner (window, mainWindow)); };
        window.onRedock = [&] { mainWindow.addAndMakeVisible (window); };
        window.toggleDetach();
        pumpApp (100);
        REQUIRE (window.isOnDesktop());
        CHECK (window.getName() == "Master EQ");
        CHECK (desktop_windows::ownerWindowId (desktop_windows::nativeWindowId (window)) == ownerId);
        CHECK_FALSE (showsMidiButton (window));
        CHECK (findChild<juce::AudioProcessorEditor> (window)->getWidth() == 900);

        // Escape closes it, as it does a plug-in's window.
        CHECK (window.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        pumpApp (50);
        CHECK (closed == 1);
    }

    // A hosted plug-in's window keeps its preset bar and MIDI learn.
    StubPlugin plugin;
    PluginWindow hosted (plugin, [] {});
    mainWindow.addAndMakeVisible (hosted);
    CHECK (findChild<PresetBar> (hosted) != nullptr);
    CHECK (showsMidiButton (hosted));
}

TEST_CASE ("Bringing the main window forward keeps its plug-in windows in front for JUCE", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;

    struct MainWindowStandIn final : juce::Component
    {
        std::function<void()> onBroughtToFront;
        void broughtToFront() override { if (onBroughtToFront) onBroughtToFront(); }
    };

    MainWindowStandIn mainWindow;
    mainWindow.setBounds (30, 30, 900, 700);
    mainWindow.addToDesktop (juce::ComponentPeer::windowHasTitleBar);
    mainWindow.setVisible (true);

    juce::Component pluginWindow;
    pluginWindow.setBounds (300, 200, 400, 300);
    pluginWindow.addToDesktop (juce::ComponentPeer::windowHasTitleBar);
    REQUIRE (desktop_windows::keepAboveOwner (pluginWindow, mainWindow));
    pluginWindow.setVisible (true);
    pumpApp (100);

    auto& desktop = juce::Desktop::getInstance();
    const juce::Point<int> overlap (450, 350);
    REQUIRE (desktop.findComponentAt (overlap) == &pluginWindow);

    // A click on the main window: JUCE fronts it in its own window list (the
    // window manager keeps the owned window above it on screen).
    SECTION ("without the fix, JUCE's list disagrees with the screen")
    {
        mainWindow.getPeer()->handleBroughtToFront();
        CHECK (desktop.findComponentAt (overlap) == &mainWindow);
    }

    SECTION ("the main window re-fronts its plug-in windows")
    {
        mainWindow.onBroughtToFront = [&] { desktop_windows::restoreAboveInDesktopOrder (pluginWindow); };
        mainWindow.getPeer()->handleBroughtToFront();
        CHECK (desktop.findComponentAt (overlap) == &pluginWindow);
        CHECK (desktop.getComponent (desktop.getNumComponents() - 1) == &pluginWindow);
    }
}

TEST_CASE ("Window ids and drop marks agree with the X server", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    auto client = ForeignClient::open();
    REQUIRE (client != nullptr);

    juce::Component window;
    window.setBounds (100, 100, 500, 400);
    window.addToDesktop (0);
    window.setVisible (true);
    pumpApp (100);
    const auto id = desktop_windows::nativeWindowId (window);
    REQUIRE (id != 0);

    // JUCE marks all of its windows as drop targets.
    CHECK (desktop_windows::acceptsDrops (id));
    CHECK (desktop_windows::stopAcceptingDrops (id));
    CHECK_FALSE (desktop_windows::acceptsDrops (id));
    CHECK_FALSE (client->hasProperty (id, "XdndAware"));

    // Another client's window inside ours belongs to our top-level window.
    const auto inner = client->createDropAwareChild (id, 40, 40, 200, 150);
    CHECK (desktop_windows::topLevelWindowOf (inner) == id);
    CHECK (desktop_windows::topLevelWindowOf (id) == id);   // no window manager frame here

    if (! client->canFakeInput())
        SKIP ("XTest is not available");
    const auto inside = physical ({ 200, 200 });
    client->moveTo (inside.x, inside.y);
    pumpApp (50);
    CHECK (desktop_windows::topLevelWindowUnderPointer() == id);
    CHECK (desktop_windows::isUnderPointer (inner));

    {
        // A drag's image, in a window of its own right under the pointer, as
        // JUCE shows it for drags that may leave the window: both lookups
        // see through it.
        plugin_editor_drops::markDropZone (window, true);   // as if it showed an editor
        juce::Component dragImage;
        dragImage.setInterceptsMouseClicks (false, false);
        dragImage.setBounds (150, 180, 180, 40);
        dragImage.addToDesktop (juce::ComponentPeer::windowIgnoresMouseClicks
                                | juce::ComponentPeer::windowIsTemporary);
        dragImage.setVisible (true);
        pumpApp (100);
        x11_test::syncAppDisplay();
        REQUIRE (dragImage.getScreenBounds().contains (200, 200));
        // The setup really hides the window from JUCE's own peer test,
        // which is what the hand-off asked before and why it missed every
        // drag from the browser.
        REQUIRE (juce::Desktop::getInstance().findComponentAt ({ 200, 200 }) == nullptr);

        CHECK (desktop_windows::topLevelWindowUnderPointer() == id);
        CHECK (desktop_windows::isUnderPointer (inner));
        CHECK (plugin_editor_drops::componentUnderDrag ({ 200, 200 }) == &window);
        CHECK (plugin_editor_drops::isOverMarkedEditor ({ 200, 200 }));
        CHECK_FALSE (plugin_editor_drops::isOverMarkedEditor ({ 900, 800 }));
        plugin_editor_drops::markDropZone (window, false);
    }

    const auto outside = physical ({ 900, 800 });
    client->moveTo (outside.x, outside.y);
    pumpApp (50);
    CHECK_FALSE (desktop_windows::isUnderPointer (inner));
}

TEST_CASE ("A sample dragged onto a plug-in's own window is dropped into it", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    auto client = ForeignClient::open();
    REQUIRE (client != nullptr);
    if (! client->canFakeInput())
        SKIP ("XTest is not available");

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getNonexistentChildFile ("dishsoap drops", "", false);
    const auto sample = writeSample (folder, "Drop Test kick 01.wav");

    DragHost host;
    host.source.description = "file:" + sample.getFullPathName();
    host.source.setBounds (0, 0, 200, 500);
    host.zone.setBounds (300, 0, 500, 500);
    plugin_editor_drops::markDropZone (host.zone, true);
    host.show ({ 100, 100, 800, 500 });
    pumpApp (100);

    // The plug-in's own window (its own toolkit, its own X connection) fills
    // most of the editor area, as an embedded plug-in editor does.
    const auto pluginWindow = client->createDropAwareChild (desktop_windows::nativeWindowId (host),
                                                            320, 20, 460, 460);
    pumpApp (50);

    SECTION ("released over the plug-in")
    {
        dragSampleTo (*client, host, { 100 + 550, 100 + 250 });
        CHECK (host.source.started);
        // The in-app drag has become the system's.
        CHECK_FALSE (host.isDragAndDropActive());

        REQUIRE (pumpUntil ([&] { return client->record (pluginWindow).dropped; }, 3000, client.get()));
        const auto record = client->record (pluginWindow);
        CHECK (record.entered);
        CHECK (record.positions > 0);
        CHECK (record.source == desktop_windows::nativeWindowId (host));

        const auto uriList = client->fetchDroppedUriList (pluginWindow, [] { pumpApp (5); });
        CHECK (uriList.trim() == plugin_editor_drops::systemDragItem (sample.getFullPathName()));
        CHECK (juceDecodeFileUri (uriList.trim()) == sample.getFullPathName());
        client->finishDrop (pluginWindow);
        pumpApp (100);
        CHECK (client->canGrabPointer (pluginWindow));   // the drag let go of the pointer
    }

    SECTION ("released over another of the app's windows")
    {
        // A popped-out plug-in window's preset bar, say: the drag still ends
        // there and lets go of the pointer.
        juce::Component otherWindow;
        otherWindow.setBounds (1000, 100, 400, 400);
        otherWindow.addToDesktop (0);
        otherWindow.setVisible (true);
        pumpApp (100);

        const auto start = host.source.getScreenBounds().getCentre();
        moveRealPointer (*client, start + juce::Point<int> (-30, 0), start, 4);
        client->press();
        pumpApp (60);
        moveRealPointer (*client, start, { 650, 350 }, 30);
        REQUIRE (pumpUntil ([&] { return client->record (pluginWindow).entered; }, 2000, client.get()));
        moveRealPointer (*client, { 650, 350 }, { 1200, 300 }, 30);
        pumpApp (150);
        client->release();
        pumpApp (300);
        client->pump();

        CHECK (client->record (pluginWindow).left);
        CHECK_FALSE (client->record (pluginWindow).dropped);
        CHECK (client->canGrabPointer (pluginWindow));
    }

    folder.deleteRecursively();
}

namespace
{
    enum class Placement { docked, poppedOut };

    // The real bundled plug-in, hosted in this process as the app hosts it,
    // in a plug-in window docked in the main window stand-in or popped out
    // of it.
    juce::MemoryBlock dropOnHostedPlugin (const juce::String& bundlePath, juce::Point<int> pointInEditor,
                                          const juce::File& sample,
                                          const std::function<bool (const juce::MemoryBlock&)>& loaded,
                                          Placement placement = Placement::docked)
    {
        auto client = ForeignClient::open();
        REQUIRE (client != nullptr);
        if (! client->canFakeInput())
            SKIP ("XTest is not available");

        juce::AudioPluginFormatManager formats;
        auto plugin = loadVst3 (bundlePath, formats);
        plugin->setPlayConfigDetails (0, 2, 48000.0, 512);
        plugin->prepareToPlay (48000.0, 512);

        juce::MemoryBlock state;
        {
            DragHost host;
            host.source.description = "file:" + sample.getFullPathName();
            host.source.setBounds (0, 0, 160, 1100);
            host.show ({ 0, 0, 1560, 1160 });

            PluginWindow window (*plugin, [] {});
            host.addAndMakeVisible (window);
            window.setTopLeftPosition (200, 10);
            if (placement == Placement::poppedOut)
            {
                // As MainComponent pops one out: a window of its own, owned
                // by the main window and in front of it.
                window.onPoppedOut = [&] { desktop_windows::keepAboveOwner (window, host); };
                window.onRedock = [&] { host.addAndMakeVisible (window); };
                host.onBroughtToFront = [&] { desktop_windows::restoreAboveInDesktopOrder (window); };
                pumpApp (100);
                window.toggleDetach();
                REQUIRE (window.isOnDesktop());
                window.setTopLeftPosition (300, 40);
            }
            pumpApp (600);   // the plug-in's own window maps inside ours

            if (placement == Placement::poppedOut)
            {
                // The user moves the window once the editor is showing, then
                // goes back to the browser without crossing the editor.
                window.setTopLeftPosition (420, 90);
                pumpApp (200);
            }

            auto* editor = plugin->getActiveEditor();
            REQUIRE (editor != nullptr);
            const auto target = editor->getScreenPosition() + pointInEditor;
            INFO ("Editor at " << editor->getScreenBounds().toString() << ", target " << target.toString());
            REQUIRE (window.getScreenBounds().contains (target));

            dragSampleTo (*client, host, target);
            CHECK (host.source.started);
            CHECK_FALSE (host.isDragAndDropActive());

            pumpUntil ([&]
            {
                state.reset();
                plugin->getStateInformation (state);
                return loaded (state);
            }, 5000);
            pumpApp (100);
            host.onBroughtToFront = nullptr;   // the window goes first
        }
        plugin->releaseResources();
        return state;
    }

    juce::File sampleFolder()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("dishsoap plug-in drops");
    }
}

// Pad centres below come from each editor's layout: BeatsEditor.h (pads at
// x = 14 + col*60, y = 124 + row*54, 56x50, bottom row first) and
// DrumMachineEditor.h (a 4x4 grid in the pad deck below the top bar).
namespace
{
    // The centre of Beats pad 6 (index 5): second column, third row up.
    const juce::Point<int> beatsPadSix { 102, 257 };
}

TEST_CASE ("A sample dropped on a Beats pad loads on that pad", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    const auto sample = writeSample (sampleFolder(), "Dish Soap beats kick.wav");
    auto placement = Placement::docked;
    SECTION ("docked in the main window") {}
    SECTION ("popped out into its own window") { placement = Placement::poppedOut; }

    const auto state = dropOnHostedPlugin (DISHSOAP_BEATS_VST3_PATH, beatsPadSix, sample,
        [] (const juce::MemoryBlock& s) { return padLayerNames (s, 5).contains ("Dish Soap beats kick"); },
        placement);

    CHECK (padLayerNames (state, 5) == juce::StringArray ("Dish Soap beats kick"));
    CHECK_FALSE (padLayerNames (state, 4).contains ("Dish Soap beats kick"));
    CHECK (namesInState (state, "Pad")[5] == "Dish Soap beats kick");
    sampleFolder().deleteRecursively();
}

TEST_CASE ("A sample dropped on a DrumMachine pad loads on that pad", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    const auto sample = writeSample (sampleFolder(), "Dish Soap drums snare.wav");

    const auto state = dropOnHostedPlugin (DISHSOAP_DRUMS_VST3_PATH, { 609, 239 }, sample,
        [] (const juce::MemoryBlock& s) { return padLayerNames (s, 6).contains ("Dish Soap drums snare"); });

    CHECK (padLayerNames (state, 6) == juce::StringArray ("Dish Soap drums snare"));
    CHECK (namesInState (state, "Pad")[6] == "Dish Soap drums snare");
    CHECK_FALSE (namesInState (state, "Pad")[0] == "Dish Soap drums snare");
    sampleFolder().deleteRecursively();
}

TEST_CASE ("A sample dropped on the Sampler becomes its instrument", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    const auto sample = writeSample (sampleFolder(), "Dish Soap sampler pad.wav");

    const auto state = dropOnHostedPlugin (DISHSOAP_SAMPLER_VST3_PATH, { 300, 260 }, sample,
        [] (const juce::MemoryBlock& s) { return namesInState (s, "Zone").contains ("Dish Soap sampler pad"); });

    CHECK (namesInState (state, "Zone") == juce::StringArray ("Dish Soap sampler pad"));
    sampleFolder().deleteRecursively();
}

namespace
{
    using desktop_windows::KeyboardFocus;

    void clickAt (ForeignClient& client, juce::Point<int> logicalPoint)
    {
        const auto p = physical (logicalPoint);
        client.moveTo (p.x, p.y);
        pumpApp (40);
        client.press();
        pumpApp (40);
        client.release();
        pumpApp (150);
    }

    // The main window stand-in with the real DrumMachine VST3 in a plug-in
    // window, docked in it or popped out of it, as the app hosts them.
    struct HostedDrumMachine
    {
        explicit HostedDrumMachine (Placement placementToUse) : placement (placementToUse)
        {
            plugin = loadVst3 (DISHSOAP_DRUMS_VST3_PATH, formats);
            plugin->setPlayConfigDetails (0, 2, 48000.0, 512);
            plugin->prepareToPlay (48000.0, 512);

            host.setWantsKeyboardFocus (true);   // as MainComponent
            host.show ({ 0, 0, 1560, 1160 });
            window = std::make_unique<PluginWindow> (*plugin, [] {});
            host.addAndMakeVisible (*window);
            window->setTopLeftPosition (200, 10);
            if (placement == Placement::poppedOut)
            {
                window->onPoppedOut = [this] { desktop_windows::keepAboveOwner (*window, host); };
                window->onRedock = [this] { host.addAndMakeVisible (*window); };
                pumpApp (100);
                window->toggleDetach();
                REQUIRE (window->isOnDesktop());
                window->setTopLeftPosition (300, 40);
            }
            pumpApp (600);   // the plug-in's own window maps inside ours
            REQUIRE (plugin->getActiveEditor() != nullptr);
        }

        ~HostedDrumMachine()
        {
            window.reset();
            plugin->releaseResources();
        }

        // A pad in the middle of DrumMachine's 4x4 grid: clicking it takes
        // the keyboard focus into the plug-in (DrumMachineEditor::mouseDown).
        juce::Point<int> pad() const
        {
            return plugin->getActiveEditor()->getScreenPosition() + juce::Point<int> (609, 239);
        }

        Placement placement;
        juce::AudioPluginFormatManager formats;
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        DragHost host;
        std::unique_ptr<PluginWindow> window;
    };
}

TEST_CASE ("The computer keyboard plays while a plug-in's editor has the keyboard", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    auto client = ForeignClient::open();
    REQUIRE (client != nullptr);
    if (! client->canFakeInput() || ! client->canFakeKeys())
        SKIP ("XTest is not available");

    auto placement = Placement::docked;
    SECTION ("docked in the main window") {}
    SECTION ("popped out into its own window") { placement = Placement::poppedOut; }

    HostedDrumMachine hosted (placement);
    juce::TextEditor field;
    hosted.host.addAndMakeVisible (field);
    field.setBounds (10, 1110, 140, 28);

    juce::MidiKeyboardState notes;
    ComputerKeyboardPlayer player (notes);
    player.setEnabled (true);
    const auto sounding = [&notes] (int note) { return notes.isNoteOn (1, note); };
    const auto playsWhileHeld = [&] (char key, int note)
    {
        client->pressKey (key);
        const auto on = pumpUntil ([&] { return sounding (note); }, 1000);
        client->releaseKey (key);
        const auto off = pumpUntil ([&] { return ! sounding (note); }, 1000);
        return on && off;
    };

    // The main window has the keyboard: JUCE gets the key events.
    hosted.host.grabKeyboardFocus();
    pumpApp (100);
    REQUIRE (desktop_windows::keyboardFocus() == KeyboardFocus::appWindow);
    CHECK (playsWhileHeld ('a', 60));
    CHECK (player.getPollIntervalMs() == ComputerKeyboardPlayer::pollIntervalMs);

    // A key held while a click moves the keyboard into the editor ends its
    // note when it is released there.
    client->pressKey ('s');
    REQUIRE (pumpUntil ([&] { return sounding (62); }, 1000));
    clickAt (*client, hosted.pad());
    REQUIRE (desktop_windows::keyboardFocus() == KeyboardFocus::pluginEditor);
    client->releaseKey ('s');
    CHECK (pumpUntil ([&] { return ! sounding (62); }, 1000));

    // Key events now go to the plug-in, and JUCE's own key table never
    // changes: the keys come from the X server instead, polled quickly.
    CHECK (pumpUntil ([&] { return player.getPollIntervalMs() == ComputerKeyboardPlayer::pluginEditorPollIntervalMs; }, 500));
    client->pressKey ('w');
    CHECK (pumpUntil ([&] { return sounding (61); }, 1000));
    CHECK (client->isKeyDownOnServer ('w'));
    CHECK_FALSE (juce::KeyPress::isKeyCurrentlyDown ('W'));
    client->releaseKey ('w');
    CHECK (pumpUntil ([&] { return ! sounding (61); }, 1000));

    // Octave down, typed in the editor too.
    client->pressKey ('z');
    pumpApp (100);
    client->releaseKey ('z');
    pumpApp (100);
    CHECK (player.getBaseNote() == 48);
    CHECK (playsWhileHeld ('a', 48));

    // Another application takes the keyboard: the held note ends, and no
    // new one starts.
    client->pressKey ('d');
    REQUIRE (pumpUntil ([&] { return sounding (52); }, 1000));
    const auto otherApp = client->createTopLevelWindow (1300, 900, 200, 150);
    REQUIRE (pumpUntil ([&] { return client->isMapped (otherApp); }, 2000, client.get()));
    client->setInputFocus (otherApp);
    CHECK (pumpUntil ([&] { return ! sounding (52); }, 1000));
    CHECK (desktop_windows::keyboardFocus() == KeyboardFocus::otherApplication);
    client->releaseKey ('d');
    client->pressKey ('f');
    pumpApp (200);
    CHECK_FALSE (sounding (53));
    client->releaseKey ('f');
    pumpApp (50);

    // A Dish Soap text field keeps its letters. The first click gives the
    // main window the keyboard back (JUCE asks for it: there is no window
    // manager here to activate the window first), the second the field.
    clickAt (*client, field.getScreenBounds().getCentre());
    clickAt (*client, field.getScreenBounds().getCentre());
    REQUIRE (field.hasKeyboardFocus (false));
    REQUIRE (desktop_windows::keyboardFocus() == KeyboardFocus::appWindow);
    client->pressKey ('g');
    pumpApp (200);
    CHECK_FALSE (sounding (55));
    client->releaseKey ('g');
    pumpApp (100);
    CHECK (field.getText() == "g");

    player.setEnabled (false);
    client->destroyWindow (otherApp);
}

TEST_CASE ("Clicking the app's own controls takes the keyboard back from a plug-in's editor", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    auto client = ForeignClient::open();
    REQUIRE (client != nullptr);
    if (! client->canFakeInput() || ! client->canFakeKeys())
        SKIP ("XTest is not available");

    auto placement = Placement::docked;
    auto reclaiming = true;
    SECTION ("without the fix, the plug-in keeps the keyboard") { reclaiming = false; }
    SECTION ("docked in the main window") {}
    SECTION ("popped out into its own window") { placement = Placement::poppedOut; }

    std::unique_ptr<desktop_windows::KeyboardReclaimer> reclaimer;
    if (reclaiming)   // as MainComponent has one
        reclaimer = std::make_unique<desktop_windows::KeyboardReclaimer>();
    HostedDrumMachine hosted (placement);
    hosted.host.grabKeyboardFocus();
    pumpApp (100);

    clickAt (*client, hosted.pad());
    REQUIRE (desktop_windows::keyboardFocus() == KeyboardFocus::pluginEditor);

    // Docked: the main window's own area. Popped out: the plug-in window's
    // preset bar, between its arrows and the preset name.
    const auto own = placement == Placement::docked
        ? juce::Point<int> (80, 600)
        : hosted.window->getScreenPosition() + juce::Point<int> (62, 14);
    clickAt (*client, own);
    if (! reclaiming)
    {
        // JUCE counts its window as focused already and does not ask again.
        CHECK (desktop_windows::keyboardFocus() == KeyboardFocus::pluginEditor);
        return;
    }
    CHECK (desktop_windows::keyboardFocus() == KeyboardFocus::appWindow);

    // JUCE gets the key events again (shortcuts, Space), also with the
    // pointer over the editor.
    const auto overEditor = physical (hosted.pad());
    client->moveTo (overEditor.x, overEditor.y);
    pumpApp (50);
    client->pressKey ('a');
    CHECK (pumpUntil ([] { return juce::KeyPress::isKeyCurrentlyDown ('A'); }, 1000));
    client->releaseKey ('a');
    pumpUntil ([] { return ! juce::KeyPress::isKeyCurrentlyDown ('A'); }, 1000);

    // A click on the editor still gives the plug-in the keyboard.
    clickAt (*client, hosted.pad());
    CHECK (desktop_windows::keyboardFocus() == KeyboardFocus::pluginEditor);
}

namespace
{
    // Beats in the isolated worker, as the app runs an isolated plug-in.
    void startIsolatedBeats (plugin_sandbox::Process& sandbox)
    {
        juce::PluginDescription description;
        plugin_sandbox::Configuration config;
        {
            juce::AudioPluginFormatManager formats;
            auto source = loadVst3 (DISHSOAP_BEATS_VST3_PATH, formats, &description);
            source->setPlayConfigDetails (0, 2, 48000.0, 512);
            source->prepareToPlay (48000.0, 512);
            config.description = description;
            config.sampleRate = 48000.0;
            config.maximumBlockSize = 512;
            config.busesLayout = source->getBusesLayout();
            source->getStateInformation (config.state);
            source->releaseResources();
        }

        const auto started = sandbox.start (config, 15000);
        INFO (started.getErrorMessage());
        REQUIRE (started.wasOk());
        REQUIRE (sandbox.hasNativeEditor());
    }

    // Opens the worker's own editor window, owned by `ownerId`, and waits
    // until it shows.
    std::uint64_t openIsolatedEditor (plugin_sandbox::Process& sandbox, std::uint64_t ownerId,
                                      ForeignClient& client)
    {
        REQUIRE (sandbox.openNativeEditor (ownerId));
        const auto opened = pumpUntil ([&] { return sandbox.getNativeEditorStatus() == dsp::SandboxEditorStatus::open
                                                && sandbox.getNativeEditorWindow() != 0; }, 15000);
        INFO ("Editor status " << (int) sandbox.getNativeEditorStatus()
              << ", window " << (juce::int64) sandbox.getNativeEditorWindow()
              << ", commands " << (juce::int64) sandbox.getEditorCommandSequence()
              << "/" << (juce::int64) sandbox.getWorkerEditorCommandSequence()
              << ", ready " << (int) sandbox.isReady() << ", exit " << sandbox.getLastExitCode()
              << ", heartbeat " << (juce::int64) sandbox.getWorkerHeartbeat());
        REQUIRE (opened);
        const auto editorWindow = sandbox.getNativeEditorWindow();
        REQUIRE (pumpUntil ([&] { return client.isMapped (editorWindow); }, 5000));
        return editorWindow;
    }
}

TEST_CASE ("An isolated plug-in's editor is owned by the main window and takes sample drops", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    auto client = ForeignClient::open();
    REQUIRE (client != nullptr);

    plugin_sandbox::Process sandbox (juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
    startIsolatedBeats (sandbox);

    const auto sample = writeSample (sampleFolder(), "Dish Soap isolated kick.wav");
    DragHost host;
    host.source.description = "file:" + sample.getFullPathName();
    host.source.setBounds (0, 0, 200, 900);
    host.show ({ 0, 0, 240, 900 });   // clear of the worker's centred window
    host.overOtherWindow = [&] { return desktop_windows::isUnderPointer (sandbox.getNativeEditorWindow()); };
    pumpApp (100);
    const auto ownerId = desktop_windows::nativeWindowId (host);

    const auto editorWindow = openIsolatedEditor (sandbox, ownerId, *client);

    CHECK (desktop_windows::ownerWindowId (editorWindow) == ownerId);
    CHECK_FALSE (desktop_windows::acceptsDrops (editorWindow));   // so drops reach the plug-in inside

    if (client->canFakeInput())
    {
        pumpApp (500);   // the plug-in's own window maps inside the worker's
        // Moved after it opened, as by the user: the plug-in inside does not
        // see its window move.
        client->moveWindow (editorWindow, physical ({ 380, 160 }).x, physical ({ 380, 160 }).y);
        pumpApp (300);
        // The worker's window has no frame here; the editor fills it.
        const auto origin = logical (client->screenBounds (editorWindow).getPosition());
        dragSampleTo (*client, host, origin + beatsPadSix);
        CHECK (host.source.started);
        CHECK_FALSE (host.isDragAndDropActive());

        juce::MemoryBlock state;
        const auto dropped = pumpUntil ([&]
        {
            if (sandbox.consumeNativeEditorState (state) && padLayerNames (state, 5).contains ("Dish Soap isolated kick"))
                return true;
            sandbox.requestNativeEditorStateSnapshot();
            pumpApp (100);
            return false;
        }, 8000);
        CHECK (dropped);
        CHECK (padLayerNames (state, 5) == juce::StringArray ("Dish Soap isolated kick"));
    }
    else
    {
        WARN ("XTest is not available: the drop into the isolated editor was not exercised");
    }

    sandbox.closeNativeEditor();
    pumpUntil ([&] { return sandbox.getNativeEditorWindow() == 0; }, 3000);
    CHECK (sandbox.getNativeEditorWindow() == 0);
    sandbox.stop();
    sampleFolder().deleteRecursively();
}

TEST_CASE ("The computer keyboard plays while an isolated plug-in's editor has the keyboard", "[.native-x11]")
{
    DISHSOAP_REQUIRE_TEST_SERVER();
    juce::ScopedJuceInitialiser_GUI juceRuntime;
    auto client = ForeignClient::open();
    REQUIRE (client != nullptr);
    if (! client->canFakeKeys())
        SKIP ("XTest is not available");

    plugin_sandbox::Process sandbox (juce::File (DISHSOAP_PLUGIN_WORKER_TEST_PATH));
    startIsolatedBeats (sandbox);
    DragHost host;
    host.setWantsKeyboardFocus (true);
    host.show ({ 0, 0, 240, 900 });   // clear of the worker's centred window
    pumpApp (100);
    const auto editorWindow = openIsolatedEditor (sandbox, desktop_windows::nativeWindowId (host), *client);
    pumpApp (500);

    juce::MidiKeyboardState notes;
    ComputerKeyboardPlayer player (notes);
    player.isolatedEditorWindows = [&sandbox]
    {
        return std::vector<std::uint64_t> { sandbox.getNativeEditorWindow() };
    };
    player.setEnabled (true);

    // The user clicks the editor's window: the window manager gives it the
    // keyboard. It belongs to the worker process, not to the app's JUCE.
    client->setInputFocus (editorWindow);
    pumpApp (100);
    CHECK (desktop_windows::keyboardFocus() == KeyboardFocus::otherApplication);
    CHECK (desktop_windows::keyboardFocus ({ editorWindow }) == KeyboardFocus::pluginEditor);

    client->pressKey ('e');
    CHECK (pumpUntil ([&] { return notes.isNoteOn (1, 63); }, 1000));
    CHECK (player.getPollIntervalMs() == ComputerKeyboardPlayer::pluginEditorPollIntervalMs);
    client->releaseKey ('e');
    CHECK (pumpUntil ([&] { return ! notes.isNoteOn (1, 63); }, 1000));

    player.setEnabled (false);
    sandbox.closeNativeEditor();
    pumpUntil ([&] { return sandbox.getNativeEditorWindow() == 0; }, 3000);
    sandbox.stop();
}
#endif
