#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "ui/MixerView.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "ui/MixerResponsiveLayout.h"
#include "HitTargetTestSupport.h"

namespace
{
    juce::Component* findControl (juce::Component& root, const juce::String& title)
    {
        if (root.getTitle() == title)
            return &root;
        for (auto* child : root.getChildren())
            if (auto* found = findControl (*child, title))
                return found;
        return nullptr;
    }
}

TEST_CASE ("Mixer follows whole-document loads and edits only the replacement tracks",
           "[mixer-project-load]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ProjectModel model;
    const auto oldTrack = model.tracks().getChild (0);
    model.setTrackName (oldTrack, "Previous track");
    dishsoap::MixerView mixer (model);
    mixer.setSize (1200, 600);
    REQUIRE (findControl (mixer, "Previous track level") != nullptr);

    dishsoap::ProjectModel replacement;
    const auto percussion = replacement.tracks().getChild (0);
    replacement.setTrackName (percussion, "Percussion");
    replacement.setTrackGainDb (percussion, -3.0f);
    replacement.addMidiTrack ("Bass");
    replacement.addReturnTrack ("Delay return");
    replacement.setMasterGainDb (-6.0f);
    replacement.setNativeModuleEnabled (replacement.master(),
        dishsoap::ProjectModel::NativeModule::limiter, true);
    const juce::TemporaryFile file (".dishsoap");
    REQUIRE (replacement.saveTo (file.getFile()));

    // loadFrom replaces the Tracks and Master containers, not their children
    // one by one. Same IDs on a second load must still rebind to fresh nodes.
    for (int pass = 0; pass < 2; ++pass)
    {
        CAPTURE (pass);
        REQUIRE (model.loadFrom (file.getFile()));
        CHECK (findControl (mixer, "Previous track level") == nullptr);
        REQUIRE (findControl (mixer, "Bass level") != nullptr);
        REQUIRE (findControl (mixer, "Delay return level") != nullptr);
        CHECK (findControl (mixer, "Add effects to Percussion") != nullptr);
        CHECK (findControl (mixer, "Power EQ on Percussion") == nullptr);
        CHECK (findControl (mixer, "Open compressor for Percussion") == nullptr);
        auto* fader = dynamic_cast<juce::Slider*> (findControl (mixer, "Percussion level"));
        REQUIRE (fader != nullptr);
        CHECK (fader->getValue() == Catch::Approx (-3.0));
        fader->setValue (-9.0, juce::sendNotificationSync);
        CHECK (dishsoap::ProjectModel::getTrackGainDb (model.tracks().getChild (0))
               == Catch::Approx (-9.0f));
        CHECK (dishsoap::ProjectModel::getTrackGainDb (oldTrack) == Catch::Approx (0.0f));

        auto* master = dynamic_cast<juce::Slider*> (findControl (mixer, "Master output level"));
        REQUIRE (master != nullptr);
        CHECK (master->getValue() == Catch::Approx (-6.0));
        CHECK (findControl (mixer, "Power EQ on Master") != nullptr);
        auto* limiter = findControl (mixer, "Power limiter on Master");
        REQUIRE (limiter != nullptr);
        CHECK (limiter->getDescription().containsIgnoreCase ("enabled"));
    }

    const auto removed = model.tracks();
    model.state.removeChild (removed, nullptr);
    CHECK (findControl (mixer, "Percussion level") == nullptr);
    CHECK (findControl (mixer, "Bass level") == nullptr);
    CHECK (findControl (mixer, "Delay return level") == nullptr);
}

