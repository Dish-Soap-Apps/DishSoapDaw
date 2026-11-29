#include <catch2/catch_test_macros.hpp>

#include "hosting/PluginHost.h"
#include "model/ProjectModel.h"
#include "settings/AppSettings.h"
#include "ui/PluginBrowserPanel.h"
#include "ui/TrackInspector.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "HitTargetTestSupport.h"

namespace
{
    // Disposable settings, so the test never reads or writes the user's own.
    struct ScratchSettingsDirectory
    {
        juce::File directory = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                   .getNonexistentChildFile ("dishsoap-devices-panel", {});
        ScratchSettingsDirectory()  { directory.createDirectory(); }
        ~ScratchSettingsDirectory() { directory.deleteRecursively(); }
    };

    // A description for a plug-in that is not installed: enough for a device
    // card to exist, with all of its buttons.
    juce::String absentPluginXml (const juce::String& name)
    {
        juce::PluginDescription description;
        description.name = name;
        description.pluginFormatName = "VST3";
        description.manufacturerName = "Nobody";
        description.fileOrIdentifier = "/nowhere/" + name + ".vst3";
        description.uniqueId = name.hashCode();
        if (auto xml = description.createXml())
            return xml->toString();
        return {};
    }

    // How many showing controls under `root` carry this accessible title.
    int countShowing (const juce::Component& root, const juce::String& title)
    {
        int count = 0;
        for (auto* child : root.getChildren())
        {
            if (! child->isVisible())
                continue;
            if (child->getTitle() == title && ! child->getBounds().isEmpty())
                ++count;
            count += countShowing (*child, title);
        }
        return count;
    }

    void checkEveryTargetIsFullSize (juce::Component& root)
    {
        std::vector<hit_target_test::SmallTarget> small;
        hit_target_test::collectSmallTargets (root, small);
        INFO (hit_target_test::summarise (small));
        CHECK (small.empty());
    }
}

TEST_CASE ("Every Devices panel control is a full-size press target", "[devices-targets]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        ScratchSettingsDirectory scratch;
        dishsoap::AppSettings settings (scratch.directory);
        dishsoap::PluginHost host (settings);
        dishsoap::ProjectModel model;

        const auto audio = model.tracks().getChild (0);
        model.addPlugin (audio, absentPluginXml ("Absent Chorus"), "Absent Chorus", dishsoap::pluginslot::audiofx);
        model.addPlugin (audio, absentPluginXml ("Absent Delay"), "Absent Delay", dishsoap::pluginslot::audiofx);
        const auto midi = model.addMidiTrack ("Keys");

        dishsoap::TrackInspector inspector (model, host, settings);

        // The side panel at its narrowest, its default and its widest.
        struct Size { int width, height; };
        for (const auto size : { Size { 240, 504 }, Size { 288, 664 }, Size { 480, 1000 } })
        {
            CAPTURE (size.width, size.height);
            inspector.setSize (size.width, size.height);

            for (const auto& track : { audio, midi, model.master() })
            {
                INFO (track[dishsoap::ids::name].toString());
                inspector.setTrack (track);
                inspector.resized();
                checkEveryTargetIsFullSize (inspector);
            }

            // The audio track's two devices each show a card with its
            // power and actions buttons, so the walk above really met them.
            inspector.setTrack (audio);
            inspector.resized();
            CHECK (countShowing (inspector, "Device on") == 2);
            CHECK (countShowing (inspector, "Plugin actions") == 2);

            // The plug-in browser, as "+ Effect" opens it inside the panel,
            // with its own way back to the chain.
            inspector.showPluginCatalogue (dishsoap::pluginslot::audiofx);
            inspector.resized();
            CHECK (countShowing (inspector, "Search plugins") == 1);
            CHECK (countShowing (inspector, "Return to Devices chain") == 1);
            checkEveryTargetIsFullSize (inspector);
            inspector.showDeviceChain();
            CHECK (countShowing (inspector, "Search plugins") == 0);
        }

        // The same browser on its own in a wide pane, where its categories
        // become a rail down the left.
        dishsoap::PluginBrowserPanel browser (host, settings);
        browser.setSize (720, 520);
        checkEveryTargetIsFullSize (browser);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
