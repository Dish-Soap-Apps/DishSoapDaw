#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "ui/TimelineView.h"
#include "GenericEditorTestSupport.h"

namespace
{
    juce::MouseEvent mouseAt (juce::Component& component, float x, float y,
                              int modifiers = juce::ModifierKeys::leftButtonModifier,
                              int clicks = 1)
    {
        const juce::Point<float> point (x, y);
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), point,
                 juce::ModifierKeys (modifiers), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                 &component, &component, now, point, now, clicks, false };
    }

    juce::MouseEvent mouseAt (juce::Component& component, juce::Point<float> at,
                              int modifiers = juce::ModifierKeys::leftButtonModifier,
                              int clicks = 1)
    {
        return mouseAt (component, at.x, at.y, modifiers, clicks);
    }

    // A point `across` px right of the track headers and `down` px below the
    // top of the first automation lane of a track, wherever the layout puts it.
    juce::Point<float> inAutomationLane (const dishsoap::TimelineView& timeline, float across, float down,
                                         int trackIndex = 0)
    {
        const auto lane = timeline.automationLaneBounds (trackIndex);
        REQUIRE_FALSE (lane.isEmpty());
        return { (float) lane.getX() + across, (float) lane.getY() + down };
    }

    // The same for a track's own lane, and for the timing ruler.
    juce::Point<float> inTrackLane (const dishsoap::TimelineView& timeline, float across, float down,
                                    int trackIndex = 0)
    {
        const auto lane = timeline.trackLaneBounds (trackIndex);
        REQUIRE_FALSE (lane.isEmpty());
        return { (float) lane.getX() + across, (float) lane.getY() + down };
    }

    juce::Point<float> inRuler (const dishsoap::TimelineView& timeline, float across, float down)
    {
        const auto ruler = timeline.rulerBounds();
        return { (float) ruler.getX() + across, (float) ruler.getY() + down };
    }

    // The middle of one part of a track's header, wherever the layout puts it.
    juce::Point<float> headerPartCentre (const dishsoap::TimelineView& timeline, int trackIndex,
                                         dishsoap::TimelineHeaderLayout::Part part)
    {
        const auto area = timeline.hitRectFor (trackIndex, part);
        REQUIRE_FALSE (area.isEmpty());
        return area.getCentre();
    }

    // Press and release a track's A button, which shows or hides its automation lane.
    void pressAutomationButton (dishsoap::TimelineView& timeline, int trackIndex = 0)
    {
        const auto at = headerPartCentre (timeline, trackIndex,
                                          dishsoap::TimelineHeaderLayout::Part::automation);
        timeline.mouseDown (mouseAt (timeline, at.x, at.y));
        timeline.mouseUp (mouseAt (timeline, at.x, at.y, 0));
    }
}

TEST_CASE ("Opening and editing track automation retains the clicked lane",
           "[timeline-automation]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ProjectModel model;
    auto track = model.tracks().getChild (0);
    dishsoap::TimelineView timeline (model);
    timeline.setSize (1000, 600);

    // The automation lane is 52 px tall; these aim at points within it.
    // Exercise the same A, hover, double-click and drag handlers as the app.
    pressAutomationButton (timeline);
    timeline.mouseMove (mouseAt (timeline, inAutomationLane (timeline, 120.0f, 26.0f), 0));
    timeline.mouseDoubleClick (mouseAt (timeline, inAutomationLane (timeline, 120.0f, 26.0f),
                                      juce::ModifierKeys::leftButtonModifier, 2));
    auto lane = dishsoap::ProjectModel::getLane (track, juce::String ("gainDb"));
    REQUIRE (lane.isValid());
    REQUIRE (lane.getNumChildren() == 1);
    auto point = lane.getChild (0);
    CHECK ((float) point[dishsoap::ids::value] == Catch::Approx (-27.0f));

    timeline.mouseMove (mouseAt (timeline, inAutomationLane (timeline, 120.0f, 26.0f), 0));
    timeline.mouseDown (mouseAt (timeline, inAutomationLane (timeline, 120.0f, 26.0f)));
    timeline.mouseDrag (mouseAt (timeline, inAutomationLane (timeline, 160.0f, 13.0f)));
    timeline.mouseUp (mouseAt (timeline, inAutomationLane (timeline, 160.0f, 13.0f), 0));
    CHECK ((float) point[dishsoap::ids::value] == Catch::Approx (-10.5f));
    CHECK (point.getParent() == lane);
}

