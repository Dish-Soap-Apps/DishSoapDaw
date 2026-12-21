#include <catch2/catch_test_macros.hpp>

#include "model/ProjectModel.h"
#include "ui/CommandPalette.h"
#include "ui/FloatingWindow.h"
#include "ui/LauncherPanel.h"
#include "ui/SettingsPanel.h"
#include "engine/PlaybackEngine.h"
#include "settings/AppSettings.h"
#include "ui/StartCards.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "HitTargetTestSupport.h"

// The smaller surfaces of the shell: the Dumpster, floating windows, the
// command palette and the first-run cards. Each is laid out and walked for
// controls smaller than a full-size press target.
namespace
{
    void checkEveryTargetIsFullSize (juce::Component& root)
    {
        std::vector<hit_target_test::SmallTarget> small;
        hit_target_test::collectSmallTargets (root, small);
        INFO (hit_target_test::summarise (small));
        CHECK (small.empty());
    }

    juce::Button* buttonTitled (juce::Component& root, const juce::String& titleOrText)
    {
        for (auto* child : root.getChildren())
        {
            if (auto* button = dynamic_cast<juce::Button*> (child);
                button != nullptr && (button->getTitle() == titleOrText || button->getButtonText() == titleOrText))
                return button;
            if (auto* found = buttonTitled (*child, titleOrText))
                return found;
        }
        return nullptr;
    }
}