TEST_CASE ("Mixer power and high-pass buttons show their whole label", "[mixer-labels]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        dishsoap::ProjectModel model;
        const auto track = model.tracks().getChild (0);
        model.setTrackName (track, "Vocal");
        dishsoap::MixerView mixer (model);

        auto fits = [&lookAndFeel] (juce::Component* control)
        {
            auto* button = dynamic_cast<juce::TextButton*> (control);
            REQUIRE (button != nullptr);
            INFO ("\"" << button->getButtonText() << "\" is " << button->getWidth() << " px wide, needs "
                  << lookAndFeel.getTextButtonWidthToFitText (*button, button->getHeight()));
            CHECK (button->getWidth()
                   >= button->getLookAndFeel().getTextButtonWidthToFitText (*button, button->getHeight()));
        };

        for (bool enabled : { false, true })
        for (float cutoff : { 0.0f, 250.0f })
        for (int height : { 300, 700 })   // docked mixer, Mix view
        {
            CAPTURE (enabled, cutoff, height);
            for (auto module : { dishsoap::ProjectModel::NativeModule::eq,
                                 dishsoap::ProjectModel::NativeModule::compressor,
                                 dishsoap::ProjectModel::NativeModule::limiter })
                model.setNativeModuleEnabled (model.master(), module, enabled);
            model.setTrackHighPassHz (track, cutoff);
            mixer.setSize (1200, height);
            mixer.resized();

            for (auto* title : { "Power EQ on Master", "Power compressor on Master",
                                 "Power limiter on Master" })
            {
                INFO (title);
                fits (findControl (mixer, title));
            }
            if (auto* hp = findControl (mixer, "Vocal input high-pass"); hp != nullptr && hp->isVisible())
                fits (hp);
        }
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Every mixer control is a full-size press target at every height", "[mixer-targets]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        // One strip of every kind, with a send, so every control exists.
        dishsoap::ProjectModel model;
        const auto audio = model.tracks().getChild (0);
        model.addMidiTrack ("Keys");
        model.addBusTrack ("Drum bus");
        const auto reverb = model.addReturnTrack ("Reverb");
        model.addFolderTrack ("Folder");
        model.addVcaTrack ("VCA");
        model.addSend (audio, reverb[dishsoap::ids::id].toString());
        model.setTrackPanMode (audio, dishsoap::ProjectModel::TrackPanMode::dual);

        dishsoap::MixerView mixer (model);

        // The dock's body at its shortest, at its default, and the Mix view
        // in the smallest and the default window.
        const int shortestDock = dishsoap::mixer_layout::minimumDockHeight (true)
                               - dishsoap::theme::metrics::dockBar;
        struct Size { int width, height; };
        for (const auto size : { Size { 836, shortestDock }, Size { 1216, 236 },
                                 Size { 836, 504 }, Size { 1216, 664 }, Size { 1600, 1000 } })
        for (bool sections : { true, false })
        {
            CAPTURE (size.width, size.height, sections);
            mixer.setSections (sections, sections);
            mixer.setSize (size.width, size.height);
            mixer.resized();

            std::vector<hit_target_test::SmallTarget> small;
            hit_target_test::collectSmallTargets (mixer, small);
            INFO (hit_target_test::summarise (small));
            CHECK (small.empty());

            // Mute, solo and the fader are there whatever the height.
            for (auto* title : { "Mute Track 1", "Solo Track 1", "Track 1 level", "Track 1 options" })
            {
                INFO (title);
                auto* control = findControl (mixer, title);
                REQUIRE (control != nullptr);
                CHECK (control->isVisible());
            }
        }

        // In the Mix view a strip shows its whole console, and the switches
        // beside the strips take sections away again.
        mixer.setSections (true, true);
        mixer.setSize (1216, 664);
        mixer.resized();
        for (auto* title : { "Record-arm Track 1", "Automation mode on Track 1", "Track 1 left-channel pan",
                             "Track 1 right-channel pan", "Track 1 input trim",
                             "Track 1 output routing", "Add a send from Track 1",
                             "Send level to Reverb" })
        {
            INFO (title);
            auto* control = findControl (mixer, title);
            REQUIRE (control != nullptr);
            CHECK (control->isVisible());
        }

        mixer.setSections (false, false);
        CHECK_FALSE (findControl (mixer, "Send level to Reverb")->isVisible());
        CHECK_FALSE (findControl (mixer, "Track 1 input trim")->isVisible());
        CHECK_FALSE (findControl (mixer, "Track 1 output routing")->isVisible());
        CHECK (findControl (mixer, "Track 1 left-channel pan")->isVisible());

        // Clicking a send power dot must not destroy itself inside its own
        // onClick handler, and Undo/Redo must keep the button title in sync.
        mixer.setSections (true, true);
        mixer.resized();
        auto* sendPower = dynamic_cast<juce::TextButton*> (
            findControl (mixer, "Turn off the send to Reverb"));
        REQUIRE (sendPower != nullptr);
        REQUIRE (sendPower->onClick != nullptr);
        juce::Component::SafePointer<juce::TextButton> safePower (sendPower);
        sendPower->onClick();
        REQUIRE (safePower != nullptr);   // must survive its own click handler
        auto sendNode = dishsoap::ProjectModel::getSends (audio).getChild (0);
        REQUIRE (sendNode.isValid());
        CHECK_FALSE ((bool) sendNode.getProperty (dishsoap::ids::on, true));
        CHECK (safePower->getTitle() == "Turn on the send to Reverb");

        REQUIRE (model.undo.undo());
        REQUIRE (safePower != nullptr);
        CHECK ((bool) sendNode.getProperty (dishsoap::ids::on, true));
        CHECK (safePower->getTitle() == "Turn off the send to Reverb");

        // Switching PFL updates the solo button label between "S" and "P" immediately.
        auto* soloBtn = dynamic_cast<juce::TextButton*> (findControl (mixer, "Solo Track 1"));
        REQUIRE (soloBtn != nullptr);
        CHECK (soloBtn->getButtonText() == "S");
        model.setTrackPfl (audio, true);
        CHECK (soloBtn->getButtonText() == "P");
        model.setTrackPfl (audio, false);
        CHECK (soloBtn->getButtonText() == "S");
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