TEST_CASE ("The Pen adds an automation point and the Eraser removes it, without a double-click",
           "[timeline-automation]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ProjectModel model;
    auto track = model.tracks().getChild (0);
    dishsoap::TimelineView timeline (model);
    timeline.setSize (1000, 600);
    pressAutomationButton (timeline);

    // One press with the Pen draws a point, and holding it drags the new
    // point into place.
    timeline.setTool (dishsoap::TimelineView::Tool::draw);
    timeline.mouseDown (mouseAt (timeline, inAutomationLane (timeline, 120.0f, 26.0f)));
    auto lane = dishsoap::ProjectModel::getLane (track, juce::String ("gainDb"));
    REQUIRE (lane.isValid());
    REQUIRE (lane.getNumChildren() == 1);
    auto point = lane.getChild (0);
    CHECK ((float) point[dishsoap::ids::value] == Catch::Approx (-27.0f));
    timeline.mouseDrag (mouseAt (timeline, inAutomationLane (timeline, 160.0f, 13.0f)));
    timeline.mouseUp (mouseAt (timeline, inAutomationLane (timeline, 160.0f, 13.0f), 0));
    CHECK ((float) point[dishsoap::ids::value] == Catch::Approx (-10.5f));

    // A second press elsewhere adds a second point; a press on an existing
    // one takes hold of it instead of adding another on top.
    timeline.mouseDown (mouseAt (timeline, inAutomationLane (timeline, 300.0f, 26.0f)));
    timeline.mouseUp (mouseAt (timeline, inAutomationLane (timeline, 300.0f, 26.0f), 0));
    CHECK (lane.getNumChildren() == 2);
    timeline.mouseDown (mouseAt (timeline, inAutomationLane (timeline, 300.0f, 26.0f)));
    timeline.mouseUp (mouseAt (timeline, inAutomationLane (timeline, 300.0f, 26.0f), 0));
    CHECK (lane.getNumChildren() == 2);

    // The Eraser removes the point it is pressed on, and nothing elsewhere.
    timeline.setTool (dishsoap::TimelineView::Tool::erase);
    timeline.mouseDown (mouseAt (timeline, inAutomationLane (timeline, 500.0f, 26.0f)));
    timeline.mouseUp (mouseAt (timeline, inAutomationLane (timeline, 500.0f, 26.0f), 0));
    CHECK (lane.getNumChildren() == 2);
    timeline.mouseDown (mouseAt (timeline, inAutomationLane (timeline, 300.0f, 26.0f)));
    timeline.mouseUp (mouseAt (timeline, inAutomationLane (timeline, 300.0f, 26.0f), 0));
    CHECK (lane.getNumChildren() == 1);

    // With the Select tool a press on empty lane still adds nothing.
    timeline.setTool (dishsoap::TimelineView::Tool::select);
    timeline.mouseDown (mouseAt (timeline, inAutomationLane (timeline, 500.0f, 26.0f)));
    timeline.mouseUp (mouseAt (timeline, inAutomationLane (timeline, 500.0f, 26.0f), 0));
    CHECK (lane.getNumChildren() == 1);

    // And the whole thing is undoable.
    while (model.undo.canUndo())
        model.undo.undo();
    CHECK (dishsoap::ProjectModel::getLane (track, juce::String ("gainDb")).getNumChildren() == 0);
}

