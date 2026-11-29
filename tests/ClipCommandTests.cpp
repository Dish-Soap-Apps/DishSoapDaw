#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <set>
#include "ui/TimelineView.h"

// The clip menu's items and what each one does, pinned by command id. The
// right-click menu, the selection bar and the command palette all go through
// TimelineView::performClipCommand, so this is what keeps them in step.
namespace
{
    struct MenuEntry { juce::String text; bool enabled = false, ticked = false; };

    std::map<int, MenuEntry> itemsIn (const juce::PopupMenu& menu)
    {
        std::map<int, MenuEntry> found;
        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
        {
            const auto& item = it.getItem();
            if (item.itemID != 0)
                found[item.itemID] = { item.text, item.isEnabled, item.isTicked };
        }
        return found;
    }
}

TEST_CASE ("Clip commands do what their menu items say", "[clip-commands]")
{
    using dishsoap::ProjectModel;
    using View = dishsoap::TimelineView;

    juce::ScopedJuceInitialiser_GUI initialise;
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    auto clip = model.addClip (track, model.addMidiSource(), 0.0, 4.0, "Riff");
    View timeline (model);
    timeline.setSize (1000, 600);
    auto clipCount = [&track] { return track.getChildWithName (dishsoap::ids::Clips).getNumChildren(); };
    REQUIRE (clipCount() == 1);

    SECTION ("the menu keeps its commands and their ids")
    {
        const auto items = itemsIn (timeline.buildClipMenu (clip));
        for (int id : { 1, 2, 3, 4, 5, 6, 7, 30, 31, 32, 33, 34, 36, 10, 11, 12, 20, 25, 40, 41, 48 })
        {
            INFO ("command " << id);
            CHECK (items.count (id) == 1);
        }
        CHECK (items.at (View::clipRename).text == "Rename...");
        CHECK (items.at (View::clipMute).text == "Mute clip");
        CHECK (items.at (View::clipDelete).text == "Delete");
        CHECK (items.at (View::clipSplitAtPlayhead).text == "Split at playhead");
        // Audio-only commands are offered but unavailable on a MIDI clip.
        CHECK_FALSE (items.at (33).enabled);   // Strip silence
        CHECK (items.count (8) == 0);          // Follow tempo: audio clips only
    }

    SECTION ("split needs the playhead inside the clip")
    {
        timeline.setPlayheadSeconds (0.0);
        CHECK_FALSE (timeline.canSplitClipAtPlayhead (clip));
        CHECK_FALSE (itemsIn (timeline.buildClipMenu (clip)).at (View::clipSplitAtPlayhead).enabled);

        timeline.setPlayheadSeconds (1.5);
        CHECK (timeline.canSplitClipAtPlayhead (clip));
        CHECK (itemsIn (timeline.buildClipMenu (clip)).at (View::clipSplitAtPlayhead).enabled);

        timeline.performClipCommand (View::clipSplitAtPlayhead, clip);
        REQUIRE (clipCount() == 2);
        CHECK (model.clipLengthSeconds (clip) == Catch::Approx (1.5));
        // The right-hand part becomes the selection.
        CHECK (timeline.primarySelectedClip().isValid());
        CHECK (timeline.primarySelectedClip() != clip);
    }

    SECTION ("mute and loop toggle, and tick their items")
    {
        CHECK_FALSE (ProjectModel::getClipMuted (clip));
        timeline.performClipCommand (View::clipMute, clip);
        CHECK (ProjectModel::getClipMuted (clip));
        CHECK (itemsIn (timeline.buildClipMenu (clip)).at (View::clipMute).ticked);
        timeline.performClipCommand (View::clipMute, clip);
        CHECK_FALSE (ProjectModel::getClipMuted (clip));

        const bool looping = ProjectModel::getClipLooping (clip);
        timeline.performClipCommand (View::clipLoopContents, clip);
        CHECK (ProjectModel::getClipLooping (clip) != looping);
    }

    SECTION ("duplicate and clone add a clip; delete removes it and can be undone")
    {
        timeline.performClipCommand (View::clipDuplicate, clip);
        CHECK (clipCount() == 2);
        timeline.performClipCommand (View::clipClone, clip);
        CHECK (clipCount() == 3);

        timeline.selectOnlyClip (clip);
        timeline.performClipCommand (View::clipDelete, clip);
        CHECK (clipCount() == 2);
        CHECK_FALSE (timeline.primarySelectedClip().isValid());
        model.undo.undo();
        CHECK (clipCount() == 3);
    }

    SECTION ("gain steps, fade curves and colours set what they name")
    {
        const float steps[] { -12.0f, -6.0f, -3.0f, 0.0f, 3.0f, 6.0f };
        for (int i = 0; i < 6; ++i)
        {
            timeline.performClipCommand (20 + i, clip);
            CHECK (ProjectModel::getClipGainDb (clip) == Catch::Approx (steps[i]));
        }
        for (int curve = 0; curve < 3; ++curve)
        {
            timeline.performClipCommand (10 + curve, clip);
            CHECK ((int) clip.getProperty (dishsoap::ids::fadeCurve, -1) == curve);
        }
        CHECK_FALSE (ProjectModel::hasClipColour (clip));
        timeline.performClipCommand (41, clip);   // Red
        CHECK (ProjectModel::hasClipColour (clip));
        timeline.performClipCommand (40, clip);   // Use track colour
        CHECK_FALSE (ProjectModel::hasClipColour (clip));
    }

    SECTION ("a command on a clip that no longer exists does nothing")
    {
        timeline.performClipCommand (View::clipDelete, {});
        timeline.performClipCommand (View::clipMute, {});
        CHECK (clipCount() == 1);
        CHECK_FALSE (ProjectModel::getClipMuted (clip));
    }

    SECTION ("clearing the selection leaves nothing for a command to act on")
    {
        timeline.selectOnlyClip (clip);
        CHECK (timeline.primarySelectedClip() == clip);
        CHECK (timeline.getSelectedClips().size() == 1);
        timeline.clearClipSelection();
        CHECK_FALSE (timeline.primarySelectedClip().isValid());
        CHECK (timeline.getSelectedClips().isEmpty());
    }
}
