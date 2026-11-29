#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include "ui/TransportBar.h"
#include "ui/SegmentedControl.h"
#include "ui/ShellButton.h"
#include "ui/TextFit.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "ui/theme/Tokens.h"
#include "HitTargetTestSupport.h"

namespace
{
    // Every showing text button under `root` whose label is sized by the
    // look-and-feel, segmented-control segments included. Shell buttons draw
    // their own 13 px label and are checked against their own preferred width.
    void collectTextButtons (juce::Component& root, juce::Array<juce::TextButton*>& found)
    {
        for (auto* child : root.getChildren())
        {
            if (! child->isVisible() || child->getBounds().isEmpty())
                continue;
            if (auto* button = dynamic_cast<juce::TextButton*> (child);
                button != nullptr && button->getButtonText().isNotEmpty()
                && dynamic_cast<dishsoap::ShellTextButton*> (child) == nullptr)
                found.add (button);
            collectTextButtons (*child, found);
        }
    }

    // True when the button's own look-and-feel has room for its label at full
    // size: no sideways squeeze, no "...".
    bool labelFits (juce::TextButton& button)
    {
        return button.getWidth()
            >= button.getLookAndFeel().getTextButtonWidthToFitText (button, button.getHeight());
    }
}

TEST_CASE ("Transport buttons fit their labels at every window width", "[transport-layout]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        dishsoap::TransportBar bar;
        for (int dropouts : { 0, 12 })
        for (int signature : { 4, 12 })
        for (int width : { 820, 900, 980, 1100, 1240, 1280, 1330, 1420, 1500, 1600, 1920 })
        {
            INFO ("window width " << width << ", time signature " << signature << "/16, "
                  << dropouts << " dropouts");
            bar.setSize (width, 56);   // MainComponent's kTransportH
            bar.setTimeSig (signature, 16);   // the button re-lays out the bar when its label grows
            // Dropouts lengthen the load readout ("100% A12 D3"), which re-lays out the bar too.
            bar.setEngineLoad (dropouts > 0 ? 1.0f : 0.0f, dropouts, dropouts / 4);

            juce::Array<juce::Component*> shown;
            for (auto* child : bar.getChildren())
                if (child->isVisible() && ! child->getBounds().isEmpty())
                    shown.add (child);

            for (auto* child : shown)
            {
                INFO (child->getTitle() << " " << child->getName() << " at "
                      << child->getBounds().toString());
                CHECK (bar.getLocalBounds().contains (child->getBounds()));

                for (auto* other : shown)
                    if (other != child)
                        CHECK_FALSE (child->getBounds().intersects (other->getBounds()));
            }

            juce::Array<juce::TextButton*> buttons;
            collectTextButtons (bar, buttons);
            for (auto* button : buttons)
            {
                INFO ("label \"" << button->getButtonText() << "\" is " << button->getWidth()
                      << " px wide, needs "
                      << button->getLookAndFeel().getTextButtonWidthToFitText (*button, button->getHeight()));
                CHECK (labelFits (*button));
            }

            for (auto* child : shown)
                if (auto* shell = dynamic_cast<dishsoap::ShellTextButton*> (child))
                {
                    INFO ("shell button \"" << shell->getButtonText() << "\" " << shell->getTitle());
                    CHECK (shell->getWidth() >= dishsoap::theme::metrics::control);
                    if (shell->getButtonText().isNotEmpty())
                        CHECK (shell->getWidth() >= shell->preferredWidth (shell->getHeight()));
                }

            // Nothing a person presses here is under the 36 px minimum.
            std::vector<hit_target_test::SmallTarget> small;
            hit_target_test::collectSmallTargets (bar, small);
            INFO (hit_target_test::summarise (small));
            CHECK (small.empty());
        }
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("The top bar keeps its core at every width and sheds the least needed first", "[transport-layout]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        dishsoap::TransportBar bar;
        bar.setProject ("Night Shift", true, true);

        // What is showing, by accessible title (most controls here are icons or readouts).
        auto titlesShown = [&bar]
        {
            juce::StringArray titles;
            for (auto* child : bar.getChildren())
                if (child->isVisible() && ! child->getBounds().isEmpty())
                    titles.add (child->getTitle().isNotEmpty() ? child->getTitle() : child->getName());
            return titles;
        };
        const juce::StringArray core { "Play or pause", "Stop", "Record", "Metronome",
                                       "Transport position", "Tempo in beats per minute",
                                       "Undo", "Redo" };

        // MainComponent opens at 1280 px, where the bar is 1216 px wide beside the rail.
        bar.setSize (1216, 56);
        const auto standard = titlesShown();
        INFO (standard.joinIntoString (", "));
        for (const auto& title : core)
            CHECK (standard.contains (title));
        for (auto* title : { "Project: Night Shift, edited", "Previous marker", "Next marker",
                             "Time signature", "Audio performance" })
            CHECK (standard.contains (title));

        // The narrowest window (900 px less the rail) still has the whole core.
        bar.setSize (dishsoap::theme::metrics::windowMinWidth - dishsoap::theme::metrics::rail, 56);
        const auto narrow = titlesShown();
        INFO (narrow.joinIntoString (", "));
        for (const auto& title : core)
            CHECK (narrow.contains (title));
        CHECK_FALSE (narrow.contains ("Previous marker"));   // the marker skips go first

        // The way back from the Dumpster only has a place while a clip is playing.
        bar.setSize (1216, 56);
        juce::Array<juce::TextButton*> buttons;
        collectTextButtons (bar, buttons);
        for (auto* button : buttons)
            CHECK (button->getButtonText() != "Back to arrangement");
        bar.setSessionActive (true);
        buttons.clear();
        collectTextButtons (bar, buttons);
        bool backShown = false;
        for (auto* button : buttons)
        {
            backShown = backShown || button->getButtonText() == "Back to arrangement";
            CHECK (labelFits (*button));
        }
        CHECK (backShown);

        // The edit tools are on the timeline's toolbar and Panic is in the Edit
        // menu; neither is a button here any more.
        for (auto* button : buttons)
            for (auto* label : { "Select", "Cut", "Pen", "Erase", "Mute", "Panic", "Tap" })
                CHECK (button->getButtonText() != label);
        bool panicInMenu = false;
        const auto editMenu = bar.buildMenu (1);
        for (juce::PopupMenu::MenuItemIterator item (editMenu, true); item.next();)
            panicInMenu = panicInMenu || item.getItem().text.startsWith ("Panic");
        CHECK (panicInMenu);

        // A longer time signature widens its readout rather than being cut off.
        bar.setTimeSig (4, 4);
        juce::Component* signature = nullptr;
        for (auto* child : bar.getChildren())
            if (child->getTitle().startsWith ("Time signature"))
                signature = child;
        REQUIRE (signature != nullptr);
        const int before = signature->getWidth();
        bar.setTimeSig (12, 16);
        CHECK (signature->getWidth() > before);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Segmented controls can size each segment to its label", "[transport-layout]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::SegmentedControl equal ({ "Select", "Cut", "Mute" });
    dishsoap::SegmentedControl sized ({ "Select", "Cut", "Mute" });
    sized.setSegmentsSizedToLabels (true);

    constexpr int height = 36;
    const int widest = equal.segmentWidthForLabel (0, height);
    CHECK (equal.fittedWidth (height) == 3 * widest);
    CHECK (sized.fittedWidth (height) < equal.fittedWidth (height));

    for (auto* control : { &equal, &sized })
    {
        control->setSize (control->fittedWidth (height), height);
        juce::Array<juce::TextButton*> buttons;
        collectTextButtons (*control, buttons);
        REQUIRE (buttons.size() == 3);
        for (auto* button : buttons)
        {
            INFO (button->getButtonText() << " is " << button->getWidth() << " px wide");
            CHECK (labelFits (*button));
        }
    }

    // Spare room is shared out; the segments still tile the control exactly.
    sized.setSize (sized.fittedWidth (height) + 30, height);
    juce::Array<juce::TextButton*> buttons;
    collectTextButtons (sized, buttons);
    int total = 0;
    for (auto* button : buttons)
    {
        CHECK (labelFits (*button));
        total += button->getWidth();
    }
    CHECK (total == sized.getWidth());
}

TEST_CASE ("Combo boxes sized by text_fit show their longest item whole", "[transport-layout]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        juce::ComboBox box;
        for (auto* item : { "No scale", "Major", "Mixolydian", "Pentatonic" })
            box.addItem (item, box.getNumItems() + 1);

        for (int height : { 22, 26 })
        {
            box.setSize (dishsoap::text_fit::comboBoxWidth (box, height), height);
            for (int id = 1; id <= box.getNumItems(); ++id)
            {
                box.setSelectedId (id, juce::dontSendNotification);
                auto* label = dynamic_cast<juce::Label*> (box.getChildComponent (0));
                REQUIRE (label != nullptr);
                const auto font = lookAndFeel.getLabelFont (*label);
                const auto room = lookAndFeel.getLabelBorderSize (*label)
                                      .subtractedFrom (label->getLocalBounds()).getWidth();
                const auto need = juce::GlyphArrangement::getStringWidth (font, label->getText());
                INFO ("\"" << label->getText() << "\" at height " << height << " needs " << need
                      << " px, has " << room);
                CHECK (std::ceil (need) <= (float) room);
            }
        }
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("The load readout's colour depends only on what it shows", "[transport-layout]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        dishsoap::TransportBar bar;
        bar.setSize (1280, 56);

        juce::TextButton* readout = nullptr;
        for (auto* child : bar.getChildren())
            if (child->getTitle() == "Audio performance")
                readout = dynamic_cast<juce::TextButton*> (child);
        REQUIRE (readout != nullptr);

        auto colour = [readout] { return readout->findColour (juce::TextButton::textColourOffId); };

        // "0%" at startup used to keep the look-and-feel's bright text until
        // the load first moved, then dimmed for good, so the same reading
        // looked different depending on whether startup had blipped the load.
        REQUIRE (readout->getButtonText() == "0%");
        const auto atStartup = colour();

        bar.setEngineLoad (0.03f, 0, 0);   // "3%"
        const auto lightLoad = colour();
        bar.setEngineLoad (0.0f, 0, 0);    // back to "0%"
        CHECK (readout->getButtonText() == "0%");
        CHECK (colour() == atStartup);
        CHECK (lightLoad == atStartup);

        // Heavier load still warns.
        bar.setEngineLoad (0.8f, 0, 0);
        CHECK (colour() != atStartup);
        bar.setEngineLoad (0.0f, 0, 0);
        CHECK (colour() == atStartup);

        // A theme switch re-skins "0%" at once, without waiting for the load
        // to move.
        dishsoap::theme::applyTheme (dishsoap::theme::ThemeId::paper);
        bar.sendLookAndFeelChange();
        CHECK (colour() == dishsoap::theme::colour::dim);
        CHECK (colour() != atStartup);
        dishsoap::theme::applyTheme (dishsoap::theme::ThemeId::graphite);
        bar.sendLookAndFeelChange();
        CHECK (colour() == atStartup);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("The press-target walker reports what is under the 36 px minimum", "[transport-layout][hit-targets]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        // The walker itself must work: a 20 px button is reported, a 36 px one is not.
        juce::Component host;
        juce::TextButton tiny ("tiny"), fine ("fine");
        host.addAndMakeVisible (tiny);
        host.addAndMakeVisible (fine);
        tiny.setBounds (0, 0, 20, 20);
        fine.setBounds (40, 0, 36, 36);
        std::vector<hit_target_test::SmallTarget> found;
        hit_target_test::collectSmallTargets (host, found);
        REQUIRE (found.size() == 1);
        CHECK (found.front().what == "tiny");
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
