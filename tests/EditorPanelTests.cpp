#include <catch2/catch_test_macros.hpp>
#include <map>
#include "model/ProjectModel.h"
#include "ui/EditorPanel.h"
#include "ui/SegmentedControl.h"
#include "ui/theme/DishSoapLookAndFeel.h"
#include "HitTargetTestSupport.h"

namespace
{
    juce::TextButton* findButton (juce::Component& root, const juce::String& text)
    {
        for (auto* child : root.getChildren())
            if (auto* button = dynamic_cast<juce::TextButton*> (child);
                button != nullptr && button->getButtonText().startsWith (text))
                return button;
        return nullptr;
    }

    bool showing (juce::Component* component)
    {
        return component != nullptr && component->isVisible() && ! component->getBounds().isEmpty();
    }

    // The toolbar's rows: its showing buttons, menus and segmented controls,
    // left to right, keyed by row. Close and More sit at the right edge on
    // their own, so they are left out.
    std::map<int, juce::Array<juce::Component*>> toolbarRows (juce::Component& panel)
    {
        std::map<int, juce::Array<juce::Component*>> rows;
        for (auto* child : panel.getChildren())
        {
            const bool control = dynamic_cast<juce::Button*> (child) != nullptr
                              || dynamic_cast<juce::ComboBox*> (child) != nullptr
                              || dynamic_cast<dishsoap::SegmentedControl*> (child) != nullptr;
            if (! control || ! showing (child))
                continue;
            if (auto* button = dynamic_cast<juce::Button*> (child);
                button != nullptr && (button->getButtonText() == "Close"
                                      || button->getTitle() == "More MIDI tools"))
                continue;
            rows[child->getY()].add (child);
        }
        for (auto& [y, row] : rows)
            std::sort (row.begin(), row.end(),
                       [] (auto* a, auto* b) { return a->getX() < b->getX(); });
        return rows;
    }

    // The toolbar's controls that are smaller than a full-size press target.
    // The on-screen piano keyboard is an instrument, not a control, and the
    // editors paint their own notes, so neither is walked.
    juce::String smallToolbarTargets (juce::Component& panel)
    {
        std::vector<hit_target_test::SmallTarget> small;
        for (auto* child : panel.getChildren())
        {
            if (! showing (child) || dynamic_cast<juce::MidiKeyboardComponent*> (child) != nullptr)
                continue;
            if (hit_target_test::isPressable (*child))
            {
                if (child->getWidth() < dishsoap::theme::metrics::control
                    || child->getHeight() < dishsoap::theme::metrics::control)
                    small.push_back ({ hit_target_test::describe (*child), child->getWidth(), child->getHeight() });
            }
            else
                hit_target_test::collectSmallTargets (*child, small);
        }
        return hit_target_test::summarise (small);
    }

    // Neighbouring controls sit in adjacent slots, 2 px inside each: a wider
    // gap is a slot kept for a control that isn't shown.
    void checkNoGaps (juce::Component& panel, const juce::String& state)
    {
        for (int width : { 560, 760, 980, 1240, 1600 })
        {
            panel.setSize (width, 420);
            INFO (state << " at " << width << " px");
            CHECK (smallToolbarTargets (panel) == juce::String());
            for (const auto& [y, row] : toolbarRows (panel))
                for (int i = 1; i < row.size(); ++i)
                {
                    INFO ("row at y " << y << ": " << row[i - 1]->getBounds().toString()
                          << " then " << row[i]->getBounds().toString());
                    CHECK (row[i]->getX() - row[i - 1]->getRight() <= 4);
                }
        }
    }
}

TEST_CASE ("The MIDI editor toolbar leaves no gaps for hidden controls", "[editor-toolbar]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::DishSoapLookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    {
        dishsoap::ProjectModel model;
        juce::MidiKeyboardState keys;
        dishsoap::EditorPanel panel (model, keys);
        panel.setSize (1240, 420);

        auto* chord = findButton (panel, "Chord");
        auto* octUp = findButton (panel, "Oct+");
        auto* chain = findButton (panel, "Chain");
        REQUIRE (chord != nullptr);
        REQUIRE (octUp != nullptr);
        REQUIRE (chain != nullptr);

        // Before any clip opens, the toolbar is the piano roll's "no clip"
        // one: no generators, and none of the drum grid's pattern controls.
        CHECK_FALSE (chord->isVisible());
        CHECK_FALSE (chain->isVisible());
        checkNoGaps (panel, "no clip opened yet");

        auto track = model.addMidiTrack ("Lead");
        auto clip = model.addClip (track, model.addMidiSource(), 0.0, 2.0, "Lead clip");
        panel.setClips (clip, { clip });
        CHECK (showing (chord));
        CHECK (showing (octUp));
        checkNoGaps (panel, "piano roll");

        model.setEditorMode (track, "drum");   // hides Oct-/Oct+, shows the pattern controls
        CHECK_FALSE (octUp->isVisible());
        CHECK (chain->isVisible());
        checkNoGaps (panel, "drum grid");

        model.setEditorMode (track, "piano");
        // Narrow toolbar width: Scale Root and Scale Mode ComboBoxes stay visible
        // (rank 0) rather than vanishing into a button-only overflow menu.
        panel.setSize (520, 420);
        int visibleBoxes = 0;
        for (int i = 0; i < panel.getNumChildComponents(); ++i)
            if (auto* box = dynamic_cast<juce::ComboBox*> (panel.getChildComponent (i)))
                if (box->isVisible() && ! box->getBounds().isEmpty())
                    ++visibleBoxes;
        CHECK (visibleBoxes >= 3);   // grid + scale root + scale mode

        panel.setClips ({}, {});   // closing the clip hides Chord, Melody and Arp
        CHECK_FALSE (chord->isVisible());
        checkNoGaps (panel, "clip closed");
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
