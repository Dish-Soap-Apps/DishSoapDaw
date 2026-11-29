#include <catch2/catch_test_macros.hpp>
#include "ui/TimelineToolbar.h"
#include "ui/ShellButton.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "ui/theme/Tokens.h"
#include "HitTargetTestSupport.h"

TEST_CASE ("Timeline toolbar controls are full-size press targets at every width", "[timeline-toolbar][hit-targets]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        namespace m = dishsoap::theme::metrics;

        // Stand-ins for the timeline's own snap and follow controls.
        juce::ComboBox snap;
        snap.setTitle ("Snap");
        dishsoap::ShellTextButton follow ("Follow");
        dishsoap::TimelineToolbar toolbar (snap, follow);

        // From the narrowest window (900 px less the rail) up to a wide one.
        for (int width : { m::windowMinWidth - m::rail, 880, 1088, 1376, 1856 })
        {
            INFO ("toolbar width " << width);
            toolbar.setSize (width, m::toolbar);

            std::vector<hit_target_test::SmallTarget> small;
            hit_target_test::collectSmallTargets (toolbar, small);
            INFO (hit_target_test::summarise (small));
            CHECK (small.empty());

            juce::Array<juce::Component*> shown;
            for (auto* child : toolbar.getChildren())
                if (child->isVisible() && ! child->getBounds().isEmpty())
                    shown.add (child);
            CHECK (shown.size() == 6);   // tools, snap, follow, more, zoom out, zoom in

            for (auto* child : shown)
            {
                INFO (child->getTitle() << " at " << child->getBounds().toString());
                CHECK (toolbar.getLocalBounds().contains (child->getBounds()));
                CHECK (child->getHeight() == m::control);
                for (auto* other : shown)
                    if (other != child)
                        CHECK_FALSE (child->getBounds().intersects (other->getBounds()));
            }
        }

        // The More button names a drag mode that is not the usual one, and
        // still fits beside the others in the narrowest window.
        toolbar.setModeSummary ("Range + Stretch");
        toolbar.setSize (m::windowMinWidth - m::rail, m::toolbar);
        CHECK (toolbar.getLocalBounds().contains (toolbar.moreAnchor().getBounds()));
        CHECK (toolbar.moreAnchor().getWidth() >= m::control);
        for (auto* child : toolbar.getChildren())
            if (child != &toolbar.moreAnchor() && child->isVisible())
                CHECK_FALSE (child->getBounds().intersects (toolbar.moreAnchor().getBounds()));
        bool moreAsked = false;
        toolbar.onMore = [&moreAsked] { moreAsked = true; };
        dynamic_cast<juce::Button&> (toolbar.moreAnchor()).onClick();
        CHECK (moreAsked);
        toolbar.setModeSummary ({});

        // The tool buttons report the tool they are asked for.
        int asked = -1;
        toolbar.onToolChange = [&asked] (int index) { asked = index; };
        toolbar.setToolIndex (3);
        CHECK (asked == -1);   // being told is not the same as being pressed
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Shell buttons are never narrower than they are tall", "[timeline-toolbar][hit-targets]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ShellTextButton iconOnly, labelled ("Follow");
    iconOnly.setIcon (juce::Drawable::parseSVGPath ("M5 12h14"));
    CHECK (iconOnly.preferredWidth() >= dishsoap::theme::metrics::control);
    CHECK (labelled.preferredWidth() > iconOnly.preferredWidth());
    // Asked for a shorter button, it still does not go below that height in width.
    CHECK (iconOnly.preferredWidth (28) >= 28);
}
