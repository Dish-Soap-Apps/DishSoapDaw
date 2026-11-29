#include <catch2/catch_test_macros.hpp>
#include "ui/PluginChainPanel.h"
#import <AppKit/AppKit.h>

namespace
{
    using namespace dishsoap;

    juce::Component* rowNamed (juce::Component& root, const juce::String& name)
    {
        for (auto* child : root.getChildren())
        {
            if (auto* label = dynamic_cast<juce::Label*> (child); label != nullptr && label->getText() == name)
                return &root;
            if (auto* found = rowNamed (*child, name)) return found;
        }
        return nullptr;
    }

    juce::String effectName (int index) { return "Effect " + juce::String (index).paddedLeft ('0', 2); }

    struct RestoreDesktop
    {
        juce::Desktop& desktop = juce::Desktop::getInstance();
        float scale = desktop.getGlobalScaleFactor();
        juce::Point<int> pointer = juce::Desktop::getMousePosition();
        ~RestoreDesktop()
        {
            desktop.setGlobalScaleFactor (scale);
            juce::Desktop::setMousePosition (pointer);
        }
    };

    void pumpTimers()
    {
        [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: 0.06]];
    }

    struct ChainFixture
    {
        AppSettings settings;
        PluginHost host { settings }; // no scan or plug-in instance is created
        ProjectModel model;
        juce::ValueTree track { model.tracks().getChild (0) };
        std::unique_ptr<PluginChainPanel> panel;
        juce::Viewport viewport;
        juce::Component window;
        juce::ValueTree initial;
        juce::ValueTree initialTrack;

        ChainFixture()
        {
            model.addPlugin (track, {}, "MIDI first", pluginslot::midifx, "midi-state");
            model.addPlugin (track, {}, "Instrument", pluginslot::instrument, "instrument-state");
            for (int i = 1; i <= 12; ++i)
                model.addPlugin (track, {}, effectName (i), pluginslot::audiofx, "saved-state-" + juce::String (i));
            initial = ProjectModel::getPlugins (track).createCopy();
            initialTrack = track.createCopy();
            model.undo.clearUndoHistory();
            panel = std::make_unique<PluginChainPanel> (model, host, track);
            viewport.setViewedComponent (panel.get(), false);
            viewport.setScrollBarsShown (true, false);
            window.setName ("Dish Soap chain workflow regression");
            window.setFocusContainerType (juce::Component::FocusContainerType::keyboardFocusContainer);
            window.setBounds (80, 80, 360, 520);
            window.addAndMakeVisible (viewport);
            viewport.setBounds (10, 10, 340, 490);
            panel->setSize (viewport.getMaximumVisibleWidth(), panel->preferredHeight());
            window.addToDesktop (0);
            window.setVisible (true);
            window.setAlwaysOnTop (true);
            [NSApp activateIgnoringOtherApps: YES];
            window.toFront (true);
            viewport.setViewPosition (0, row (1)->getY() - 8);
        }

        ~ChainFixture() { viewport.setViewedComponent (nullptr, false); }

        juce::Component* row (int index) { return rowNamed (*panel, effectName (index)); }
        juce::ValueTree chain() { return ProjectModel::getPlugins (track); }

        juce::MouseEvent event (juce::Component& rowComponent, juce::Point<int> pointer,
                                juce::Point<int> down, bool dragged = true)
        {
            const auto now = juce::Time::getCurrentTime();
            return { juce::Desktop::getInstance().getMainMouseSource(),
                     rowComponent.getLocalPoint (panel.get(), pointer).toFloat(),
                     juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                     &rowComponent, &rowComponent, now,
                     rowComponent.getLocalPoint (panel.get(), down).toFloat(), now, 1, dragged };
        }

        juce::Point<int> grab (juce::Component& rowComponent)
        {
            auto point = rowComponent.getPosition() + juce::Point<int> (12, 18);
            rowComponent.mouseDown (event (rowComponent, point, point, false));
            return point;
        }

        void checkSingleMove (int from, int to)
        {
            auto expected = initialTrack.createCopy();
            ProjectModel::getPlugins (expected).moveChild (from + 2, to + 2, nullptr);
            CHECK (track.isEquivalentTo (expected)); // IDs, blobs, MIDI/instrument/native state
            REQUIRE (model.undo.undo());
            CHECK (track.isEquivalentTo (initialTrack));
            CHECK_FALSE (model.undo.canUndo());
            REQUIRE (model.undo.redo());
            CHECK (track.isEquivalentTo (expected));
            REQUIRE (model.undo.undo());
            CHECK (track.isEquivalentTo (initialTrack));
        }

        void checkVisible (const juce::Component& card)
        {
            CHECK (card.getY() >= viewport.getViewPositionY());
            CHECK (card.getBottom() <= viewport.getViewPositionY() + viewport.getViewHeight());
        }
    };
}