TEST_CASE ("The Dumpster's toolbar acts on the selected cell with full-size buttons", "[shell-surfaces]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        dishsoap::ProjectModel model;
        const auto midi = model.addMidiTrack ("Keys");
        // One loaded cell, so the grid has its columns.
        model.addLauncherSlotRaw (midi[dishsoap::ids::id], 0, model.addMidiSource(), "Riff", 4);

        dishsoap::LauncherPanel panel (model);
        for (int width : { 836, 1216 })
        {
            CAPTURE (width);
            panel.setSize (width, 252);
            checkEveryTargetIsFullSize (panel);
        }

        // Nothing is selected yet, so the cell buttons have nothing to act on.
        auto* newClip = buttonTitled (panel, "New clip");
        auto* edit    = buttonTitled (panel, "Edit");
        auto* more    = buttonTitled (panel, "More cell actions");
        REQUIRE (newClip != nullptr);
        REQUIRE (edit != nullptr);
        REQUIRE (more != nullptr);
        CHECK (newClip->isVisible());
        CHECK_FALSE (newClip->isEnabled());
        CHECK_FALSE (edit->isEnabled());
        CHECK_FALSE (more->isEnabled());

        // Selecting the rightmost column, deleting that track, and pressing
        // Return must clamp the selection rather than indexing out of bounds.
        CHECK (panel.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
        CHECK (panel.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
        model.removeTrack (midi);
        CHECK (panel.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Floating windows, the command palette and the first-run cards have full-size targets",
           "[shell-surfaces]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        // A floating window's close button, with the palette as its content.
        std::vector<dishsoap::CommandPalette::Entry> entries;
        for (int i = 0; i < 30; ++i)
            entries.push_back ({ "File", "Command " + juce::String (i), i + 1 });
        dishsoap::FloatingWindow window ("Commands",
                                         std::make_unique<dishsoap::CommandPalette> (std::move (entries)));
        window.setSize (520, 452 + dishsoap::FloatingWindow::kTitleH);
        checkEveryTargetIsFullSize (window);
        auto* close = buttonTitled (window, "Close window");
        REQUIRE (close != nullptr);
        CHECK (close->getWidth() >= dishsoap::theme::metrics::control);
        CHECK (close->getHeight() >= dishsoap::theme::metrics::control);

        // The first-run cards: four across where there is room, then two, then one.
        CHECK (dishsoap::StartCards::columnsFor (880) == 4);
        CHECK (dishsoap::StartCards::columnsFor (590) == 2);
        CHECK (dishsoap::StartCards::columnsFor (300) == 1);
        // Two rows of cards fit the lanes of the default window with the side
        // panel open (about 590 x 198), which is what a first run sees.
        CHECK (dishsoap::StartCards::heightFor (590) <= 198);

        dishsoap::StartCards cards;
        juce::String chosen;
        bool dismissed = false;
        cards.onChoose = [&chosen] (juce::String id) { chosen = id; };
        cards.onDismiss = [&dismissed] { dismissed = true; };
        for (int width : { 300, 590, 880 })
        {
            CAPTURE (width);
            cards.setSize (width, dishsoap::StartCards::heightFor (width));
            checkEveryTargetIsFullSize (cards);
            for (auto* child : cards.getChildren())
                CHECK (cards.getLocalBounds().contains (child->getBounds()));
        }
        auto* band = buttonTitled (cards, "Start with Band / recording");
        REQUIRE (band != nullptr);
        band->onClick();
        CHECK (chosen == "band");
        auto* keep = buttonTitled (cards, "Keep this empty project");
        REQUIRE (keep != nullptr);
        keep->onClick();
        CHECK (dismissed);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Every Settings page has full-size targets", "[shell-surfaces]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        // Disposable settings and no audio device: the pages only need to lay out.
        const auto scratch = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getNonexistentChildFile ("dishsoap-settings-pages", {});
        scratch.createDirectory();
        {
            dishsoap::AppSettings settings (scratch);
            juce::AudioDeviceManager devices;
            dishsoap::PlaybackEngine engine;
            dishsoap::SettingsPanel panel (devices, engine, settings, (int) dishsoap::theme::ThemeId::graphite);
            panel.setSize (660, 520);

            for (auto* page : { "Audio", "Appearance", "General", "Folders" })
            {
                INFO (page << " settings");
                auto* nav = buttonTitled (panel, juce::String (page) + " settings");
                REQUIRE (nav != nullptr);
                nav->onClick();
                panel.resized();
                checkEveryTargetIsFullSize (panel);
            }
        }
        scratch.deleteRecursively();

        // An Interface scale is offered only where the smallest window fits.
        CHECK (dishsoap::SettingsPanel::interfaceScaleFits (1.0, 1280.0f, 720.0f));
        CHECK (dishsoap::SettingsPanel::interfaceScaleFits (1.25, 1280.0f, 720.0f));
        CHECK_FALSE (dishsoap::SettingsPanel::interfaceScaleFits (1.5, 1280.0f, 720.0f));
        CHECK (dishsoap::SettingsPanel::interfaceScaleFits (1.5, 1920.0f, 1080.0f));
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Prompts grow their text fields and menus to full size", "[shell-surfaces]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        // A stand-in laid out the way JUCE lays out an alert window: a 22 px
        // menu and a 22 px text field in 50 px slots, then the buttons.
        juce::Component prompt;
        juce::ComboBox menu;
        juce::TextEditor field;
        juce::TextButton add ("Add"), cancel ("Cancel");
        prompt.setBounds (100, 100, 360, 220);
        for (auto* child : std::initializer_list<juce::Component*> { &menu, &field, &add, &cancel })
            prompt.addAndMakeVisible (child);
        menu.setBounds (36, 60, 288, 22);
        field.setBounds (36, 110, 288, 22);
        add.setBounds (110, 170, 60, 36);
        cancel.setBounds (190, 170, 70, 36);
        const auto centreBefore = prompt.getBounds().getCentre();

        dishsoap::DishSoapLookAndFeel::enlargePromptFields (prompt);

        CHECK (menu.getHeight() == dishsoap::theme::metrics::control);
        CHECK (field.getHeight() == dishsoap::theme::metrics::control);
        CHECK (prompt.getHeight() == 220 + 2 * (dishsoap::theme::metrics::control - 22));
        CHECK (prompt.getBounds().getCentre() == centreBefore);
        // The field keeps its distance from the menu; the buttons keep theirs from the field.
        CHECK (field.getY() - menu.getBottom() == 110 - 82);
        CHECK (add.getY() - field.getBottom() == 170 - 132);
        for (auto* child : prompt.getChildren())
            CHECK (prompt.getLocalBounds().contains (child->getBounds()));
        checkEveryTargetIsFullSize (prompt);

        // Doing it again changes nothing.
        const auto after = prompt.getBounds();
        dishsoap::DishSoapLookAndFeel::enlargePromptFields (prompt);
        CHECK (prompt.getBounds() == after);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("LauncherPanel cellForScreen rejects negative and out-of-viewport coordinates",
           "[shell-surfaces][launcher]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ProjectModel model;
    dishsoap::LauncherPanel panel (model);
    panel.setBounds (0, 0, 480, 320);

    juce::String trackId;
    int scene = -1;
    // Points outside or left/above the launcher grid must never map to cell (0, 0).
    CHECK_FALSE (panel.cellForScreen (panel.localPointToGlobal (juce::Point<int> (-10, 10)),
                                      "audio", trackId, scene));
    CHECK_FALSE (panel.cellForScreen (panel.localPointToGlobal (juce::Point<int> (10, -10)),
                                      "audio", trackId, scene));
    CHECK_FALSE (panel.cellForScreen (panel.localPointToGlobal (juce::Point<int> (500, 10)),
                                      "audio", trackId, scene));
}