TEST_CASE ("Plugin automation is discoverable before drawing and reveals an editable lane",
           "[timeline-automation]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ProjectModel model;
    auto track = model.tracks().getChild (0);
    auto plugin = model.addPlugin (track, {}, "Test filter");
    generic_editor_test::Processor processor;
    for (int i = 4; i < 40; ++i)
        processor.addParameter (new juce::AudioParameterFloat (
            { "extra_" + juce::String (i), 1 }, "Extra " + juce::String (i),
            { 0.0f, 1.0f }, 0.5f));
    processor.addParameter (new juce::AudioParameterFloat (
        { "fixed", 1 }, "Read only", { 0.0f, 1.0f }, 0.5f,
        juce::AudioParameterFloatAttributes().withAutomatable (false)));

    dishsoap::TimelineView timeline (model);
    timeline.setSize (1000, 600);
    const auto nodeId = plugin[dishsoap::ids::id].toString();
    timeline.getPluginProcessor = [&] (juce::String id) -> juce::AudioProcessor*
    {
        return id == nodeId ? &processor : nullptr;
    };
    const auto ref = dishsoap::ProjectModel::pluginParameterLaneId (nodeId, 0);
    CHECK_FALSE (dishsoap::ProjectModel::getLane (track, ref).isValid());
    const auto refs = timeline.availableParamRefs (0);
    CHECK (refs.size() == 43); // Gain, Pan, Mute and all 40 automatable parameters.
    CHECK (refs.contains (ref));
    CHECK (refs.contains (dishsoap::ProjectModel::pluginParameterLaneId (nodeId, 39)));
    CHECK_FALSE (refs.contains (dishsoap::ProjectModel::pluginParameterLaneId (nodeId, 40)));
    CHECK (timeline.paramDisplayName (ref) == "Filter frequency");

    auto lane = model.getOrCreateLane (track, ref);
    CHECK (timeline.availableParamRefs (0).size() == refs.size());
    timeline.showAutomationLane (track, ref);
    timeline.showAutomationLane (track, ref); // Revealing again must not duplicate the lane.
    timeline.mouseDoubleClick (mouseAt (timeline, inAutomationLane (timeline, 120.0f, 26.0f),
                                      juce::ModifierKeys::leftButtonModifier, 2));
    REQUIRE (lane.getNumChildren() == 1);
    CHECK ((float) lane.getChild (0)[dishsoap::ids::value] == Catch::Approx (0.5f));

    pressAutomationButton (timeline); // Hide using A.
    timeline.showAutomationLane (track, ref); // Devices can reopen an existing lane.
    timeline.mouseDoubleClick (mouseAt (timeline, inAutomationLane (timeline, 200.0f, 13.0f),
                                      juce::ModifierKeys::leftButtonModifier, 2));
    REQUIRE (lane.getNumChildren() == 2);
    CHECK ((float) lane.getChild (1)[dishsoap::ids::value] == Catch::Approx (0.75f));

    timeline.getPluginProcessor = {}; // Preserved lanes remain accessible if a plugin is missing.
    CHECK (timeline.availableParamRefs (0).contains (ref));
    CHECK (timeline.paramDisplayName (ref) == "Test filter parameter 1");
}

TEST_CASE ("Track header buttons keep their clicks when a clip runs under them",
           "[timeline-header]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ProjectModel model;
    auto track = model.tracks().getChild (0);   // the starter audio track
    auto clip = model.addClip (track, model.addMidiSource(), 0.0, 120.0, "Long");
    dishsoap::TimelineView timeline (model);
    timeline.setSize (1000, 600);

    // Pan the view right, past the clip's start, so the clip's rectangle runs
    // on under the header column (painted over it).
    juce::MouseWheelDetails wheel {};
    wheel.deltaX = -1.0f;
    timeline.mouseWheelMove (mouseAt (timeline, inTrackLane (timeline, 360.0f, 32.0f), 0), wheel);
    double seekedTo = -1.0;
    timeline.onSeek = [&] (double seconds) { seekedTo = seconds; };
    timeline.mouseDown (mouseAt (timeline, inRuler (timeline, 2.0f, 10.0f)));   // a click on the ruler seeks
    timeline.mouseUp (mouseAt (timeline, inRuler (timeline, 2.0f, 10.0f), 0));
    REQUIRE (seekedTo > 1.0);

    // A press on a header button that also drifts sideways, as a real click does.
    auto click = [&] (float x, float y)
    {
        timeline.mouseMove (mouseAt (timeline, x, y, 0));
        timeline.mouseDown (mouseAt (timeline, x, y));
        timeline.mouseDrag (mouseAt (timeline, x + 30.0f, y));
        timeline.mouseUp (mouseAt (timeline, x + 30.0f, y, 0));
    };
    auto clickPart = [&] (dishsoap::TimelineHeaderLayout::Part part)
    {
        const auto at = headerPartCentre (timeline, 0, part);
        click (at.x, at.y);
    };

    clickPart (dishsoap::TimelineHeaderLayout::Part::mute);
    CHECK (dishsoap::ProjectModel::getTrackMute (track));
    clickPart (dishsoap::TimelineHeaderLayout::Part::solo);
    CHECK (dishsoap::ProjectModel::getTrackSolo (track));
    clickPart (dishsoap::TimelineHeaderLayout::Part::arm);
    CHECK (dishsoap::ProjectModel::getTrackArmed (track));
    CHECK (model.clipStartSeconds (clip) == Catch::Approx (0.0));

    // A opens the volume lane below the track; a double-click there adds a point.
    clickPart (dishsoap::TimelineHeaderLayout::Part::automation);
    timeline.mouseDoubleClick (mouseAt (timeline, inAutomationLane (timeline, 120.0f, 26.0f),
                                        juce::ModifierKeys::leftButtonModifier, 2));
    const auto lane = dishsoap::ProjectModel::getLane (track, juce::String ("gainDb"));
    REQUIRE (lane.isValid());
    CHECK (lane.getNumChildren() == 1);
    CHECK (model.clipStartSeconds (clip) == Catch::Approx (0.0));
}