TEST_CASE ("Sidechain-capable inserts expose a source button without squeezing narrow rows",
           "[chain][sidechain]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    format.findAllTypesForFile (descriptions, DISHSOAP_NATIVE_DUCK_VST3_PATH);
    REQUIRE (descriptions.size() == 1);
    juce::String error;
    auto instance = format.createInstanceFromDescription (*descriptions[0], 48000, 257, error);
    REQUIRE (instance != nullptr);
    dishsoap::AppSettings settings;
    dishsoap::PluginHost host (settings);
    dishsoap::ProjectModel model;
    auto key = model.addAudioTrack ("Key source");
    auto track = model.addAudioTrack ("Ducked pad");
    auto node = model.addPlugin (track, {}, "Dish Soap Duck");
    dishsoap::PluginChainPanel panel (model, host, track);
    panel.getInstance = [&] (juce::String) { return instance.get(); };
    panel.refreshAvailability();
    panel.setSize (340, panel.preferredHeight());
    auto* row = rowNamed (panel, "Dish Soap Duck");
    REQUIRE (row != nullptr);
    juce::TextButton* selector = nullptr;
    for (auto* child : row->getChildren())
        if (child->getTitle() == "Sidechain input") selector = dynamic_cast<juce::TextButton*> (child);
    REQUIRE (selector != nullptr);
    CHECK (selector->isVisible());
    CHECK_FALSE (selector->getToggleState());
    CHECK (row->getHeight() == 44);
    for (auto* child : row->getChildren())
        if (child != selector && child->isVisible()) CHECK_FALSE (child->getBounds().intersects (selector->getBounds()));
    model.undo.beginNewTransaction ("Set key");
    REQUIRE (model.setPluginSidechain (node, key[dishsoap::ids::id].toString()));
    CHECK (selector->getToggleState());
    CHECK (selector->getTooltip().contains ("Key source"));
    REQUIRE (model.undo.undo());
    CHECK_FALSE (selector->getToggleState());
    panel.setSize (220, panel.preferredHeight());
    CHECK_FALSE (selector->isVisible());
    panel.setSize (340, panel.preferredHeight());
    CHECK (selector->isVisible());
}

TEST_CASE ("Production device chain keeps a fixed grab anchor and one undoable move",
           "[.][mac-chain-workflow]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    REQUIRE (juce::File::isAbsolutePath (juce::SystemStats::getEnvironmentVariable ("CFFIXED_USER_HOME", {})));
    ChainFixture f;
    auto* row = f.row (1);
    REQUIRE (row != nullptr);
    const auto originalTop = row->getY();
    const auto down = f.grab (*row);
    row->mouseDrag (f.event (*row, down.translated (0, 49), down));
    CHECK (row->getY() == originalTop + 49);
    // JUCE reports the original down point relative to the NOW-MOVED card.
    // Re-reading that offset must not accelerate the next 5-pixel movement.
    row->mouseDrag (f.event (*row, down.translated (0, 54), down));
    CHECK (row->getY() == originalTop + 54);
    CHECK (f.chain().isEquivalentTo (f.initial));
    row->mouseUp (f.event (*row, down.translated (0, 54), down));
    CHECK (f.chain().getChild (2)[ids::name].toString() == effectName (2));
    CHECK (f.chain().getChild (3)[ids::name].toString() == effectName (1));
    const auto moved = f.chain().createCopy();
    REQUIRE (f.model.undo.undo());
    CHECK (f.chain().isEquivalentTo (f.initial));
    CHECK_FALSE (f.model.undo.canUndo());
    REQUIRE (f.model.undo.redo());
    CHECK (f.chain().isEquivalentTo (moved));
}

