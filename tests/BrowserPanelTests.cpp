#include <catch2/catch_test_macros.hpp>
#include "settings/AppSettings.h"
#include "ui/BrowserPanel.h"
#include "ui/TextFit.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "ui/ShellButton.h"
#include "ui/theme/Metrics.h"
#include "HitTargetTestSupport.h"

namespace
{
    // Every showing text button under `root`, segmented-control segments
    // included.
    void collectTextButtons (juce::Component& root, juce::Array<juce::TextButton*>& found)
    {
        for (auto* child : root.getChildren())
        {
            if (! child->isVisible() || child->getBounds().isEmpty())
                continue;
            if (auto* button = dynamic_cast<juce::TextButton*> (child);
                button != nullptr && button->getButtonText().isNotEmpty())
                found.add (button);
            collectTextButtons (*child, found);
        }
    }

    juce::TextButton* findButton (juce::Component& root, const juce::String& text)
    {
        for (auto* child : root.getChildren())
            if (auto* button = dynamic_cast<juce::TextButton*> (child);
                button != nullptr && button->getButtonText() == text)
                return button;
        return nullptr;
    }

    // True when the button's own look-and-feel has room for its label at full
    // size: no sideways squeeze, no "...".
    bool labelFits (juce::TextButton& button)
    {
        // A shell button draws its own label and knows the room it needs.
        if (auto* shell = dynamic_cast<dishsoap::ShellTextButton*> (&button))
            return shell->getWidth() >= shell->preferredWidth (shell->getHeight());
        return button.getWidth()
            >= button.getLookAndFeel().getTextButtonWidthToFitText (button, button.getHeight());
    }

    // Disposable settings, so the test never reads or writes the user's own.
    struct ScratchSettingsDirectory
    {
        juce::File directory = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                   .getNonexistentChildFile ("dishsoap-browser-layout", {});
        ScratchSettingsDirectory()  { directory.createDirectory(); }
        ~ScratchSettingsDirectory() { directory.deleteRecursively(); }
    };
}

TEST_CASE ("Sounds browser labels fit from the narrowest column up", "[browser-layout]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        ScratchSettingsDirectory scratch;
        dishsoap::AppSettings settings (scratch.directory);
        dishsoap::BrowserPanel panel (settings, "*.wav;*.aif;*.aiff;*.flac");

        auto* home  = findButton (panel, "Home");
        auto* sub   = findButton (panel, "Sub");
        auto* pin   = findButton (panel, "Pin");
        auto* saved = findButton (panel, "Saved");
        REQUIRE (home != nullptr);
        REQUIRE (sub != nullptr);
        REQUIRE (pin != nullptr);
        REQUIRE (saved != nullptr);

        juce::Label* folderName = nullptr;
        for (auto* child : panel.getChildren())
            if (auto* label = dynamic_cast<juce::Label*> (child); label != nullptr && folderName == nullptr)
                folderName = label;   // the folder name is the panel's first label
        REQUIRE (folderName != nullptr);

        // From the narrowest the side panel gets (theme::metrics::sidePanelMin)
        // to the widest.
        for (int width : { dishsoap::theme::metrics::sidePanelMin, 250, 268, 269, 288, 320, 400,
                           dishsoap::theme::metrics::sidePanelMax })
        {
            INFO ("column width " << width);
            panel.setSize (width, 600);

            // Every control is a full-size press target at every width.
            std::vector<hit_target_test::SmallTarget> small;
            hit_target_test::collectSmallTargets (panel, small);
            INFO (hit_target_test::summarise (small));
            CHECK (small.empty());

            // Pin and Saved change their labels in place, without a new layout.
            auto checkEveryLabel = [] (juce::TextButton& button, std::initializer_list<juce::String> labels)
            {
                for (const auto& label : labels)
                {
                    button.setButtonText (label);
                    INFO ("\"" << label << "\" is " << button.getWidth() << " px wide");
                    CHECK (labelFits (button));
                }
                button.setButtonText (*labels.begin());
            };
            checkEveryLabel (*pin, { "Pin", "Unpin" });
            checkEveryLabel (*saved, { "Saved", juce::String::fromUTF8 ("Saved \xe2\x80\xa2") });

            juce::Array<juce::TextButton*> buttons;
            collectTextButtons (panel, buttons);
            for (auto* button : buttons)
            {
                INFO ("\"" << button->getButtonText() << "\" is " << button->getWidth() << " px wide");
                CHECK (labelFits (*button));
            }

            // The folder name always has readable room, and the folder row's
            // pieces stay inside the panel without overlapping.
            CHECK (folderName->getWidth() >= 64);
            const juce::Component* folderRow[] { folderName, home, sub, pin, saved };
            for (auto* piece : folderRow)
            {
                INFO (piece->getName() << " at " << piece->getBounds().toString());
                CHECK (panel.getLocalBounds().contains (piece->getBounds()));
                for (auto* other : folderRow)
                    if (other != piece)
                        CHECK_FALSE (piece->getBounds().intersects (other->getBounds()));
            }

            for (auto* child : panel.getChildren())
                if (auto* box = dynamic_cast<juce::ComboBox*> (child); box != nullptr && box->isVisible())
                {
                    INFO ("combo box " << box->getWidth() << " px wide");
                    CHECK (box->getWidth() >= dishsoap::text_fit::comboBoxWidth (*box, box->getHeight()));
                }
        }
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