TEST_CASE ("Track header press targets are full size, apart and inside the header", "[timeline-header][hit-targets]")
{
    using Layout = dishsoap::TimelineHeaderLayout;
    using Part = Layout::Part;
    namespace m = dishsoap::theme::metrics;

    for (int rowHeight : { 44, 52, 64, 96, 320 })
    for (int depth : { 0, 1, 3 })
    for (bool group : { false, true })
    for (bool takes : { false, true })
    for (bool frozenAndDelayed : { false, true })
    {
        if (group && takes)
            continue;   // takes belong to audio tracks, the triangle to groups
        INFO ("row " << rowHeight << " px, depth " << depth << (group ? ", group" : "")
              << (takes ? ", takes" : "") << (frozenAndDelayed ? ", frozen and delayed" : ""));

        Layout::Input in;
        in.headerWidth = m::trackHeader;
        in.rowY = 100;
        in.rowHeight = rowHeight;
        in.depth = depth;
        in.hasArm = ! group;
        in.isGroup = group;
        in.hasTakes = takes;
        in.frozen = frozenAndDelayed;
        in.hasDelay = frozenAndDelayed;

        const juce::Rectangle<float> row (0.0f, 100.0f, (float) m::trackHeader, (float) rowHeight);
        std::vector<juce::Rectangle<float>> pressed;
        for (auto part : { Part::chip, Part::mute, Part::solo, Part::arm, Part::automation })
        {
            const auto area = Layout::hit (in, part);
            if (part == Part::arm && group)
            {
                CHECK (area.isEmpty());
                continue;
            }
            CHECK (area.getWidth() >= (float) m::control);
            CHECK (area.getHeight() >= (float) m::control);
            CHECK (row.contains (area));
            pressed.push_back (area);
        }
        for (auto part : { Part::takes, Part::triangle })
            if (const auto area = Layout::hit (in, part); ! area.isEmpty())
            {
                CHECK (area.getWidth() >= (float) m::control);
                CHECK (area.getHeight() >= 28.0f);   // a badge on the second line; taller would cover the name
                CHECK (row.contains (area));
                pressed.push_back (area);
            }
        for (size_t a = 0; a < pressed.size(); ++a)
            for (size_t b = a + 1; b < pressed.size(); ++b)
                CHECK_FALSE (pressed[a].intersects (pressed[b]));

        // Nothing drawn runs into the buttons, and the name always has room.
        const auto firstButton = Layout::visual (in, Part::mute);
        for (auto part : { Part::name, Part::kind, Part::frozenBadge, Part::delayBadge })
            if (const auto area = Layout::visual (in, part); ! area.isEmpty())
                CHECK (area.getRight() <= firstButton.getX());
        CHECK (Layout::visual (in, Part::name).getWidth() >= 40.0f);
    }

    // An automation lane's two header buttons are full size and do not overlap.
    const auto param = Layout::laneParamButton (m::trackHeader, 200, 52);
    const auto mode  = Layout::laneModeButton (m::trackHeader, 200, 52);
    CHECK (param.getHeight() >= (float) m::control);
    CHECK (mode.getHeight() >= (float) m::control);
    CHECK (mode.getWidth() >= (float) m::control);
    CHECK (param.getWidth() >= 100.0f);
    CHECK_FALSE (param.intersects (mode));
    CHECK (param.getY() >= 200.0f);
    CHECK (param.getBottom() <= 252.0f);
}

TEST_CASE ("The timeline's corner has a full-size Add track button", "[timeline-header][hit-targets]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    dishsoap::ProjectModel model;
    dishsoap::TimelineView timeline (model);
    timeline.setSize (1000, 600);

    const auto ruler = timeline.rulerBounds();
    CHECK (ruler.getX() == dishsoap::theme::metrics::trackHeader);
    CHECK (ruler.getHeight() == dishsoap::theme::metrics::ruler);
    CHECK (timeline.trackLaneBounds (0).getY() == dishsoap::theme::metrics::ruler + dishsoap::theme::metrics::chordLane);
    CHECK (timeline.automationLaneBounds (0).isEmpty());   // closed until A is pressed
}