TEST_CASE ("Escape cancels the entire device drag until a new mouse press",
           "[.][mac-chain-workflow]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    REQUIRE (juce::File::isAbsolutePath (juce::SystemStats::getEnvironmentVariable ("CFFIXED_USER_HOME", {})));
    ChainFixture f;
    auto* row = f.row (1);
    REQUIRE (row != nullptr);
    const auto down = f.grab (*row);
    row->mouseDrag (f.event (*row, down.translated (0, 98), down));
    REQUIRE (f.panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    row->mouseDrag (f.event (*row, down.translated (0, 105), down));
    row->mouseUp (f.event (*row, down.translated (0, 105), down));
    CHECK (f.chain().isEquivalentTo (f.initial));
    CHECK_FALSE (f.model.undo.canUndo());

    row = f.row (1); // a later fresh press must still work
    const auto freshDown = f.grab (*row);
    row->mouseDrag (f.event (*row, freshDown.translated (0, 49), freshDown));
    row->mouseUp (f.event (*row, freshDown.translated (0, 49), freshDown));
    CHECK (f.chain().getChild (3)[ids::name].toString() == effectName (1));
}

TEST_CASE ("Long device chains retain every slot and saved state across scrolling and undo",
           "[.][mac-chain-workflow]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    REQUIRE (juce::File::isAbsolutePath (juce::SystemStats::getEnvironmentVariable ("CFFIXED_USER_HOME", {})));
    RestoreDesktop restore;
    for (float scale : { 0.8f, 1.0f, 1.25f, 1.5f })
    {
        CAPTURE (scale);
        restore.desktop.setGlobalScaleFactor (scale);
        ChainFixture f;
        f.panel->setSize (180, f.panel->preferredHeight());
        for (int index : { 1, 6, 12 })
        {
            auto* row = f.row (index);
            REQUIRE (row != nullptr);
            auto* label = dynamic_cast<juce::Label*> (row->getChildComponent (0));
            REQUIRE (label != nullptr);
            CHECK (label->getWidth() >= 52);
            CHECK (label->getRight() <= row->getWidth());
        }
        f.panel->setSize (f.viewport.getMaximumVisibleWidth(), f.panel->preferredHeight());
        // Neither the fixed instrument nor a one-device MIDI bucket can be
        // dragged across slot boundaries into the audio-effects section.
        f.viewport.setViewPosition (0, 0);
        for (const auto& name : { "Instrument", "MIDI first" })
        {
            auto* row = rowNamed (*f.panel, name);
            REQUIRE (row != nullptr);
            const auto down = f.grab (*row);
            row->mouseDrag (f.event (*row, down.translated (0, 400), down));
            row->mouseUp (f.event (*row, down.translated (0, 400), down));
            CHECK (f.track.isEquivalentTo (f.initialTrack));
            CHECK_FALSE (f.model.undo.canUndo());
        }
        for (int from : { 0, 5, 11 })
            for (int to = 0; to < 12; ++to)
            {
                CAPTURE (from, to);
                auto* row = f.row (from + 1);
                REQUIRE (row != nullptr);
                const int bucketTop = f.row (1)->getY();
                f.viewport.setViewPosition (0, row->getY() - 8);
                const auto down = f.grab (*row);
                const auto screenDown = f.panel->localPointToGlobal (down);
                // A click or sub-threshold jitter must not create an undo action.
                row->mouseDrag (f.event (*row, down.translated (0, 2), down));
                row->mouseUp (f.event (*row, down.translated (0, 2), down));
                CHECK (f.track.isEquivalentTo (f.initialTrack));
                CHECK_FALSE (f.model.undo.canUndo());
                if (from == to)
                {
                    f.grab (*row);
                    row->mouseDrag (f.event (*row, down.translated (0, 7), down));
                    row->mouseUp (f.event (*row, down.translated (0, 7), down));
                    CHECK (f.track.isEquivalentTo (f.initialTrack));
                    CHECK_FALSE (f.model.undo.canUndo());
                    continue;
                }

                f.grab (*row);
                row->mouseDrag (f.event (*row, down.translated (0, to > from ? 6 : -6), down));
                const int targetTop = bucketTop + to * 49;
                f.viewport.setViewPosition (0, targetTop - 8);
                const auto target = juce::Point<int> (down.x, targetTop + 18);
                const auto currentDown = f.panel->getLocalPoint (nullptr, screenDown);
                row->mouseDrag (f.event (*row, target, currentDown));
                CHECK (row->getY() == targetTop);
                f.checkVisible (*row);
                CHECK (f.track.isEquivalentTo (f.initialTrack));
                row->mouseUp (f.event (*row, target, currentDown));
                f.checkSingleMove (from, to);
            }
    }
}

TEST_CASE ("Device edge autoscroll follows the pointer and Escape stops its timer",
           "[.][mac-chain-workflow]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    REQUIRE (juce::File::isAbsolutePath (juce::SystemStats::getEnvironmentVariable ("CFFIXED_USER_HOME", {})));
    RestoreDesktop restore;
    for (float scale : { 0.8f, 1.0f, 1.25f, 1.5f })
        for (bool downward : { true, false })
        {
            CAPTURE (scale, downward);
            restore.desktop.setGlobalScaleFactor (scale);
            ChainFixture f;
            const int from = downward ? 0 : 11, to = downward ? 11 : 0;
            auto* row = f.row (from + 1);
            REQUIRE (row != nullptr);
            const int bucketTop = f.row (1)->getY();
            const int targetTop = bucketTop + to * 49;
            f.viewport.setViewPosition (0, downward ? bucketTop - 8 : f.panel->getHeight());
            const auto down = f.grab (*row);
            const auto screenDown = f.panel->localPointToGlobal (down);
            const int initialScroll = f.viewport.getViewPositionY();
            const auto screenEdge = f.viewport.localPointToGlobal (
                juce::Point<int> (20, downward ? f.viewport.getViewHeight() - 2 : 2));
            juce::Desktop::setMousePosition (screenEdge);
            row->mouseDrag (f.event (*row, f.panel->getLocalPoint (nullptr, screenEdge), down));
            // Exercise the actual 30 Hz production Timer + Viewport::autoScroll.
            // Bound the wait, and assert the card remains visible at every tick.
            bool reached = false;
            for (int tick = 0; tick < 100; ++tick)
            {
                pumpTimers();
                f.checkVisible (*row);
                CHECK (f.track.isEquivalentTo (f.initialTrack));
                reached = std::abs (row->getY() - targetTop) < 24;
                if (reached) break;
            }
            REQUIRE (reached);
            CHECK ((downward ? f.viewport.getViewPositionY() > initialScroll
                             : f.viewport.getViewPositionY() < initialScroll));
            const auto currentDown = f.panel->getLocalPoint (nullptr, screenDown);
            row->mouseUp (f.event (*row, f.panel->getLocalPoint (nullptr, screenEdge), currentDown));
            f.checkSingleMove (from, to);

            // Cancel a fresh gesture, leave the pointer at the scrolling edge,
            // and deliver another held-button move before release.
            row = f.row (from + 1);
            f.viewport.setViewPosition (0, downward ? bucketTop - 8 : f.panel->getHeight());
            const auto cancelDown = f.grab (*row);
            row->mouseDrag (f.event (*row, f.panel->getLocalPoint (nullptr, screenEdge), cancelDown));
            REQUIRE (f.panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            const int cancelledScroll = f.viewport.getViewPositionY();
            row->mouseDrag (f.event (*row, f.panel->getLocalPoint (nullptr, screenEdge), cancelDown));
            pumpTimers();
            pumpTimers();
            CHECK (f.viewport.getViewPositionY() == cancelledScroll);
            row->mouseUp (f.event (*row, f.panel->getLocalPoint (nullptr, screenEdge), cancelDown));
            CHECK (f.track.isEquivalentTo (f.initialTrack));
            CHECK_FALSE (f.model.undo.canUndo());
        }
}

TEST_CASE ("Generate the optional full-app long-chain fixture",
           "[.][mac-chain-workflow][chain-app-fixture]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto output = juce::SystemStats::getEnvironmentVariable (
        "DISHSOAP_CHAIN_APP_FIXTURE", {});
    if (output.isEmpty())
        SKIP ("Set DISHSOAP_CHAIN_APP_FIXTURE to generate the disposable project");

    REQUIRE (juce::File::isAbsolutePath (output));
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    format.findAllTypesForFile (descriptions, DISHSOAP_NATIVE_EQ_VST3_PATH);
    REQUIRE (descriptions.size() == 1);

    juce::String error;
    auto instance = format.createInstanceFromDescription (*descriptions[0], 48000.0, 512, error);
    INFO (error.toStdString());
    REQUIRE (instance != nullptr);
    instance->setPlayConfigDetails (2, 2, 48000.0, 512);
    instance->prepareToPlay (48000.0, 512);
    juce::MemoryBlock savedState;
    instance->getStateInformation (savedState);
    instance->releaseResources();
    REQUIRE (savedState.getSize() > 0);

    ProjectModel model;
    model.state.setProperty (ids::name, "Long Chain Drag", nullptr);
    auto track = model.tracks().getChild (0);
    track.setProperty (ids::name, "Long Chain", nullptr);
    const auto xml = descriptions[0]->createXml()->toString();
    for (int i = 1; i <= 12; ++i)
        REQUIRE (model.addPlugin (track, xml, effectName (i), pluginslot::audiofx,
                                  savedState.toBase64Encoding()).isValid());

    const juce::File file (output);
    REQUIRE (file.getParentDirectory().createDirectory());
    REQUIRE (model.saveSnapshotTo (file));
    ProjectModel restored;
    REQUIRE (restored.loadFrom (file));
    auto chain = ProjectModel::getPlugins (restored.tracks().getChild (0));
    REQUIRE (chain.getNumChildren() == 12);
    for (int i = 0; i < chain.getNumChildren(); ++i)
    {
        CHECK (chain.getChild (i)[ids::name].toString() == effectName (i + 1));
        CHECK (chain.getChild (i)[ids::blob].toString() == savedState.toBase64Encoding());
    }
}
