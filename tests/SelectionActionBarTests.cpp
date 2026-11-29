#include <catch2/catch_test_macros.hpp>
#include "ui/SelectionActionBar.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "ui/theme/Tokens.h"
#include "HitTargetTestSupport.h"

namespace
{
    juce::Array<juce::Component*> shownChildren (juce::Component& root)
    {
        juce::Array<juce::Component*> shown;
        for (auto* child : root.getChildren())
            if (child->isVisible() && ! child->getBounds().isEmpty())
                shown.add (child);
        return shown;
    }
}

TEST_CASE ("The selection bar's actions are full-size and fit a tablet's timeline", "[selection-bar][hit-targets]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        namespace m = dishsoap::theme::metrics;
        dishsoap::SelectionActionBar bar;

        // A tablet at 125% has a 944 px window: 880 px of timeline beside the rail.
        const int tabletTimeline = 944 - m::rail;

        for (const auto* name : { "Riff", "Verse take 2", "A very long clip name that will not fit in any bar at all" })
        for (int count : { 1, 4 })
        {
            INFO ("clip \"" << name << "\", " << count << " selected");
            bar.showClip (name, count, true, false);
            CHECK (bar.preferredWidth() <= tabletTimeline - 2 * dishsoap::theme::space::lg);

            for (int width : { bar.preferredWidth(), 480 })
            {
                bar.setSize (width, dishsoap::SelectionActionBar::height);
                const auto shown = shownChildren (bar);
                CHECK (shown.size() == 7);   // Edit, Split, Duplicate, Mute, Delete, More, Deselect

                std::vector<hit_target_test::SmallTarget> small;
                hit_target_test::collectSmallTargets (bar, small);
                INFO (hit_target_test::summarise (small));
                CHECK (small.empty());

                for (auto* child : shown)
                {
                    INFO (child->getTitle() << " at " << child->getBounds().toString() << ", bar " << width);
                    CHECK (bar.getLocalBounds().contains (child->getBounds()));
                    for (auto* other : shown)
                        if (other != child)
                            CHECK_FALSE (child->getBounds().intersects (other->getBounds()));
                }
            }
        }

        // Split says why it is unavailable instead of silently doing nothing.
        bar.showClip ("Riff", 1, false, true);
        for (auto* child : shownChildren (bar))
            if (auto* button = dynamic_cast<juce::Button*> (child))
            {
                if (button->getButtonText() == "Split")
                    CHECK_FALSE (button->isEnabled());
                if (button->getTitle() == "Mute clip")
                    CHECK (button->getToggleState());
            }

        // A time range has one action, which is also how it is dismissed.
        bar.showTimeRange ("Time range 1.50 - 4.75 s");
        bar.setSize (bar.preferredWidth(), dishsoap::SelectionActionBar::height);
        const auto shown = shownChildren (bar);
        REQUIRE (shown.size() == 1);
        CHECK (dynamic_cast<juce::Button*> (shown[0])->getButtonText() == "Clear");
        CHECK (shown[0]->getHeight() >= m::control);

        // Presses are reported, not acted on here.
        int cleared = 0;
        bar.onClearRange = [&cleared] { ++cleared; };
        dynamic_cast<juce::Button*> (shown[0])->triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        CHECK (cleared == 1);

        // Notes in the piano roll get Velocity beside Duplicate, Delete and
        // More; an editor with no note menu shows neither Velocity nor More.
        for (bool hasMenu : { true, false })
        {
            INFO ("notes, " << (hasMenu ? "with" : "without") << " a menu");
            bar.showNotes (4, hasMenu);
            CHECK (bar.preferredWidth() <= tabletTimeline - 2 * dishsoap::theme::space::lg);
            bar.setSize (bar.preferredWidth(), dishsoap::SelectionActionBar::height);
            juce::Button* velocity = nullptr;
            const auto notesShown = shownChildren (bar);
            for (auto* child : notesShown)
                if (auto* button = dynamic_cast<juce::Button*> (child); button != nullptr
                        && button->getButtonText() == "Velocity")
                    velocity = button;
            CHECK (notesShown.size() == (hasMenu ? 5 : 3));
            CHECK ((velocity != nullptr) == hasMenu);

            std::vector<hit_target_test::SmallTarget> small;
            hit_target_test::collectSmallTargets (bar, small);
            INFO (hit_target_test::summarise (small));
            CHECK (small.empty());

            if (velocity != nullptr)
            {
                CHECK (&bar.velocityAnchor() == velocity);
                int asked = 0;
                bar.onVelocity = [&asked] { ++asked; };
                velocity->triggerClick();
                juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
                CHECK (asked == 1);
            }
        }
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
