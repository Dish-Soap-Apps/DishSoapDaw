#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <algorithm>
#include <tuple>
#include <type_traits>

#include "model/ProjectModel.h"
#include "ui/PluginBrowserSearch.h"
#include "ui/SidebarLayout.h"
#include "ui/ShellLayout.h"
#include "ui/TrackSelectionBinding.h"
#include "ui/PluginChainReorder.h"
#include "ui/EmbeddedPluginEditorBinding.h"
#include "ui/MixerDevicePresentation.h"
#include "ui/MixerResponsiveLayout.h"
#include "model/FuzzyMatch.h"
#include "model/BrowserSavedItems.h"
#include "model/ControlSurface.h"
#include "model/ScoreNotation.h"
#include "model/VocalPitchProjectState.h"
#include "model/VocalPitchEditorViewState.h"
#include "model/VocalPitchEditorInteraction.h"
#include "model/VocalPitchEditorCommands.h"
#include "model/VocalPitchEditorController.h"
#include "model/VocalPitchEditorViewport.h"
#include "model/VocalPitchEditorViewportInput.h"
#include "model/VocalPitchEditorGrid.h"
#include "model/VocalPitchEditorInspector.h"
#include "model/VocalPitchEditorSnapshot.h"
#include "model/VocalPitchEditorPresentation.h"
#include "model/VocalPitchEditorActions.h"
#include "model/VocalPitchEditorKeyboard.h"
#include "model/VocalPitchEditorFrame.h"
#include "model/VocalPitchEditorOverlay.h"
#include "model/VocalPitchEditorAccessibility.h"
#include "model/VocalPitchEditorPointer.h"
#include "io/MusicXml.h"
#include "io/StemSelection.h"
#include "io/MusicXmlProject.h"
#include "io/ScorePdf.h"
#include "io/VocalAnalysisCoordinator.h"
#include "io/VocalEditorSession.h"
#include "io/VocalEditorWorkflow.h"
#include "io/VocalEditorState.h"
#include "io/VocalEditorRuntime.h"
#include "io/VocalEditorLifecycle.h"
#include "ui/VocalPitchEditorPainter.h"
#include "ui/VocalPitchEditorComponentLayout.h"
#include "ColourContrast.h"
#include "model/FollowPlayhead.h"
#include "model/Routing.h"
#include "model/Automation.h"
#include "model/MusicMath.h"
#include "model/MidiSync.h"
#include "model/SlicePlan.h"
#include "model/TapTempo.h"
#include "model/TransportTime.h"
#include "model/TimeRangeSelection.h"
#include "model/ArrangementSnap.h"
#include "model/MidiMultiClip.h"
#include "model/MidiTakeBuilder.h"
#include "model/MidiLogicalTransform.h"
#include "model/ChordTrack.h"
#include "io/MidiExport.h"
#include "io/AbletonLinkSync.h"
#include "io/ProjectBackups.h"
#include "io/ProjectMedia.h"
#include "io/AudioFileDrop.h"
#include "io/ProjectVersions.h"

using namespace dishsoap;
using Catch::Approx;

TEST_CASE ("Devices sidebar restores on the first usable Arrange and Mix frame")
{
    CHECK (SidebarLayout::inspectorVisible (0, true, false));
    CHECK (SidebarLayout::inspectorVisible (1, true, false));
    CHECK_FALSE (SidebarLayout::inspectorVisible (2, true, false));
    CHECK_FALSE (SidebarLayout::inspectorVisible (0, false, false));
    CHECK_FALSE (SidebarLayout::inspectorVisible (0, true, true));
    CHECK (SidebarLayout::soundsVisible (0, false, false));
    CHECK (SidebarLayout::soundsVisible (1, false, false));
    CHECK_FALSE (SidebarLayout::soundsVisible (0, true, false));
    CHECK_FALSE (SidebarLayout::soundsVisible (2, false, false));

    // A legacy layout can have Sounds collapsed while Devices remains open.
    CHECK (SidebarLayout::preferredColumnWidth (0, true, 276) == 276);
    CHECK (SidebarLayout::responsiveColumnWidth (1280, 0, true, 276) == 276);
    CHECK (SidebarLayout::responsiveColumnWidth (520, 0, true, 276) == 180);
    CHECK (SidebarLayout::responsiveColumnWidth (1280, 0, false, 276) == 0);

    // Never capture zero-sized targets for the first-show animation.
    CHECK_FALSE (SidebarLayout::canAnimateFirstShow (0, 0));
    CHECK_FALSE (SidebarLayout::canAnimateFirstShow (1280, 0));
    CHECK (SidebarLayout::canAnimateFirstShow (1280, 720));
}

TEST_CASE ("Shell layout places the rail, top bar, side panel, timeline and dock")
{
    namespace m = dishsoap::theme::metrics;
    using R = ShellRect;

    // Desktop, Arrange, Sounds pinned: the panel pushes the workspace.
    ShellLayout::Input in;
    in.width = 1440; in.height = 900; in.view = 0;
    in.sidePanelOpen = true; in.dockHeight = 250; in.minimumDockHeight = 190;
    auto r = ShellLayout::compute (in);
    CHECK (r.rail == R { 0, 0, 64, 900 });
    CHECK (r.topBar == R { 64, 0, 1376, 56 });
    CHECK (r.body == R { 64, 56, 1376, 844 });
    CHECK_FALSE (r.sidePanelOverlays);
    CHECK (r.sidePanel == R { 64, 56, 288, 844 });
    CHECK (r.sideResizer == R { 352, 56, 8, 844 });
    CHECK (r.workspace == R { 360, 56, 1080, 844 });
    CHECK (r.toolbar == R { 360, 56, 1080, 44 });
    CHECK (r.timeline == R { 360, 100, 1080, 542 });
    CHECK (r.dockResizer == R { 360, 642, 1080, 8 });
    CHECK (r.dockBar == R { 360, 650, 1080, 44 });
    CHECK (r.dockBody == R { 360, 694, 1080, 206 });
    CHECK_FALSE (r.sidePanel.intersects (r.workspace));

    // A tablet at 125% is 944 x 656 logical pixels: the panel slides over the
    // workspace so the timeline keeps its width, and a collapsed dock is its bar.
    in.width = 944; in.height = 656; in.dockCollapsed = true;
    r = ShellLayout::compute (in);
    CHECK (r.sidePanelOverlays);
    CHECK (r.sidePanel == R { 64, 56, 288, 600 });
    CHECK (r.sideResizer.isEmpty());
    CHECK (r.workspace == r.body);
    CHECK (r.timeline == R { 64, 100, 880, 512 });
    CHECK (r.dockBar == R { 64, 612, 880, 44 });
    CHECK (r.dockBody.isEmpty());
    CHECK (r.dockResizer.isEmpty());

    // The minimum window still leaves the timeline its floor, however tall the
    // dock was saved.
    in = {};
    in.width = m::windowMinWidth; in.height = m::windowMinHeight;
    in.dockHeight = 400; in.minimumDockHeight = 190;
    r = ShellLayout::compute (in);
    CHECK (r.sidePanel.isEmpty());
    CHECK (r.timeline.h == ShellLayout::minimumTimelineHeight);
    CHECK (r.dockBar.h + r.dockBody.h == 272);
    CHECK (r.dockBody.bottom() == m::windowMinHeight);

    // Every pane stays inside the window and none of the stacked ones overlap.
    for (const auto size : { std::pair { 900, 560 }, std::pair { 944, 656 }, std::pair { 1280, 720 },
                             std::pair { 1440, 900 }, std::pair { 1920, 1080 } })
        for (const bool open : { false, true })
        {
            in = {};
            in.width = size.first; in.height = size.second; in.sidePanelOpen = open;
            r = ShellLayout::compute (in);
            const R window { 0, 0, size.first, size.second };
            for (const auto& pane : { r.rail, r.topBar, r.sidePanel, r.workspace, r.toolbar,
                                      r.timeline, r.dockResizer, r.dockBar, r.dockBody })
                CHECK (window.contains (pane));
            CHECK_FALSE (r.rail.intersects (r.topBar));
            CHECK_FALSE (r.toolbar.intersects (r.timeline));
            CHECK_FALSE (r.timeline.intersects (r.dockBar));
            CHECK_FALSE (r.dockBar.intersects (r.dockBody));
            CHECK (r.toolbar.h == m::toolbar);
            CHECK (r.dockBar.h == m::dockBar);
            CHECK (r.timeline.h >= ShellLayout::minimumTimelineHeight);
            CHECK (r.workspace.w >= ShellLayout::minimumWorkspaceWidth);
            if (open)
                CHECK (r.sidePanel.w >= m::sidePanelMin);
        }

    // Mix keeps the side panel and fills the workspace; Edit has no side panel.
    in = {};
    in.width = 1440; in.height = 900; in.sidePanelOpen = true; in.view = 1;
    r = ShellLayout::compute (in);
    CHECK (r.workspace == R { 360, 56, 1080, 844 });
    CHECK (r.toolbar.isEmpty());
    CHECK (r.dockBar.isEmpty());
    in.view = 2;
    r = ShellLayout::compute (in);
    CHECK (r.sidePanel.isEmpty());
    CHECK (r.workspace == r.body);

    // Distraction-free: no side panel and no dock, the timeline takes the rest.
    in.view = 0; in.distractionFree = true;
    r = ShellLayout::compute (in);
    CHECK (r.sidePanel.isEmpty());
    CHECK (r.dockBar.isEmpty());
    CHECK (r.timeline == R { 64, 100, 1376, 800 });

    // Without the toolbar the timeline starts directly under the top bar.
    in = {};
    in.width = 1280; in.height = 720; in.timelineToolbar = false;
    r = ShellLayout::compute (in);
    CHECK (r.toolbar.isEmpty());
    CHECK (r.timeline.y == m::topBar);
    CHECK (r.timeline.bottom() == r.dockResizer.y);

    // A wide saved panel is trimmed so a pinned workspace keeps its minimum.
    CHECK (ShellLayout::sidePanelWidthFor (1116, 480, false) == 480);
    CHECK (ShellLayout::sidePanelWidthFor (800, 480, false) == 312);
    CHECK (ShellLayout::sidePanelWidthFor (800, 100, false) == m::sidePanelMin);
}

TEST_CASE ("Devices sidebar rebinds after project replacement with stable track IDs")
{
    juce::ValueTree original ("Track");
    juce::ValueTree reloaded ("Track");
    original.setProperty ("id", "persistent-track-id", nullptr);
    reloaded.setProperty ("id", "persistent-track-id", nullptr);

    CHECK (TrackSelectionBinding::needsRebind (original, reloaded, true, true));
    CHECK_FALSE (TrackSelectionBinding::needsRebind (original, original, true, true));
    CHECK (TrackSelectionBinding::needsRebind (original, original, false, true));

    juce::ValueTree tracks ("Tracks");
    tracks.appendChild (original, nullptr);
    tracks.appendChild (reloaded, nullptr);
    CHECK (TrackSelectionBinding::indexInTracks (tracks, original) == 0);
    CHECK (TrackSelectionBinding::indexInTracks (tracks, reloaded) == 1);
    CHECK (TrackSelectionBinding::indexInTracks (tracks, juce::ValueTree ("Track")) == -1);
}

TEST_CASE ("Embedded device editor detaches only before its processor disappears")
{
    CHECK (EmbeddedPluginEditorBinding::shouldDetach ("open-node", "open-node"));
    CHECK_FALSE (EmbeddedPluginEditorBinding::shouldDetach ("open-node", "neighbour"));
    CHECK_FALSE (EmbeddedPluginEditorBinding::shouldDetach ({}, "open-node"));
    CHECK_FALSE (EmbeddedPluginEditorBinding::shouldDetach ("open-node", {}));
}

TEST_CASE ("Only Master owns a fixed neutral native strip")
{
    ProjectModel model;
    const auto track = model.tracks().getChild (0);
    CHECK_FALSE (ProjectModel::getNativeStrip (track).isValid());

    const auto eq = ProjectModel::getNativeModule (
        model.master(), ProjectModel::NativeModule::eq);
    const auto compressor = ProjectModel::getNativeModule (
        model.master(), ProjectModel::NativeModule::compressor);

    REQUIRE (eq.isValid());
    REQUIRE (compressor.isValid());
    CHECK (eq.getNumChildren() == 5);
    CHECK_FALSE (ProjectModel::getNativeModuleEnabled (
        model.master(), ProjectModel::NativeModule::eq));
    CHECK_FALSE (ProjectModel::getNativeModuleEnabled (
        model.master(), ProjectModel::NativeModule::compressor));
    CHECK ((float) eq[ids::outputDb] == Approx (0.0f));
    for (const auto band : eq)
        CHECK ((float) band[ids::gainDb] == Approx (0.0f));
    CHECK ((float) compressor[ids::ratio] == Approx (2.0f));
    CHECK ((float) compressor[ids::attackMs] == Approx (20.0f));
    CHECK ((float) compressor[ids::releaseMs] == Approx (150.0f));
    CHECK ((float) compressor[ids::makeupDb] == Approx (0.0f));

    const auto masterLimiter = ProjectModel::getNativeModule (
        model.master(), ProjectModel::NativeModule::limiter);
    REQUIRE (masterLimiter.isValid());
    CHECK_FALSE (ProjectModel::getNativeModuleEnabled (
        model.master(), ProjectModel::NativeModule::limiter));
    CHECK ((float) masterLimiter[ids::ceilingDb] == Approx (-1.0f));

    CHECK_FALSE (ProjectModel::getNativeStrip (model.addMidiTrack ("Instrument")).isValid());
    CHECK_FALSE (ProjectModel::getNativeStrip (model.addBusTrack ("Bus")).isValid());
    CHECK_FALSE (ProjectModel::getNativeStrip (model.addReturnTrack ("Return")).isValid());
    CHECK_FALSE (ProjectModel::getNativeStrip (model.addVcaTrack ("VCA")).isValid());
    CHECK_FALSE (ProjectModel::getNativeStrip (model.addFolderTrack ("Folder")).isValid());
}

TEST_CASE ("Mixer device summaries separate fixed modules from user effects")
{
    ProjectModel model;
    const auto midi = model.addMidiTrack ("Instrument");
    model.addPlugin (midi, "<instrument/>", "Synth", pluginslot::instrument);

    CHECK (mixer_devices::userEffectCount (midi) == 0);
    CHECK (mixer_devices::fxLabel (midi) == "FX 0");
    CHECK (mixer_devices::fxAccessibilityTitle (midi) == "Add effects to Instrument");
    CHECK (mixer_devices::nativePowerDescription (
        ProjectModel::NativeModule::eq, false) == "EQ is bypassed. Press to enable.");
    CHECK (mixer_devices::nativeEditorDescription (
        ProjectModel::NativeModule::compressor, true)
        == "compressor is enabled. Press to open its editor in Devices.");
    model.addPlugin (midi, "<midi-fx/>", "Arpeggiator", pluginslot::midifx);
    model.addPlugin (midi, "<audio-fx/>", "Delay", pluginslot::audiofx);
    CHECK (mixer_devices::userEffectCount (midi) == 2);
    CHECK (mixer_devices::fxLabel (midi) == "FX 2");
    CHECK (mixer_devices::fxAccessibilityTitle (midi)
           == "Open Instrument Devices, 2 effects");

    const auto trackLayout = mixer_devices::nativeLayoutFor (midi);
    CHECK (trackLayout.count == 0);

    model.addPlugin (model.master(), "<master-fx/>", "Meter", pluginslot::audiofx);
    const auto masterLayout = mixer_devices::nativeLayoutFor (model.master());
    REQUIRE (masterLayout.count == 3);
    CHECK (mixer_devices::nativePowerTitle (
        model.master(), ProjectModel::NativeModule::eq) == "Power EQ on Master");
    CHECK (mixer_devices::nativeEditorTitle (
        model.master(), ProjectModel::NativeModule::compressor)
           == "Open compressor for Master");
    CHECK (masterLayout.modules[2] == ProjectModel::NativeModule::limiter);
    CHECK (mixer_devices::fxLabel (model.master()) == "FX 1");
    CHECK (mixer_devices::fxAccessibilityTitle (model.master())
           == "Open Master Devices, 1 effect");

    const auto vca = model.addVcaTrack ("VCA");
    CHECK (mixer_devices::nativeLayoutFor (vca).count == 0);
}

TEST_CASE ("Mixer strips give up sections in order as they get shorter")
{
    namespace ml = mixer_layout;

    // An audio track with no sends, at a given strip height.
    const auto audio = [] (int height)
    {
        ml::ChannelRequest request;
        request.height = height;
        request.hasInput = true;
        return ml::planChannel (request);
    };

    // The shortest strip: name, fader, mute and solo, and nothing else.
    {
        const auto plan = audio (ml::minimumChannelHeight);
        CHECK_FALSE (plan.fx);
        CHECK_FALSE (plan.secondRow);
        CHECK (plan.faderHeight == ml::minimumFader);
    }
    // The dock at its default height: the effects doorway joins them.
    {
        const auto plan = audio (220);
        CHECK (plan.fx);
        CHECK_FALSE (plan.secondRow);
        CHECK_FALSE (plan.pan);
        CHECK (plan.faderHeight >= 80);
    }
    // The Mix view in the default window: everything, and a long fader.
    {
        const auto plan = audio (648);
        CHECK (plan.fx);
        CHECK (plan.secondRow);
        CHECK (plan.readout);
        CHECK (plan.pan);
        CHECK (plan.sends);
        CHECK (plan.routing);
        CHECK (plan.inputStage);
        CHECK (plan.faderHeight >= 180);
    }

    // The fader never drops under its minimum, with or without sends and an
    // instrument slot, and the sections always add up to the strip's height.
    for (int sends : { 0, 2, 5 })
    for (bool midi : { false, true })
    {
        int shownBefore = 0;
        for (int height = ml::minimumChannelHeight; height <= 900; ++height)
        {
            ml::ChannelRequest request;
            request.height = height;
            request.sendCount = sends;
            request.hasInstrument = midi;
            request.hasInput = ! midi;
            const auto plan = ml::planChannel (request);
            CAPTURE (sends, midi, height);
            REQUIRE (plan.faderHeight >= ml::minimumFader);

            const int used = ml::row * ((plan.fx ? 1 : 0) + (plan.secondRow ? 1 : 0)
                                        + (plan.instrument ? 1 : 0) + (plan.pan ? 1 : 0))
                           + (plan.readout ? ml::readoutRow : 0)
                           + (plan.sends ? ml::sendsHeight (sends) : 0)
                           + (plan.routing ? ml::routingHeight (! midi) : 0)
                           + (plan.inputStage ? ml::inputStageHeight() : 0);
            // Everything adds up to the strip's height exactly.
            REQUIRE (used + plan.faderHeight + 2 * ml::padding + 2 * ml::row == height);

            // The basics arrive one after another and never leave again.
            const int shown = (int) plan.fx + (int) plan.secondRow + (int) plan.instrument
                            + (int) plan.readout + (int) plan.pan;
            REQUIRE (shown >= shownBefore);
            shownBefore = shown;
            REQUIRE ((plan.secondRow ? plan.fx : true));
            REQUIRE ((plan.readout ? plan.secondRow : true));
            REQUIRE ((plan.pan ? plan.readout : true));
            if (plan.sends || plan.routing || plan.inputStage)
                REQUIRE (plan.pan);
        }
    }

    // The switches beside the strips take their sections out whatever the height.
    {
        ml::ChannelRequest request;
        request.height = 900;
        request.sendCount = 2;
        request.wantSends = false;
        request.wantInputOutput = false;
        const auto plan = ml::planChannel (request);
        CHECK_FALSE (plan.sends);
        CHECK_FALSE (plan.routing);
        CHECK_FALSE (plan.inputStage);
        CHECK (plan.pan);
    }

    // The master keeps the devices nearest the output in a short dock, and
    // only shows its metering section once all four devices fit.
    CHECK (ml::planMaster (ml::minimumChannelHeight).deviceRows >= 2);
    CHECK (ml::planMaster (220).deviceRows == 4);
    CHECK_FALSE (ml::planMaster (220).monitor);
    CHECK (ml::planMaster (648).monitor);
    CHECK (ml::planMaster (648).panLaw);
    CHECK (ml::planMaster (648).scope);

    // The dock cannot be dragged shorter than the shortest strip needs.
    CHECK (ml::minimumDockHeight (true)
           == theme::metrics::dockBar + 16 + 14 + ml::minimumChannelHeight);
    CHECK (mixer_layout::minimumDockHeight (false) == mixer_layout::minimumEditorDockHeight);
    CHECK (mixer_layout::showMeterTick (0, 35));
    CHECK (mixer_layout::showMeterTick (-48, 35));
    CHECK_FALSE (mixer_layout::showMeterTick (-6, 35));
    CHECK_FALSE (mixer_layout::showMeterTick (-24, 35));
    CHECK (mixer_layout::showMeterTick (-6, 80));
}

TEST_CASE ("Native automation identities are stable and cannot collide with hosted plugins")
{
    const std::array cases {
            std::tuple { ProjectModel::NativeModule::eq, juce::String ("b2_gain"),
                         juce::String ("native_eq:b2_gain") },
            std::tuple { ProjectModel::NativeModule::compressor, juce::String ("threshold"),
                         juce::String ("native_compressor:threshold") },
            std::tuple { ProjectModel::NativeModule::limiter, juce::String ("ceiling"),
                         juce::String ("native_limiter:ceiling") }
    };
    for (const auto& [module, parameter, expected] : cases)
    {
        const auto ref = ProjectModel::nativeParamRef (module, parameter);
        CHECK (ref == expected);
        CHECK_FALSE (ref.startsWith ("pl_"));

        ProjectModel::NativeModule parsed = ProjectModel::NativeModule::eq;
        juce::String parsedParameter;
        REQUIRE (ProjectModel::parseNativeParamRef (ref, parsed, parsedParameter));
        CHECK (parsed == module);
        CHECK (parsedParameter == parameter);
        REQUIRE (ProjectModel::parseNativeParamRef (
            ProjectModel::trimParamRef (ref), parsed, parsedParameter));
        CHECK (parsed == module);
        CHECK (parsedParameter == parameter);
    }

    ProjectModel::NativeModule ignored = ProjectModel::NativeModule::eq;
    juce::String parameter;
    CHECK_FALSE (ProjectModel::parseNativeParamRef ("pl_node_0", ignored, parameter));
    CHECK_FALSE (ProjectModel::parseNativeParamRef ("native_eq:", ignored, parameter));
}

TEST_CASE ("Master native strip state round trips as project version four")
{
    ProjectModel source;
    REQUIRE ((int) source.state[ids::version] == ProjectModel::currentSchemaVersion);
    auto master = source.master();
    source.setNativeModuleEnabled (master, ProjectModel::NativeModule::eq, true);
    auto eq = ProjectModel::getNativeModule (master, ProjectModel::NativeModule::eq);
    eq.setProperty (ids::blob, "opaque-native-state", nullptr);
    eq.getChild (1).setProperty (ids::gainDb, -4.25f, nullptr);
    const auto automationRef = ProjectModel::nativeParamRef (
        ProjectModel::NativeModule::eq, "b1_gain");
    auto lane = source.getOrCreateLane (master, automationRef);
    source.addAutomationPoint (lane, 1.25, 0.37f);

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getChildFile ("dishsoap-native-v4-" + juce::Uuid().toString() + ".dishsoap");
    REQUIRE (source.saveSnapshotTo (file));

    ProjectModel restored;
    REQUIRE (restored.loadFrom (file));
    CHECK ((int) restored.state[ids::version] == ProjectModel::currentSchemaVersion);
    const auto restoredEq = ProjectModel::getNativeModule (
        restored.master(), ProjectModel::NativeModule::eq);
    REQUIRE (restoredEq.isValid());
    CHECK (ProjectModel::getNativeModuleEnabled (
        restored.master(), ProjectModel::NativeModule::eq));
    CHECK (restoredEq[ids::blob].toString() == "opaque-native-state");
    CHECK ((float) restoredEq.getChild (1)[ids::gainDb] == Approx (-4.25f));
    const auto restoredLane = ProjectModel::getLane (restored.master(), automationRef);
    REQUIRE (restoredLane.getNumChildren() == 1);
    CHECK ((float) restoredLane.getChild (0)[ids::value] == Approx (0.37f));
    file.deleteFile();
}

TEST_CASE ("Track duplication regenerates hosted identities")
{
    ProjectModel model;
    auto source = model.tracks().getChild (0);
    auto plugin = model.addPlugin (source, "<effect/>", "Effect", pluginslot::audiofx);
    const auto oldPluginId = plugin[ids::id].toString();
    auto pluginLane = model.getOrCreateLane (source, "pl_" + oldPluginId + "_3");
    model.addAutomationPoint (pluginLane, 0.0, 0.25f);
    auto modulator = model.addModulator (source);
    model.addModTarget (modulator, "pl_" + oldPluginId + "_3", 0.2f);

    model.undo.beginNewTransaction ("Duplicate track");
    const auto duplicate = model.duplicateTrack (source);
    REQUIRE (duplicate.isValid());
    CHECK (model.tracks().indexOf (duplicate) == model.tracks().indexOf (source) + 1);
    CHECK (duplicate[ids::id].toString() != source[ids::id].toString());

    const auto duplicatePlugin = ProjectModel::getPlugins (duplicate).getChild (0);
    const auto newPluginId = duplicatePlugin[ids::id].toString();
    CHECK (newPluginId != oldPluginId);
    CHECK (ProjectModel::getLane (duplicate, "pl_" + newPluginId + "_3").isValid());
    CHECK_FALSE (ProjectModel::getLane (duplicate, "pl_" + oldPluginId + "_3").isValid());
    CHECK (ProjectModel::getModTarget (
        ProjectModel::getModulators (duplicate).getChild (0),
        "pl_" + newPluginId + "_3").isValid());
    REQUIRE (model.undo.undo());
    CHECK (model.tracks().getNumChildren() == 1);
    REQUIRE (model.undo.redo());
    CHECK (model.tracks().getNumChildren() == 2);
}

TEST_CASE ("Track duplication forks clip Sources and copies Dumpster cells")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Original MIDI");
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    model.addNote (source, 60, 0.0, 0.5, 0.8f);
    auto clip = model.addClip (track, sourceId, 0.0, 2.0, "Phrase");
    auto slot = model.addLauncherSlot (clip, track[ids::id].toString(), 3);

    model.undo.beginNewTransaction ("Duplicate MIDI track");
    auto duplicate = model.duplicateTrack (track);
    REQUIRE (duplicate.isValid());
    const auto duplicateClip = duplicate.getChildWithName (ids::Clips).getChild (0);
    const auto duplicateSourceId = duplicateClip[ids::contentRef].toString();
    CHECK (duplicateSourceId != sourceId);

    const auto duplicateSlot = model.launcherSlotAt (
        duplicate[ids::id].toString(), (int) slot[ids::sceneIndex]);
    REQUIRE (duplicateSlot.isValid());
    CHECK (duplicateSlot[ids::id].toString() != slot[ids::id].toString());
    CHECK (duplicateSlot[ids::contentRef].toString() == duplicateSourceId);

    auto duplicateSource = model.getSourceById (duplicateSourceId);
    REQUIRE (duplicateSource.isValid());
    model.addNote (duplicateSource, 67, 1.0, 0.5, 0.8f);
    CHECK (ProjectModel::getNotes (source).getNumChildren() == 1);
    CHECK (ProjectModel::getNotes (duplicateSource).getNumChildren() == 2);

    REQUIRE (model.undo.undo());
    CHECK_FALSE (model.getSourceById (duplicateSourceId).isValid());
    CHECK_FALSE (model.launcherSlotAt (duplicate[ids::id].toString(), 3).isValid());
}

TEST_CASE ("Starter templates leave tracks free of fixed EQ and compression")
{
    for (const auto& templateId : { juce::String ("blank"), juce::String ("electronic"),
                                    juce::String ("band"), juce::String ("podcast") })
    {
        ProjectModel model;
        model.newFromTemplate (templateId);
        CHECK ((int) model.state[ids::version] == ProjectModel::currentSchemaVersion);
        REQUIRE (model.tracks().getNumChildren() > 0);
        for (const auto track : model.tracks())
            CHECK_FALSE (ProjectModel::getNativeStrip (track).isValid());
        REQUIRE (ProjectModel::getNativeStrip (model.master()).isValid());
    }
}

TEST_CASE ("New project templates replace all prior document data and undo history")
{
    ProjectModel model;
    const auto root = model.state;
    auto midiTrack = model.addMidiTrack ("Old MIDI");
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    model.addNote (source, 72, 0.0, 1.0, 0.9f);
    model.addLauncherSlotRaw (
        midiTrack[ids::id].toString(), 2, sourceId, "Old Dumpster clip", 2.0);
    model.addTempoPoint (8.0, 87.0);
    model.addMarker (3.0, "Old marker");
    model.setProjectMetadata ({ "Old title", "Old artist", "USAAA2600001" });
    REQUIRE (model.undo.canUndo());

    model.newFromTemplate ("blank");

    CHECK (model.state == root);   // root listeners remain attached
    REQUIRE (model.tracks().getNumChildren() == 1);
    CHECK (model.tracks().getChild (0)[ids::name].toString() == "Audio 1");
    CHECK (model.sources().getNumChildren() == 0);
    CHECK (model.clipLauncher().getNumChildren() == 0);
    CHECK (model.markers().getNumChildren() == 0);
    CHECK (model.tempoMap().points.size() == 1);
    CHECK (model.getBpm() == Approx (120.0));
    CHECK (model.getProjectMetadata() == ProjectMetadata {});
    CHECK_FALSE (model.undo.canUndo());
    CHECK_FALSE (model.undo.canRedo());
}

TEST_CASE ("Master native module power is undoable")
{
    ProjectModel model;
    const auto source = model.master();
    model.undo.beginNewTransaction ("Enable native EQ");
    model.setNativeModuleEnabled (source, ProjectModel::NativeModule::eq, true);
    CHECK (ProjectModel::getNativeModuleEnabled (source, ProjectModel::NativeModule::eq));
    REQUIRE (model.undo.undo());
    CHECK_FALSE (ProjectModel::getNativeModuleEnabled (source, ProjectModel::NativeModule::eq));
    REQUIRE (model.undo.redo());
    CHECK (ProjectModel::getNativeModuleEnabled (source, ProjectModel::NativeModule::eq));
}

TEST_CASE ("The undo history keeps a long session of large steps")
{
    // A default juce::UndoManager kept about 30 steps once steps were large
    // (adding a plug-in stores its whole state), so a session's early edits
    // could not be undone while the setting said Unlimited.
    ProjectModel model;
    const auto track = model.master();
    const juce::String blob = juce::String::repeatedString ("plug-in state ", 4096);   // about 57 kB
    const int steps = 200;
    for (int i = 0; i < steps; ++i)
    {
        model.undo.beginNewTransaction ("Large edit " + juce::String (i));
        juce::ValueTree (track).setProperty ("testState", blob + juce::String (i), &model.undo);
    }
    int undone = 0;
    while (model.undo.undo())
        ++undone;
    CHECK (undone == steps);
    CHECK_FALSE (track.hasProperty ("testState"));
}

TEST_CASE ("Legacy per-track native strips remain preserved but inert")
{
    ProjectModel legacy;
    legacy.state.setProperty (ids::version, 3, nullptr);
    legacy.master().removeChild (ProjectModel::getNativeStrip (legacy.master()), nullptr);
    auto audio = legacy.tracks().getChild (0);
    juce::ValueTree legacyStrip (ids::NativeStrip);
    juce::ValueTree legacyEq (ids::NativeEq);
    legacyEq.setProperty (ids::enabled, true, nullptr);
    legacyStrip.appendChild (legacyEq, nullptr);
    audio.appendChild (legacyStrip, nullptr);
    auto vca = legacy.addVcaTrack ("Legacy VCA");
    vca.appendChild (juce::ValueTree (ids::NativeStrip), nullptr); // malformed hand edit

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getChildFile ("dishsoap-native-strip-" + juce::Uuid().toString() + ".dishsoap");
    REQUIRE (legacy.saveSnapshotTo (file));

    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    CHECK (ProjectModel::getNativeStrip (loaded.master()).isValid());
    const auto loadedAudio = loaded.tracks().getChild (0);
    CHECK_FALSE (ProjectModel::getNativeStrip (loadedAudio).isValid());
    CHECK (loadedAudio.getChildWithName (ids::NativeStrip).isValid());
    CHECK ((bool) loadedAudio.getChildWithName (ids::NativeStrip)
                         .getChildWithName (ids::NativeEq)[ids::enabled]);
    CHECK_FALSE (ProjectModel::getNativeStrip (loaded.getTrackById (
        vca[ids::id].toString())).isValid());
    file.deleteFile();
}

TEST_CASE ("Device-chain reorder resolves every insertion from its visible marker")
{
    constexpr int top = 100;
    constexpr int step = 49;

    CHECK (PluginChainReorder::insertionIndex (100, top, step, 4) == 0);
    CHECK (PluginChainReorder::insertionIndex (149, top, step, 4) == 1);
    CHECK (PluginChainReorder::insertionIndex (198, top, step, 4) == 2);
    CHECK (PluginChainReorder::insertionIndex (247, top, step, 4) == 3);
    CHECK (PluginChainReorder::insertionIndex (-500, top, step, 4) == 0);
    CHECK (PluginChainReorder::insertionIndex (900, top, step, 4) == 3);

    CHECK (PluginChainReorder::markerY (top, step, 0) == 97);
    CHECK (PluginChainReorder::markerY (top, step, 2) == 195);

    // A long scrolled chain keeps the full card inside the visible viewport;
    // edge autoscroll changes these bounds and advances the insertion marker.
    CHECK (PluginChainReorder::clippedCardTop (
        -100, 10, 44, 120, 240, top, step, 4) == 120);
    CHECK (PluginChainReorder::clippedCardTop (
        900, 10, 44, 120, 240, top, step, 4) == 196);
    CHECK (PluginChainReorder::clippedCardTop (
        180, 10, 44, 120, 240, top, step, 4) == 170);
}

TEST_CASE ("Ableton Link maps client-local beats to the nearest shared phase")
{
    // Link beat magnitude is deliberately unique per participant. A peer at
    // beat 101.25 and a project at beat 9.0 are phase-equivalent nearest 9.25
    // in a four-quarter bar, rather than implying a seek to beat 101.25.
    CHECK (AbletonLinkSync::nearestPhaseAlignedBeat (101.25, 9.0, 4.0)
           == Approx (9.25));
    CHECK (AbletonLinkSync::nearestPhaseAlignedBeat (-1.0, 15.1, 4.0)
           == Approx (15.0));

    // Bad meter input falls back to a safe 4/4 quantum.
    CHECK (AbletonLinkSync::nearestPhaseAlignedBeat (5.5, 13.4, 0.0)
           == Approx (13.5));
}

TEST_CASE ("MIDI Clock converts song position, pulse rate and transport jumps")
{
    using namespace midi_sync;

    CHECK (songPositionFromQuarter (0.0) == 0);
    CHECK (songPositionFromQuarter (2.5) == 10); // SPP units are sixteenth notes
    CHECK (songPositionFromQuarter (-4.0) == 0);
    CHECK (songPositionFromQuarter (10000.0) == 0x3fff);

    const auto fromStart = locateCommand (0.0);
    CHECK (fromStart.songPosition == 0);
    CHECK_FALSE (fromStart.useContinue);
    const auto fromMiddle = locateCommand (12.25);
    CHECK (fromMiddle.songPosition == 49);
    CHECK (fromMiddle.useContinue);

    CHECK (clockIntervalMs (120.0) == Approx (20.833333).margin (0.00001));
    CHECK (clockIntervalMs (60.0) == Approx (41.666667).margin (0.00001));

    // 100 ms at 120 BPM advances 0.2 quarter notes: normal publication.
    CHECK_FALSE (isDiscontinuity (4.0, 4.2, 100.0, 120.0));
    CHECK (isDiscontinuity (4.0, 12.0, 100.0, 120.0)); // seek forward
    CHECK (isDiscontinuity (16.0, 4.0, 20.0, 120.0)); // loop/seek backward
}

TEST_CASE ("MIDI Clock follower locks through jitter and resets after a gap")
{
    midi_sync::ClockFollower follower;
    midi_sync::ClockEstimate estimate;
    double now = 1000.0;
    follower.pushClock (now);
    for (int i = 0; i < 30; ++i)
    {
        // 120 BPM = 20.833 ms/clock. Include ordinary USB jitter and one
        // scheduling spike that the median-centred filter must reject.
        const double jitter = i == 14 ? 8.0 : (i % 3 - 1) * 0.25;
        now += 20.833333 + jitter;
        estimate = follower.pushClock (now);
    }
    CHECK (estimate.locked);
    CHECK (estimate.bpm == Approx (120.0).margin (0.5));
    CHECK (estimate.confidence > 0.7);
    CHECK_FALSE (follower.hasTimedOut (now + 500.0));
    CHECK (follower.hasTimedOut (now + 800.0));

    estimate = follower.pushClock (now + 1000.0);
    CHECK_FALSE (estimate.locked);
    CHECK (estimate.intervals == 0);
}

TEST_CASE ("MMC transport messages and SMPTE Locate round-trip")
{
    const auto play = juce::MidiMessage::midiMachineControlCommand (
        juce::MidiMessage::mmc_play);
    CHECK (play.isMidiMachineControlMessage());
    CHECK (play.getMidiMachineControlCommand() == juce::MidiMessage::mmc_play);

    const auto recordExit = juce::MidiMessage::midiMachineControlCommand (
        juce::MidiMessage::mmc_recordStop);
    CHECK (recordExit.isMidiMachineControlMessage());
    CHECK (recordExit.getMidiMachineControlCommand() == juce::MidiMessage::mmc_recordStop);

    const auto locate = juce::MidiMessage::midiMachineControlGoto (1, 2, 3, 4);
    int hours = 0, minutes = 0, seconds = 0, frames = 0;
    CHECK (locate.isMidiMachineControlGoto (hours, minutes, seconds, frames));
    CHECK (hours == 1);
    CHECK (minutes == 2);
    CHECK (seconds == 3);
    CHECK (frames == 4);

    using transport_time::FrameRate;
    const auto tc30 = transport_time::timecodeFromSeconds (3661.5, FrameRate::fps30);
    CHECK (tc30.hours == 1);
    CHECK (tc30.minutes == 1);
    CHECK (tc30.seconds == 1);
    CHECK (tc30.frames == 15);
    CHECK (transport_time::secondsFromTimecode (tc30, FrameRate::fps30)
           == Approx (3661.5));

    // Every tenth minute carries no dropped labels: a useful exact boundary
    // for proving both directions of 29.97 DF conversion.
    const auto tcDrop = transport_time::timecodeFromSeconds (600.0,
                                                             FrameRate::fps2997Drop);
    CHECK (tcDrop.hours == 0);
    CHECK (tcDrop.minutes == 10);
    CHECK (tcDrop.seconds == 0);
    CHECK (tcDrop.frames == 0);
    CHECK (transport_time::secondsFromTimecode (tcDrop, FrameRate::fps2997Drop)
           == Approx (600.0).margin (0.0001));
}

TEST_CASE ("MTC quarter-frame decoder requires coherent ordered cycles")
{
    midi_sync::MtcQuarterFrameDecoder decoder;
    const midi_sync::MtcTimecode sent { 1, 2, 3, 14, 3 };
    const auto pieces = midi_sync::quarterFrameNibbles (sent);
    midi_sync::MtcEstimate estimate;

    // Attaching mid-cycle is ignored until the next type-zero boundary.
    CHECK_FALSE (decoder.push (4, pieces[4]).valid);
    for (int cycle = 0; cycle < 2; ++cycle)
        for (int sequence = 0; sequence < 8; ++sequence)
            estimate = decoder.push (sequence, pieces[(size_t) sequence]);

    CHECK (estimate.valid);
    CHECK (estimate.locked);
    CHECK (estimate.coherentCycles == 2);
    CHECK (estimate.timecode.hours == 1);
    CHECK (estimate.timecode.minutes == 2);
    CHECK (estimate.timecode.seconds == 3);
    CHECK (estimate.timecode.frames == 14);
    CHECK (estimate.timecode.rateIndex == 3);

    decoder.push (0, pieces[0]);
    estimate = decoder.push (2, pieces[2]); // missing type 1 loses lock
    CHECK_FALSE (estimate.valid);
    CHECK_FALSE (estimate.locked);

    const auto quarterFrame = juce::MidiMessage::quarterFrame (6, pieces[6]);
    CHECK (quarterFrame.isQuarterFrame());
    CHECK (quarterFrame.getQuarterFrameSequenceNumber() == 6);
    CHECK (quarterFrame.getQuarterFrameValue() == pieces[6]);

    const auto fullFrame = juce::MidiMessage::fullFrame (
        sent.hours, sent.minutes, sent.seconds, sent.frames, juce::MidiMessage::fps30);
    int hours = 0, minutes = 0, seconds = 0, frames = 0;
    juce::MidiMessage::SmpteTimecodeType rate = juce::MidiMessage::fps24;
    CHECK (fullFrame.isFullFrame());
    fullFrame.getFullFrameParameters (hours, minutes, seconds, frames, rate);
    CHECK (hours == sent.hours);
    CHECK (minutes == sent.minutes);
    CHECK (seconds == sent.seconds);
    CHECK (frames == sent.frames);
    CHECK (rate == juce::MidiMessage::fps30);
}

TEST_CASE ("Playhead follow modes page, continuously catch and honour navigation")
{
    using follow_playhead::Mode;
    using follow_playhead::nextViewStart;

    CHECK (nextViewStart (Mode::off, 20.0, 5.0, 10.0) == Approx (5.0));
    CHECK (nextViewStart (Mode::page, 12.0, 5.0, 10.0) == Approx (5.0));
    CHECK (nextViewStart (Mode::page, 14.6, 5.0, 10.0) == Approx (13.35));
    CHECK (nextViewStart (Mode::page, 4.0, 5.0, 10.0) == Approx (2.75));
    CHECK (nextViewStart (Mode::continuous, 20.0, 5.0, 10.0) == Approx (16.5));
    CHECK (nextViewStart (Mode::continuous, 2.0, 5.0, 10.0) == Approx (0.0));
    CHECK (nextViewStart (Mode::continuous, 20.0, 5.0, 10.0, true) == Approx (5.0));
}

TEST_CASE ("Detected source tempo preserves audio spans and loop repeat counts")
{
    ProjectModel model;
    model.setBpm (120.0);
    auto track = model.tracks().getChild (0);
    const auto sourceId = model.addAudioSource (juce::File ("/tmp/detected-loop.wav"));
    auto source = model.getSourceById (sourceId);

    auto clip = model.addClip (track, sourceId, 0.0, 4.0, "four seconds");
    clip.setProperty (ids::fadeIn, 2.0, nullptr);   // 25% of its original 8 quarters
    model.setClipLoopEnabled (clip, true);
    clip.setProperty (ids::length, 16.0, nullptr);  // two repeats of an 8-quarter unit

    model.undo.beginNewTransaction ("Detect tempo");
    model.setAudioSourceTempo (source, 60.0);

    CHECK ((double) source[ids::warpBpm] == Approx (60.0));
    CHECK ((double) clip[ids::originalBpm] == Approx (60.0));
    CHECK ((double) clip[ids::loopLength] == Approx (4.0));
    CHECK ((double) clip[ids::length] == Approx (8.0));
    CHECK ((double) clip[ids::fadeIn] == Approx (1.0));

    model.undo.undo();
    CHECK_FALSE (source.hasProperty (ids::warpBpm));
    CHECK ((double) clip[ids::loopLength] == Approx (8.0));
    CHECK ((double) clip[ids::length] == Approx (16.0));
}

TEST_CASE ("Tap tempo stabilises real taps and rejects timing accidents")
{
    tap_tempo::Estimator tap;

    auto result = tap.tap (10.0);
    CHECK_FALSE (result.hasTempo);
    CHECK (result.tapCount == 1);

    result = tap.tap (10.5);
    REQUIRE (result.hasTempo);
    CHECK (result.bpm == Approx (120.0));
    CHECK (result.tapCount == 2);

    // A switch bounce neither counts nor moves the real beat anchor.
    result = tap.tap (10.55);
    CHECK (result.bpm == Approx (120.0));
    CHECK (result.tapCount == 2);
    result = tap.tap (11.0);
    CHECK (result.bpm == Approx (120.0));
    CHECK (result.tapCount == 3);

    // One late tap followed by an early correction is filtered once enough
    // steady context exists around it.
    tap.tap (11.5);
    tap.tap (12.25);
    tap.tap (12.5);
    tap.tap (13.0);
    result = tap.tap (13.5);
    CHECK (result.bpm == Approx (120.0));

    // Pausing beyond the 20 BPM floor begins again and cannot change tempo on
    // the first new tap.
    result = tap.tap (20.0);
    CHECK_FALSE (result.hasTempo);
    CHECK (result.restarted);
    CHECK (result.tapCount == 1);
    result = tap.tap (21.0);
    REQUIRE (result.hasTempo);
    CHECK (result.bpm == Approx (60.0));

    tap.reset();
    CHECK (tap.getTapCount() == 0);
}

TEST_CASE ("Transport position formats cover musical, absolute and SMPTE clocks")
{
    using namespace transport_time;

    CHECK (barsBeats (12, 3, 7) == "12.3.007");
    CHECK (elapsed (3661.2349) == "01:01:01.234");
    CHECK (elapsed (-1.0) == "00:00:00.000");
    CHECK (samples (1.5, 48000.0) == "72000");
    CHECK (samples (-1.0, 48000.0) == "0");

    CHECK (smpte (3661.5, FrameRate::fps24) == "01:01:01:12");
    CHECK (smpte (3661.5, FrameRate::fps25) == "01:01:01:12");
    CHECK (smpte (3661.5, FrameRate::fps30) == "01:01:01:15");
    CHECK (smpte (600.0, FrameRate::fps2997Drop) == "00:10:00;00");
    CHECK (smpte (3600.0, FrameRate::fps2997Drop) == "01:00:00;00");
}

TEST_CASE ("Incremental project backups preserve old state and project-relative media")
{
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-project-backups", {}, false);
    REQUIRE (temp.createDirectory());

    auto sourceFile = temp.getChildFile ("outside-audio.wav");
    REQUIRE (sourceFile.replaceWithText ("test audio placeholder"));
    auto projectFile = temp.getChildFile ("Session").getChildFile ("Session.dishsoap");
    REQUIRE (projectFile.getParentDirectory().createDirectory());

    ProjectModel model;
    auto track = model.addAudioTrack ("Original Track");
    const auto sourceId = model.addAudioSource (sourceFile);
    model.addClip (track, sourceId, 0.0, 1.0, "Original Clip");
    REQUIRE (model.saveTo (projectFile));

    const auto backup = project_backups::create (
        projectFile, juce::Time (2026, 7, 7, 12, 34, 56));
    REQUIRE (backup.existsAsFile());
    CHECK (backup.getParentDirectory().getFileName() == "Backups");
    CHECK (backup.getFileName().contains ("2026-08-07 12-34-56"));
    CHECK (project_backups::originalProjectFor (backup) == projectFile);

    model.setTrackName (track, "Changed Track");
    REQUIRE (model.saveTo (projectFile));
    sourceFile.deleteFile();

    ProjectModel restored;
    REQUIRE (restored.loadFrom (backup));
    const auto restoredTrack = restored.getTrackById (track[ids::id].toString());
    REQUIRE (restoredTrack.isValid());
    CHECK (restoredTrack[ids::name].toString() == "Original Track");
    const auto restoredMedia = juce::File (
        restored.getSourceById (sourceId)[ids::file].toString());
    CHECK (restoredMedia.existsAsFile());
    CHECK (restoredMedia.getParentDirectory().getFileName() == "Audio");
    CHECK_FALSE (restored.state.hasProperty (ids::incrementalBackup));
    CHECK_FALSE (restored.state.hasProperty (ids::backupProjectFile));

    // Retention is bounded and same-second saves receive collision-safe names.
    const auto collisionA = project_backups::create (
        projectFile, juce::Time (2026, 7, 7, 12, 34, 57), 3);
    const auto collisionB = project_backups::create (
        projectFile, juce::Time (2026, 7, 7, 12, 34, 57), 3);
    REQUIRE (collisionA.existsAsFile());
    REQUIRE (collisionB.existsAsFile());
    CHECK (collisionA != collisionB);
    REQUIRE (project_backups::create (projectFile, juce::Time (2026, 7, 7, 12, 34, 58), 2)
                 .existsAsFile());
    CHECK (project_backups::folderFor (projectFile)
               .getNumberOfChildFiles (juce::File::findFiles) == 2);

    temp.deleteRecursively();
}

TEST_CASE ("Named versions capture unsaved state and survive moving the project folder")
{
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-project-versions", {}, false);
    REQUIRE (temp.createDirectory());
    const auto root = temp.getChildFile ("Session");
    REQUIRE (root.createDirectory());
    const auto projectFile = root.getChildFile ("Session.dishsoap");
    const auto external = temp.getChildFile ("source.wav");
    REQUIRE (external.replaceWithText ("audio placeholder"));

    ProjectModel model;
    auto track = model.tracks().getChild (0);
    model.setTrackName (track, "Saved state");
    const auto sourceId = model.addAudioSource (external);
    model.addClip (track, sourceId, 0.0, 1.0, "Clip");
    REQUIRE (model.saveTo (projectFile));

    // A version captures the in-memory edit without changing the main file.
    model.setTrackName (track, "Client approved");
    const auto timestamp = juce::Time (2026, 7, 7, 13, 14, 15);
    const auto versionA = project_versions::create (
        projectFile, model.state, "Client / approved", timestamp);
    const auto versionB = project_versions::create (
        projectFile, model.state, "Client / approved", timestamp);
    REQUIRE (versionA.existsAsFile());
    REQUIRE (versionB.existsAsFile());
    CHECK (versionA != versionB);
    CHECK (project_versions::nameFor (versionA) == "Client / approved");
    CHECK (project_versions::list (projectFile).size() == 2);
    CHECK (project_backups::originalProjectFor (versionA) == projectFile);

    ProjectModel original;
    REQUIRE (original.loadFrom (projectFile));
    CHECK (original.tracks().getChild (0)[ids::name].toString() == "Saved state");

    // Relative media and the original-project link must follow the whole
    // project directory when it is moved to another machine/location.
    const auto movedRoot = temp.getChildFile ("Moved Session");
    REQUIRE (root.moveFileTo (movedRoot));
    external.deleteFile();
    const auto movedProject = movedRoot.getChildFile ("Session.dishsoap");
    const auto movedVersion = movedRoot.getChildFile ("Versions")
                                      .getChildFile (versionA.getFileName());
    CHECK (project_backups::originalProjectFor (movedVersion) == movedProject);

    ProjectModel restored;
    REQUIRE (restored.loadFrom (movedVersion));
    CHECK (restored.tracks().getChild (0)[ids::name].toString() == "Client approved");
    const auto restoredMedia = juce::File (
        restored.getSourceById (sourceId)[ids::file].toString());
    CHECK (restoredMedia.existsAsFile());
    CHECK (restoredMedia.isAChildOf (movedRoot));
    CHECK_FALSE (restored.state.hasProperty (ids::namedVersion));
    CHECK_FALSE (restored.state.hasProperty (ids::versionName));
    CHECK_FALSE (restored.state.hasProperty (ids::backupProjectFile));

    temp.deleteRecursively();
}

TEST_CASE ("Unused project media is discovered and archived recoverably")
{
    const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-project-media", {}, false);
    REQUIRE (temp.createDirectory());

    const auto root = temp.getChildFile ("Session");
    REQUIRE (root.createDirectory());
    const auto projectFile = root.getChildFile ("Session.dishsoap");
    REQUIRE (projectFile.replaceWithText ("<Project/>"));

    const auto used = root.getChildFile ("Audio/used.wav");
    const auto unused = root.getChildFile ("Audio/Nested/unused.wav");
    const auto recording = root.getChildFile ("Recordings/take.wav");
    const auto bounce = root.getChildFile ("Bounces/mix.flac");
    const auto note = root.getChildFile ("Audio/readme.txt");
    for (const auto& file : { used, unused, recording, bounce, note })
    {
        REQUIRE (file.getParentDirectory().createDirectory());
        REQUIRE (file.replaceWithText (file.getFileName()));
    }

    const auto found = project_media::findUnused (projectFile, { used });
    CHECK (found.size() == 3);
    CHECK (std::find (found.begin(), found.end(), unused) != found.end());
    CHECK (std::find (found.begin(), found.end(), recording) != found.end());
    CHECK (std::find (found.begin(), found.end(), bounce) != found.end());
    CHECK (std::find (found.begin(), found.end(), used) == found.end());
    CHECK (std::find (found.begin(), found.end(), note) == found.end());

    // An existing archive name must be retained; the incoming file gets a
    // collision-safe sibling instead of overwriting it.
    const auto existing = root.getChildFile ("Unused Media/Audio/Nested/unused.wav");
    REQUIRE (existing.getParentDirectory().createDirectory());
    REQUIRE (existing.replaceWithText ("existing archive"));

    const auto archived = project_media::archiveUnused (projectFile, found);
    CHECK (archived.moved == 3);
    CHECK (archived.failed.empty());
    CHECK (used.existsAsFile());
    CHECK (note.existsAsFile());
    CHECK_FALSE (unused.existsAsFile());
    CHECK_FALSE (recording.existsAsFile());
    CHECK_FALSE (bounce.existsAsFile());
    CHECK (existing.existsAsFile());
    CHECK (existing.loadFileAsString() == "existing archive");
    CHECK (existing.getParentDirectory().getNumberOfChildFiles (
               juce::File::findFiles, "*.wav") == 2);
    CHECK (archived.folder.getChildFile ("Recordings/take.wav").existsAsFile());
    CHECK (archived.folder.getChildFile ("Bounces/mix.flac").existsAsFile());

    const auto external = temp.getChildFile ("external.wav");
    REQUIRE (external.replaceWithText ("external library media"));
    const auto refused = project_media::archiveUnused (projectFile, { external });
    CHECK (refused.moved == 0);
    REQUIRE (refused.failed.size() == 1);
    CHECK (external.existsAsFile());

    const auto unmanaged = root.getChildFile ("loose.wav");
    REQUIRE (unmanaged.replaceWithText ("inside project, outside managed folders"));
    const auto unmanagedResult = project_media::archiveUnused (projectFile, { unmanaged });
    CHECK (unmanagedResult.moved == 0);
    REQUIRE (unmanagedResult.failed.size() == 1);
    CHECK (unmanaged.existsAsFile());

    temp.deleteRecursively();
}

TEST_CASE ("Project delivery metadata validates, undoes, and persists")
{
    CHECK (ProjectModel::normalizeIsrc ("us-abc-26-00001") == "USABC2600001");
    CHECK (ProjectModel::isValidIsrc ("USABC2600001"));
    CHECK (ProjectModel::isValidIsrc ({}));
    CHECK_FALSE (ProjectModel::isValidIsrc ("USABC260001"));
    CHECK_FALSE (ProjectModel::isValidIsrc ("usabc2600001"));

    ProjectModel model;
    const ProjectMetadata metadata { "  Night Drive  ", "  Dish Soap  ",
                                     "us-abc-26-00001" };
    const ProjectMetadata expected { "Night Drive", "Dish Soap", "USABC2600001" };
    model.setProjectMetadata (metadata);
    CHECK (model.getProjectMetadata() == expected);

    REQUIRE (model.undo.undo());
    CHECK (model.getProjectMetadata() == ProjectMetadata {});
    REQUIRE (model.undo.redo());

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getNonexistentChildFile ("dishsoap-project-metadata", {}, false);
    REQUIRE (folder.createDirectory());
    const auto file = folder.getChildFile ("Metadata.dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    CHECK (loaded.getProjectMetadata() == expected);
    folder.deleteRecursively();
}

TEST_CASE ("MPE zones allocate deterministic member channels")
{
    music::MpeZone lower { true, false, 2, 48 };
    const std::vector<music::TimedSpan> overlapping {
        { 0.0, 2.0 }, { 0.5, 3.0 }, { 1.0, 0.25 }, { 2.0, 1.0 }
    };
    const auto allocated = music::allocateMpeChannels (overlapping, lower);
    REQUIRE (allocated.size() == 4);
    CHECK (allocated[0] == 2);
    CHECK (allocated[1] == 3);
    CHECK (allocated[2] == 2); // both busy: steal the soonest-finishing voice
    CHECK (allocated[3] == 2); // exactly at note-off is immediately reusable
    auto stolen = overlapping;
    music::applyMpeVoiceSteals (stolen, allocated);
    CHECK (stolen[0].length == Approx (1.0));
    CHECK (stolen[1].length == Approx (3.0));

    music::MpeZone upper { true, true, 3, 24 };
    CHECK (music::mpeMemberChannels (upper) == std::vector<int> { 15, 14, 13 });
    CHECK (music::allocateMpeChannels ({ { 0.0, 1.0 }, { 0.0, 1.0 } }, upper)
           == std::vector<int> { 15, 14 });

    lower.enabled = false;
    CHECK (music::allocateMpeChannels (overlapping, lower)
           == std::vector<int> (overlapping.size(), 1));
}

TEST_CASE ("MPE track settings and per-note expression are undoable and persistent")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Expressive");
    auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    auto note = model.addNoteBeats (source, 64, 1.0, 2.0, 0.8f);

    model.undo.beginNewTransaction ("MPE setup");
    model.setTrackMpeEnabled (track, true);
    model.setTrackMpeZone (track, true);
    model.setTrackMpeMembers (track, 6);
    model.setTrackMpePitchRange (track, 24);
    auto end = model.addNoteExpressionPoint (note, "pitch", 2.0, 0.75f);
    auto start = model.addNoteExpressionPoint (note, "pitch", 0.0, 0.5f);
    model.addNoteExpressionPoint (note, "pressure", 1.0, 0.9f);

    const auto zone = ProjectModel::getTrackMpeZone (track);
    CHECK (zone.enabled);
    CHECK (zone.upper);
    CHECK (zone.members == 6);
    CHECK (zone.pitchRange == 24);
    auto pitch = ProjectModel::getNoteExpressionLane (note, "pitch");
    REQUIRE (pitch.getNumChildren() == 2);
    CHECK ((double) pitch.getChild (0)[ids::time] == Approx (0.0));
    CHECK ((double) pitch.getChild (1)[ids::time] == Approx (2.0));

    model.moveNoteExpressionPoint (end, 0.5, 1.5f);
    CHECK ((double) pitch.getChild (1)[ids::time] == Approx (0.5));
    CHECK ((float) pitch.getChild (1)[ids::value] == Approx (1.0f));
    CHECK (ProjectModel::noteExpressionToMidi ("pitch", 14, 0.5f).getChannel() == 14);
    CHECK (ProjectModel::noteExpressionToMidi ("pressure", 14, 1.0f).isChannelPressure());
    CHECK (ProjectModel::noteExpressionToMidi ("timbre", 14, 0.5f).getControllerNumber() == 74);

    model.resizeNote (note, 0.25); // expression offsets clip to the new note end
    const double newLengthQ = (double) note[ids::length];
    for (auto lane : ProjectModel::getNoteExpressions (note))
        for (auto point : lane)
            CHECK ((double) point[ids::time] <= newLengthQ);

    auto duplicate = model.duplicateNote (source, note, 2.0);
    CHECK (ProjectModel::getNoteExpressionLane (duplicate, "pitch").getNumChildren() == 2);
    CHECK (ProjectModel::getTrackMpeZone (track).upper);
    auto right = model.splitNote (duplicate, 2.125);
    REQUIRE (right.isValid());
    CHECK (ProjectModel::getNoteChannel (right) == ProjectModel::getNoteChannel (duplicate));
    CHECK (ProjectModel::getNoteExpressionLane (duplicate, "pitch").getNumChildren() == 1);
    CHECK (ProjectModel::getNoteExpressionLane (right, "pitch").getNumChildren() == 1);

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-mpe", ".dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    auto loadedTrack = loaded.tracks().getChildWithProperty (ids::name, "Expressive");
    auto loadedSource = loaded.getSourceById (sourceId);
    CHECK (ProjectModel::getTrackMpeZone (loadedTrack).upper);
    CHECK (ProjectModel::getNoteExpressionLane (
        ProjectModel::getNotes (loadedSource).getChild (0), "pitch").getNumChildren() == 2);
    file.deleteFile();

    // Keep the handles used above live through the assertions; also proves an
    // independently-created point is a real child, not a temporary copy.
    CHECK (start.getParent() == pitch);
}

TEST_CASE ("MPE MIDI export writes zone setup, member voices and expression")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("MPE export");
    model.setTrackMpeEnabled (track, true);
    model.setTrackMpeMembers (track, 2);
    model.setTrackMpePitchRange (track, 24);
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    auto note = model.addNoteBeats (source, 60, 0.0, 1.0, 0.8f);
    model.addNoteExpressionPoint (note, "pitch", 0.0, 0.75f);
    model.addNoteExpressionPoint (note, "pressure", 0.5, 0.8f);
    model.addNoteExpressionPoint (note, "timbre", 1.0, 0.2f);
    // Unsupported hand-edited lanes must not become JUCE's default empty
    // SysEx message in the exported file.
    auto unknownExpression = juce::ValueTree (ids::Lane);
    unknownExpression.setProperty (ids::paramRef, "future-expression", nullptr);
    auto unknownExpressionPoint = juce::ValueTree (ids::Point);
    unknownExpressionPoint.setProperty (ids::time, 0.25, nullptr);
    unknownExpressionPoint.setProperty (ids::value, 0.5f, nullptr);
    unknownExpression.appendChild (unknownExpressionPoint, nullptr);
    ProjectModel::getNoteExpressions (note).appendChild (unknownExpression, nullptr);
    auto unknownController = juce::ValueTree (ids::Lane);
    unknownController.setProperty (ids::paramRef, "future-controller", nullptr);
    auto unknownControllerPoint = juce::ValueTree (ids::Point);
    unknownControllerPoint.setProperty (ids::time, 0.25, nullptr);
    unknownControllerPoint.setProperty (ids::value, 0.5f, nullptr);
    unknownController.appendChild (unknownControllerPoint, nullptr);
    ProjectModel::getControllers (source).appendChild (unknownController, nullptr);
    model.addClip (track, sourceId, 0.0, 1.0, "MPE");

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-mpe-export", ".mid");
    REQUIRE (midiexport::writeProject (model, file));
    juce::MidiFile midi;
    juce::FileInputStream input (file);
    REQUIRE (input.openedOk());
    REQUIRE (midi.readFrom (input));
    REQUIRE (midi.getNumTracks() == 2);

    bool zoneRpn = false, memberNote = false, bend = false, pressure = false, timbre = false;
    bool sysex = false;
    if (const auto* sequence = midi.getTrack (1))
        for (int i = 0; i < sequence->getNumEvents(); ++i)
        {
            const auto& message = sequence->getEventPointer (i)->message;
            zoneRpn = zoneRpn || (message.isController()
                && (message.getControllerNumber() == 100 || message.getControllerNumber() == 101));
            memberNote = memberNote || (message.isNoteOn() && message.getChannel() == 2);
            bend = bend || (message.isPitchWheel() && message.getChannel() == 2
                            && message.getPitchWheelValue() > 8192);
            pressure = pressure || (message.isChannelPressure() && message.getChannel() == 2
                                    && message.getChannelPressureValue() > 0);
            timbre = timbre || (message.isController() && message.getChannel() == 2
                                && message.getControllerNumber() == 74);
            sysex = sysex || message.isSysEx();
        }
    CHECK (zoneRpn);
    CHECK (memberNote);
    CHECK (bend);
    CHECK (pressure);
    CHECK (timbre);
    CHECK_FALSE (sysex);
    file.deleteFile();
}

TEST_CASE ("Source warp markers are monotonic, invertible, undoable and persistent")
{
    ProjectModel model;
    const auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-warp-source.wav"));
    auto source = model.getSourceById (sourceId);

    model.undo.beginNewTransaction ("Warp markers");
    auto first = model.addWarpMarker (source, 1.10, 2.0, 120.0);
    auto second = model.addWarpMarker (source, 2.05, 4.0, 120.0);
    REQUIRE (first.isValid());
    REQUIRE (second.isValid());
    CHECK (ProjectModel::getSourceWarpBpm (source, 90.0) == Approx (120.0));
    CHECK (ProjectModel::sourceBeatAtTime (source, 1.10, 90.0) == Approx (2.0));
    CHECK (ProjectModel::sourceTimeAtBeat (source, 4.0, 90.0) == Approx (2.05));
    CHECK (ProjectModel::sourceTimeAtBeat (
        source, ProjectModel::sourceBeatAtTime (source, 1.55, 90.0), 90.0)
        == Approx (1.55));

    SECTION ("dragging cannot fold time across a neighbour")
    {
        model.undo.beginNewTransaction ("Move warp marker");
        model.setWarpMarkerSourceSeconds (first, 9.0);
        CHECK ((double) first[ids::sourceTime] < (double) second[ids::sourceTime]);
        CHECK ((double) first[ids::sourceTime] == Approx (2.049));
        REQUIRE (model.undo.undo());
        CHECK ((double) first[ids::sourceTime] == Approx (1.10));
    }

    SECTION ("a folding marker is rejected")
    {
        CHECK_FALSE (model.addWarpMarker (source, 0.5, 3.0, 120.0).isValid());
        CHECK (ProjectModel::getWarpMarkers (source).size() == 2);
    }

    SECTION ("project XML keeps source-level anchors")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getNonexistentChildFile ("dishsoap-warp-markers", ".dishsoap", false);
        REQUIRE (model.saveSnapshotTo (file));
        ProjectModel loaded;
        REQUIRE (loaded.loadFrom (file));
        const auto restored = loaded.getSourceById (sourceId);
        const auto markers = ProjectModel::getWarpMarkers (restored);
        REQUIRE (markers.size() == 2);
        CHECK (markers[0].sourceSeconds == Approx (1.10));
        CHECK (markers[1].beat == Approx (4.0));
        file.deleteFile();
    }
}

TEST_CASE ("Clip warp map follows tempo ramps continuously and includes user anchors")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-warp-ramp.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (track, sourceId, 0.0, 2.0, "ramp");   // four beats at 120 BPM

    auto startTempo = model.tempoPoints().getChild (0);
    model.addTempoPoint (4.0, 240.0);
    model.setTempoPointRampToNext (startTempo, true);
    const auto ramp = model.clipWarpMap (clip, source);
    REQUIRE (ramp.points.size() >= 17);   // quarter-beat samples across the ramp
    CHECK (ramp.points.front().sourceSeconds == Approx (0.0));
    CHECK (ramp.points.front().outputSeconds == Approx (0.0));
    CHECK (ramp.points.back().sourceSeconds == Approx (2.0));
    CHECK (ramp.points.back().outputSeconds == Approx (model.clipLengthSeconds (clip)));
    CHECK (ramp.needsWarp);

    // A linear BPM rise makes each successive quarter consume less wall time;
    // source intervals stay uniform, proving this isn't one average ratio.
    const double firstOut = ramp.points[1].outputSeconds - ramp.points[0].outputSeconds;
    const double lastOut = ramp.points.back().outputSeconds
                         - ramp.points[ramp.points.size() - 2].outputSeconds;
    CHECK (firstOut > lastOut);

    model.clearWarpMarkers (source);
    model.setTempoPointRampToNext (startTempo, false);
    model.setTempoPoint (model.tempoPoints().getChild (1), 4.0, 120.0);
    model.addWarpMarker (source, 1.10, 2.0, 120.0);
    const auto marked = model.clipWarpMap (clip, source);
    const auto marker = std::find_if (marked.points.begin(), marked.points.end(), [] (const auto& p)
        { return std::abs (p.sourceSeconds - 1.10) < 1.0e-6; });
    REQUIRE (marker != marked.points.end());
    CHECK (marker->outputSeconds == Approx (1.0));
    CHECK (marked.needsWarp);
    CHECK (model.clipSourceOffsetAtOutput (clip, 1.0) == Approx (1.10));

    auto right = model.splitClip (clip, 1.0);
    REQUIRE (right.isValid());
    CHECK (model.clipOffsetSeconds (right) == Approx (1.10));
    CHECK (model.clipLengthSeconds (clip) == Approx (1.0));
    CHECK (model.clipLengthSeconds (right) == Approx (1.0));
}

TEST_CASE ("Slice plans are gap-free, MIDI-bounded, and ignore tiny cuts")
{
    auto plan = sliceplan::make (1.0, { 0.5, 0.501, 0.25, 0.98 }, 36, 92);
    REQUIRE_FALSE (plan.tooMany);
    REQUIRE (plan.segments.size() == 4);
    CHECK (plan.segments[0].startSeconds == Approx (0.0));
    CHECK (plan.segments[0].lengthSeconds == Approx (0.25));
    CHECK (plan.segments[1].midiNote == 37);
    CHECK (plan.segments.back().startSeconds + plan.segments.back().lengthSeconds
           == Approx (1.0));

    std::vector<double> crowded;
    for (int i = 1; i < 94; ++i) crowded.push_back ((double) i);
    CHECK (sliceplan::make (95.0, crowded, 36, 92).tooMany);

    std::vector<double> timelineCuts;
    for (int i = 1; i < 200; ++i) timelineCuts.push_back ((double) i);
    auto timelinePlan = sliceplan::make (200.0, timelineCuts, -1, 256);
    CHECK_FALSE (timelinePlan.tooMany); // timeline slices are not MIDI-note limited
    CHECK (timelinePlan.segments.size() == 200);
}

TEST_CASE ("Audio slices create an exact-timing drum trigger track")
{
    ProjectModel model;
    model.addTempoPoint (4.0, 60.0); // exercise spacing across a tempo change
    const auto plan = sliceplan::make (3.0, { 1.0, 2.0 }, 36, 92);

    const int trackCountBefore = model.tracks().getNumChildren();
    model.undo.beginNewTransaction ("Slice to MIDI");
    auto track = model.addSliceTriggerTrack ("Break", 1.0, 3.0, plan.segments);
    REQUIRE (track.isValid());
    auto plugin = model.addPlugin (track, "<desc/>", "Sampler",
                                   pluginslot::instrument, "embedded-state");
    CHECK (ProjectModel::getEditorMode (track) == "drum");
    CHECK (ProjectModel::getDrumMap (track).getNumChildren() == 3);
    CHECK (plugin[ids::blob].toString() == "embedded-state");

    auto clip = track.getChildWithName (ids::Clips).getChild (0);
    auto source = model.getSourceById (clip[ids::contentRef]);
    auto notes = ProjectModel::getNotes (source);
    REQUIRE (notes.getNumChildren() == 3);
    CHECK ((int) notes.getChild (0)[ids::note] == 36);
    CHECK ((int) notes.getChild (2)[ids::note] == 38);
    CHECK (model.midiSourceSecondsToSongSeconds (
               clip, model.noteStartSeconds (notes.getChild (1))) == Approx (2.0));

    model.undo.undo();
    CHECK (model.tracks().getNumChildren() == trackCountBefore);
    model.undo.redo();
    auto restored = model.tracks().getChildWithProperty (ids::name, "Break Slices");
    REQUIRE (restored.isValid());
    CHECK (ProjectModel::getInstrument (restored)[ids::blob].toString() == "embedded-state");
}

TEST_CASE ("Slices sent to a new DrumMachine name its pads and can leave out the MIDI clip")
{
    ProjectModel model;
    const auto plan = sliceplan::make (2.0, { 0.5, 1.0 }, 36, 16);
    const int trackCountBefore = model.tracks().getNumChildren();

    model.undo.beginNewTransaction ("Send slices to DrumMachine");
    auto track = model.addSliceTriggerTrack ("Loop", 0.0, 2.0, plan.segments,
                                             { "Loop 01", "Loop 02", "Loop 03" }, false);
    REQUIRE (track.isValid());
    CHECK (track[ids::name].toString() == "Loop Slices");
    CHECK (track.getChildWithName (ids::Clips).getNumChildren() == 0);
    auto map = ProjectModel::getDrumMap (track);
    REQUIRE (map.getNumChildren() == 3);
    CHECK (map.getChild (0)[ids::name].toString() == "Loop 01");
    CHECK ((int) map.getChild (2)[ids::note] == 38);
    CHECK (map.getChild (2)[ids::name].toString() == "Loop 03");

    // One slice is enough for a track; none is not.
    CHECK (model.addSliceTriggerTrack ("One", 0.0, 1.0, { { 0.0, 1.0, 36 } }).isValid());
    CHECK_FALSE (model.addSliceTriggerTrack ("None", 0.0, 1.0, {}).isValid());

    model.undo.undo();
    CHECK (model.tracks().getNumChildren() == trackCountBefore);
}

TEST_CASE ("Slices sent to an existing DrumMachine relabel its pads and add one trigger clip")
{
    ProjectModel model;
    model.addTempoPoint (2.0, 60.0);
    auto track = model.addMidiTrack ("Drums");
    model.setEditorMode (track, "drum");
    auto map = ProjectModel::getDrumMap (track);
    REQUIRE (map.isValid());
    const int padsBefore = map.getNumChildren();
    const int clipsBefore = track.getChildWithName (ids::Clips).getNumChildren();

    model.undo.beginNewTransaction ("Send slices to DrumMachine");
    // Pads on DrumMachine's notes: C1 relabels the kick, note 100 is new.
    model.labelDrumPads (track, { { 36, "Loop 01" }, { 100, "Loop 02" } });
    std::vector<sliceplan::Segment> segments { { 0.0, 1.5, 36 }, { 1.5, 1.5, 100 } };
    auto clip = model.addSliceTriggerClip (track, "Loop Slices", 0.5, 3.0, segments);
    REQUIRE (clip.isValid());

    juce::ValueTree kick, added;
    for (auto pad : map)
    {
        if ((int) pad[ids::note] == 36) kick = pad;
        if ((int) pad[ids::note] == 100) added = pad;
    }
    REQUIRE (kick.isValid());
    REQUIRE (added.isValid());
    CHECK (kick[ids::name].toString() == "Loop 01");
    CHECK (added[ids::name].toString() == "Loop 02");
    CHECK (map.getNumChildren() == padsBefore + 1);

    auto notes = ProjectModel::getNotes (model.getSourceById (clip[ids::contentRef]));
    REQUIRE (notes.getNumChildren() == 2);
    CHECK ((int) notes.getChild (1)[ids::note] == 100);
    // The second slice starts 1.5 s into the clip, across the tempo change.
    CHECK (model.midiSourceSecondsToSongSeconds (clip, model.noteStartSeconds (notes.getChild (1)))
           == Approx (2.0));

    model.undo.undo();
    CHECK (map.getNumChildren() == padsBefore);
    CHECK (track.getChildWithName (ids::Clips).getNumChildren() == clipsBefore);
    CHECK_FALSE (kick[ids::name].toString() == "Loop 01");
}

TEST_CASE ("Audio slices distribute to adjacent tracks without changing their source window")
{
    ProjectModel model;
    auto sourceTrack = model.tracks().getChild (0);
    auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/break.wav"));
    auto original = model.addClip (sourceTrack, sourceId, 1.0, 3.0, "Break");
    model.setClipGainDb (original, -4.0f);
    model.setClipColourArgb (original, 0xff45aacc);
    model.setClipFades (original, 0.12, 0.2, false);

    const auto plan = sliceplan::make (3.0, { 0.75, 2.0 }, -1, 64);
    auto tracks = model.sliceAudioClipToNewTracks (original, plan.segments);
    REQUIRE (tracks.size() == 3);
    CHECK (model.tracks().indexOf (tracks[0]) == 1);
    CHECK (model.tracks().indexOf (tracks[1]) == 2);
    CHECK (model.tracks().indexOf (tracks[2]) == 3);
    CHECK_FALSE (original.getParent().isValid());

    for (int i = 0; i < tracks.size(); ++i)
    {
        auto clip = tracks[i].getChildWithName (ids::Clips).getChild (0);
        REQUIRE (clip.isValid());
        CHECK (clip[ids::contentRef].toString() == sourceId);
        CHECK (model.clipStartSeconds (clip)
               == Approx (1.0 + plan.segments[(size_t) i].startSeconds));
        CHECK (model.clipLengthSeconds (clip)
               == Approx (plan.segments[(size_t) i].lengthSeconds));
        CHECK (model.clipOffsetSeconds (clip)
               == Approx (plan.segments[(size_t) i].startSeconds));
        CHECK (ProjectModel::getClipGainDb (clip) == Approx (-4.0f));
        CHECK (ProjectModel::getClipColourArgb (clip) == 0xff45aacc);
    }
    auto first = tracks[0].getChildWithName (ids::Clips).getChild (0);
    auto middle = tracks[1].getChildWithName (ids::Clips).getChild (0);
    auto last = tracks[2].getChildWithName (ids::Clips).getChild (0);
    CHECK (model.clipFadeInSeconds (first) == Approx (0.12));
    CHECK (model.clipFadeOutSeconds (middle) == Approx (0.0));
    CHECK (model.clipFadeOutSeconds (last) == Approx (0.2));

    REQUIRE (model.undo.undo());
    CHECK (model.tracks().getNumChildren() == 1);
    CHECK (original.getParent().isValid());
    REQUIRE (model.undo.redo());
    CHECK (model.tracks().getNumChildren() == 4);
}

TEST_CASE ("A fresh project has the expected skeleton")
{
    ProjectModel model;

    REQUIRE (model.state.hasType (ids::Project));
    REQUIRE (model.tracks().isValid());
    REQUIRE (model.sources().isValid());

    // One starter track so a beginner can drop audio in immediately.
    REQUIRE (model.tracks().getNumChildren() == 1);
    auto track = model.tracks().getChild (0);
    CHECK (track[ids::kind].toString() == "audio");
    CHECK (track.getChildWithName (ids::Clips).isValid());
}

TEST_CASE ("Clip and content are separate: clips reference Sources by id")
{
    ProjectModel model;
    const juce::File fakeWav ("/tmp/dishsoap-test/kick.wav");

    auto sourceId = model.addAudioSource (fakeWav);
    REQUIRE (sourceId.isNotEmpty());

    SECTION ("registering the same file twice reuses the Source")
    {
        CHECK (model.addAudioSource (fakeWav) == sourceId);
        CHECK (model.sources().getNumChildren() == 1);
    }

    SECTION ("two clips can share one Source — the basis for clone/link")
    {
        auto track = model.tracks().getChild (0);
        auto a = model.addClip (track, sourceId, 0.0, 2.0, "kick A");
        auto b = model.addClip (track, sourceId, 4.0, 2.0, "kick B");

        CHECK (a[ids::contentRef] == b[ids::contentRef]);
        CHECK (track.getChildWithName (ids::Clips).getNumChildren() == 2);

        // And the Source can be found back from a clip's reference.
        auto source = model.getSourceById (a[ids::contentRef]);
        REQUIRE (source.isValid());
        CHECK (source[ids::file].toString() == fakeWav.getFullPathName());
    }
}

TEST_CASE ("The document round-trips through save/load")
{
    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-roundtrip", ".dishsoap");

    ProjectModel model;
    auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto track    = model.addAudioTrack ("Drums");
    model.addClip (track, sourceId, 1.5, 3.25, "drum loop");
    model.setMasterGainDb (-6.0f);

    REQUIRE (model.saveTo (file));

    ProjectModel reloaded;
    REQUIRE (reloaded.loadFrom (file));

    // The reloaded tree must be property-for-property identical.
    CHECK (reloaded.state.isEquivalentTo (model.state));
    CHECK (reloaded.getMasterGainDb() == Approx (-6.0f));

    auto drums = reloaded.tracks().getChildWithProperty (ids::name, "Drums");
    REQUIRE (drums.isValid());
    auto clip = drums.getChildWithName (ids::Clips).getChild (0);
    CHECK (reloaded.clipStartSeconds  (clip) == Approx (1.5));
    CHECK (reloaded.clipLengthSeconds (clip) == Approx (3.25));
    CHECK (clip[ids::name].toString() == "drum loop");

    file.deleteFile();

    SECTION ("loading garbage fails and leaves the document untouched")
    {
        auto bad = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getNonexistentChildFile ("dishsoap-bad", ".dishsoap");
        bad.replaceWithText ("this is not a project");

        auto before = reloaded.state.createXml()->toString();
        CHECK_FALSE (reloaded.loadFrom (bad));
        CHECK (reloaded.state.createXml()->toString() == before);
        bad.deleteFile();
    }
}

TEST_CASE ("Track mix properties: sensible defaults, set, persist")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);

    // A beginner's track needs no configuration: unity, centred, audible.
    CHECK (ProjectModel::getTrackGainDb (track) == Approx (0.0f));
    CHECK (ProjectModel::getTrackPan (track)    == Approx (0.0f));
    CHECK_FALSE (ProjectModel::getTrackMute (track));
    CHECK_FALSE (ProjectModel::getTrackSolo (track));

    CHECK_FALSE (ProjectModel::getTrackArmed (track));   // arm defaults off

    model.setTrackGainDb (track, -7.5f);
    model.setTrackPan    (track, 0.25f);
    model.setTrackMute   (track, true);
    model.setTrackSolo   (track, true);
    model.setTrackArmed  (track, true);

    SECTION ("audio input routes have a legacy-safe default and clamp")
    {
        CHECK (ProjectModel::getTrackInputChannel (track) == 0);
        CHECK (ProjectModel::getTrackInputChannels (track) == 2);
        CHECK_FALSE (track.hasProperty (ids::inputChannel));
        CHECK_FALSE (track.hasProperty (ids::inputChannels));

        model.setTrackInput (track, 3, 1);
        CHECK (ProjectModel::getTrackInputChannel (track) == 3);
        CHECK (ProjectModel::getTrackInputChannels (track) == 1);

        model.setTrackInput (track, 99, 2);
        CHECK (ProjectModel::getTrackInputChannel (track)
               == ProjectModel::maxTrackInputChannels - 2);
        CHECK (ProjectModel::getTrackInputChannels (track) == 2);

        model.setTrackInput (track, 0, 2);
        CHECK_FALSE (track.hasProperty (ids::inputChannel));
        CHECK_FALSE (track.hasProperty (ids::inputChannels));
    }

    SECTION ("pan is clamped to the legal range")
    {
        model.setTrackPan (track, 3.0f);
        CHECK (ProjectModel::getTrackPan (track) == Approx (1.0f));
    }

    SECTION ("dual pan has unity defaults and independent clamped positions")
    {
        using PM = ProjectModel::TrackPanMode;
        CHECK (ProjectModel::getTrackPanMode (track) == PM::balance);
        CHECK (ProjectModel::getTrackPanLeft (track) == Approx (-1.0f));
        CHECK (ProjectModel::getTrackPanRight (track) == Approx (1.0f));

        model.setTrackPanMode (track, PM::dual);
        model.setTrackPanLeft (track, 0.35f);
        model.setTrackPanRight (track, -2.0f);
        CHECK (ProjectModel::getTrackPanMode (track) == PM::dual);
        CHECK (ProjectModel::getTrackPanLeft (track) == Approx (0.35f));
        CHECK (ProjectModel::getTrackPanRight (track) == Approx (-1.0f));

        model.setTrackPanMode (track, PM::balance);
        CHECK (ProjectModel::getTrackPanMode (track) == PM::balance);
        CHECK_FALSE (track.hasProperty (ids::panMode));
    }

    SECTION ("values survive a save/load round-trip")
    {
        model.setTrackInput (track, 5, 1);
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-mix", ".dishsoap");
        REQUIRE (model.saveTo (file));

        ProjectModel reloaded;
        REQUIRE (reloaded.loadFrom (file));
        auto t = reloaded.tracks().getChild (0);
        CHECK (ProjectModel::getTrackGainDb (t) == Approx (-7.5f));
        CHECK (ProjectModel::getTrackPan (t)    == Approx (0.25f));
        CHECK (ProjectModel::getTrackMute (t));
        CHECK (ProjectModel::getTrackSolo (t));
        CHECK (ProjectModel::getTrackArmed (t));
        CHECK (ProjectModel::getTrackInputChannel (t) == 5);
        CHECK (ProjectModel::getTrackInputChannels (t) == 1);
        file.deleteFile();
    }
}

TEST_CASE ("Audio tracks persist bus and master resample sources",
           "[model][record][routing]")
{
    ProjectModel model;
    auto destination = model.tracks().getChild (0);
    auto bus = model.addBusTrack ("Print bus");

    model.setTrackRecordSource (destination, "master");
    CHECK (ProjectModel::getTrackRecordSource (destination) == "master");

    model.setTrackRecordSource (destination, bus[ids::id].toString());
    CHECK (ProjectModel::getTrackRecordSource (destination) == bus[ids::id].toString());

    SECTION ("choosing hardware clears the internal source")
    {
        model.setTrackInput (destination, 2, 1);
        CHECK (ProjectModel::getTrackRecordSource (destination).isEmpty());
        CHECK (ProjectModel::getTrackInputChannel (destination) == 2);
    }

    SECTION ("invalid source kinds are rejected")
    {
        auto midi = model.addMidiTrack ("Not a bus");
        model.setTrackRecordSource (destination, midi[ids::id].toString());
        CHECK (ProjectModel::getTrackRecordSource (destination) == bus[ids::id].toString());
    }

    SECTION ("deleting the source falls back to hardware and undo restores it")
    {
        model.undo.beginNewTransaction ("Delete print bus");
        model.removeTrack (bus);
        CHECK (ProjectModel::getTrackRecordSource (destination).isEmpty());
        REQUIRE (model.undo.undo());
        CHECK (ProjectModel::getTrackRecordSource (destination) == bus[ids::id].toString());
    }

    SECTION ("the source survives project save and load")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-resample-source", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel loaded;
        REQUIRE (loaded.loadFrom (file));
        auto restored = loaded.tracks().getChild (0);
        CHECK (ProjectModel::getTrackRecordSource (restored) == bus[ids::id].toString());
        file.deleteFile();
    }
}

TEST_CASE ("Render order: feeders render before the buses they feed")
{
    SECTION ("chain  0→bus(2), 1→bus(2), 2→master")
    {
        auto r = routing::computeRenderOrder ({ 2, 2, -1 });
        REQUIRE (r.order.size() == 3);
        CHECK_FALSE (r.brokeCycle);

        auto pos = [&] (int track)
        {
            return std::find (r.order.begin(), r.order.end(), track) - r.order.begin();
        };
        CHECK (pos (0) < pos (2));
        CHECK (pos (1) < pos (2));
        REQUIRE (r.levels.size() == 2);
        CHECK (r.levels[0] == std::vector<int> { 0, 1 });
        CHECK (r.levels[1] == std::vector<int> { 2 });
    }

    SECTION ("send edges order returns after their senders")
    {
        //  0→master with a send to return 1; 1→master
        auto r = routing::computeRenderOrder ({ -1, -1 }, { { 0, 1 } });
        CHECK (r.order == std::vector<int> { 0, 1 });
        CHECK (r.levels == std::vector<std::vector<int>> { { 0 }, { 1 } });
    }

    SECTION ("a cycle is broken rather than hanging")
    {
        //  0→1, 1→0 — impossible; must still emit both and flag it
        auto r = routing::computeRenderOrder ({ 1, 0 });
        REQUIRE (r.order.size() == 2);
        CHECK (r.brokeCycle);
        REQUIRE (r.levels.size() == 2);
        CHECK (r.levels[0].size() == 1);
        CHECK (r.levels[1].size() == 1);
    }

    SECTION ("signed track advance is normalized without changing relative timing")
    {
        // Raw delays are -50, +50, +10 samples. The shared 50-sample safety
        // delay makes them 0, 100, 60: every pairwise offset is preserved.
        auto p = routing::planTrackDelays ({ 100, 0, 20 }, { -150, 50, -10 },
                                           { true, true, true }, 1000);
        CHECK (p.globalAdvanceCompensation == 50);
        CHECK (p.delaySamples == std::vector<int> { 0, 100, 60 });
        CHECK_FALSE (p.clipped);
    }

    SECTION ("inactive graph nodes remain delay-free and capacity is reported")
    {
        auto p = routing::planTrackDelays ({ 0, 20 }, { 999, 999 },
                                           { false, true }, 100);
        CHECK (p.delaySamples == std::vector<int> { 0, 100 });
        CHECK (p.clipped);
    }
}

TEST_CASE ("Automation evaluation: flat ends, linear middles")
{
    const std::vector<automation::Point> lane {
        { 1.0, 0.0f }, { 3.0, -12.0f }
    };

    CHECK (automation::evaluate (lane, 0.0) == Approx (0.0f));     // before → first
    CHECK (automation::evaluate (lane, 1.0) == Approx (0.0f));
    CHECK (automation::evaluate (lane, 2.0) == Approx (-6.0f));    // halfway
    CHECK (automation::evaluate (lane, 3.0) == Approx (-12.0f));
    CHECK (automation::evaluate (lane, 99.) == Approx (-12.0f));   // after → last
    CHECK (automation::evaluate ({}, 1.0)   == Approx (0.0f));     // empty → 0
}

TEST_CASE ("Automation curves: a segment bend reshapes the middle but pins the ends")
{
    using automation::Point;
    using automation::evaluate;
    using automation::shapeFraction;

    SECTION ("shapeFraction is identity at 0, pins endpoints, stays monotonic")
    {
        for (float c : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
        {
            CHECK (shapeFraction (0.0f, c) == Approx (0.0f).margin (1e-5));
            CHECK (shapeFraction (1.0f, c) == Approx (1.0f).margin (1e-5));
            float prev = -1.0f;
            for (int i = 0; i <= 20; ++i)
            {
                const float y = shapeFraction ((float) i / 20.0f, c);
                CHECK (y >= prev - 1e-4f);   // non-decreasing
                prev = y;
            }
        }
        CHECK (shapeFraction (0.5f, 0.0f) == Approx (0.5f));   // straight stays straight
    }

    SECTION ("positive curve eases in (below the line), negative eases out (above)")
    {
        const std::vector<Point> easeIn  { { 0.0,  0.0f,  0.8f }, { 4.0, 1.0f } };
        const std::vector<Point> easeOut { { 0.0,  0.0f, -0.8f }, { 4.0, 1.0f } };
        // At the midpoint a straight line would read 0.5.
        CHECK (evaluate (easeIn,  2.0) < 0.5f);
        CHECK (evaluate (easeOut, 2.0) > 0.5f);
        // Endpoints still land exactly on the breakpoints.
        CHECK (evaluate (easeIn,  0.0) == Approx (0.0f));
        CHECK (evaluate (easeIn,  4.0) == Approx (1.0f));
    }

    SECTION ("the curve belongs to the segment leaving the earlier point")
    {
        // Bend on the first point only affects the first segment.
        const std::vector<Point> lane { { 0.0, 0.0f, 0.9f }, { 2.0, 1.0f, 0.0f }, { 4.0, 0.0f } };
        CHECK (evaluate (lane, 1.0) < 0.5f);                 // first segment is bent
        CHECK (evaluate (lane, 3.0) == Approx (0.5f));       // second segment is straight
    }
}

TEST_CASE ("Routing model: outputs, sends, bus/return tracks")
{
    ProjectModel model;
    auto audio = model.tracks().getChild (0);
    auto bus   = model.addBusTrack ("Drum Bus");
    auto ret   = model.addReturnTrack ("Reverb Return");

    CHECK (bus[ids::kind].toString() == "bus");
    CHECK (ret[ids::kind].toString() == "return");

    // Default output is master ("").
    CHECK (ProjectModel::getTrackOutput (audio).isEmpty());

    model.setTrackOutput (audio, bus[ids::id]);
    CHECK (ProjectModel::getTrackOutput (audio) == bus[ids::id].toString());

    auto send = model.addSend (audio, ret[ids::id]);
    REQUIRE (send.isValid());
    CHECK ((float) send[ids::level] == Approx (-6.0f));
    CHECK (send[ids::prePost].toString() == "post");
    CHECK ((bool) send[ids::on]);

    SECTION ("adding the same destination twice reuses the send")
    {
        CHECK (model.addSend (audio, ret[ids::id]) == send);
        CHECK (ProjectModel::getSends (audio).getNumChildren() == 1);
    }

    SECTION ("routing round-trips through save/load")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-routing", ".dishsoap");
        REQUIRE (model.saveTo (file));

        ProjectModel reloaded;
        REQUIRE (reloaded.loadFrom (file));
        CHECK (reloaded.state.isEquivalentTo (model.state));
        file.deleteFile();
    }
}

TEST_CASE ("Reordering tracks preserves id-based routing")
{
    ProjectModel model;
    auto a   = model.tracks().getChild (0);      // the starter audio track
    auto bus = model.addBusTrack ("Drum Bus");
    auto b   = model.addAudioTrack ("B");
    const auto aId = a[ids::id].toString();
    const auto busId = bus[ids::id].toString();

    // a feeds the bus, and sends to itself-independent target order.
    model.setTrackOutput (a, busId);
    REQUIRE (ProjectModel::getTrackOutput (a) == busId);
    REQUIRE (model.tracks().getNumChildren() == 3);

    SECTION ("move changes order but routing ids still resolve")
    {
        model.undo.beginNewTransaction ("Reorder");
        model.moveTrack (0, 2);                  // a: index 0 -> 2

        CHECK (model.tracks().getChild (2)[ids::id].toString() == aId);
        CHECK (model.tracks().getChild (0)[ids::id].toString() == busId);
        // Output still points at the bus by id — not rewired by the move.
        CHECK (ProjectModel::getTrackOutput (model.tracks().getChild (2)) == busId);

        model.undo.undo();
        CHECK (model.tracks().getChild (0)[ids::id].toString() == aId);
    }

    SECTION ("out-of-range and no-op moves do nothing")
    {
        model.moveTrack (0, 0);
        model.moveTrack (-1, 2);
        model.moveTrack (0, 99);
        CHECK (model.tracks().getChild (0)[ids::id].toString() == aId);
        CHECK (model.tracks().getNumChildren() == 3);
    }
}

TEST_CASE ("MIDI controller lanes: container, keyed lanes, sorted points, migration")
{
    ProjectModel model;
    auto sourceId = model.addMidiSource();
    auto source   = model.getSourceById (sourceId);

    // A fresh MIDI Source has a Controllers container.
    REQUIRE (ProjectModel::getControllers (source).isValid());

    SECTION ("lanes are keyed by paramRef; points stay sorted; reuse the automation ops")
    {
        auto cc74 = model.getOrCreateControllerLane (source, "cc74");
        auto bend = model.getOrCreateControllerLane (source, "pitchbend");
        CHECK (cc74 != bend);
        // Same paramRef returns the same lane (no duplicate).
        CHECK (model.getOrCreateControllerLane (source, "cc74") == cc74);
        CHECK (ProjectModel::getControllers (source).getNumChildren() == 2);

        // Points reuse the (lane-agnostic) automation point ops; inserted out of order.
        model.addAutomationPoint (cc74, 2.0, 0.9f);
        model.addAutomationPoint (cc74, 0.5, 0.1f);
        model.addAutomationPoint (cc74, 1.0, 0.5f);
        REQUIRE (cc74.getNumChildren() == 3);
        CHECK (model.pointTimeSeconds (cc74.getChild (0)) == Approx (0.5));
        CHECK (model.pointTimeSeconds (cc74.getChild (1)) == Approx (1.0));
        CHECK (model.pointTimeSeconds (cc74.getChild (2)) == Approx (2.0));

        // Thinned live write replaces neighbours inside the window.
        model.writeAutomationPoint (cc74, 1.02, 0.6f, 0.1);
        CHECK (cc74.getNumChildren() == 3);   // the 1.0 point was replaced, not added
    }

    SECTION ("a legacy MIDI Source with no Controllers node get-or-creates cleanly")
    {
        auto legacy = source;
        legacy.removeChild (ProjectModel::getControllers (legacy), nullptr);
        REQUIRE (! ProjectModel::getControllers (legacy).isValid());
        auto lane = model.getOrCreateControllerLane (legacy, "cc1");
        CHECK (lane.isValid());
        CHECK (ProjectModel::getControllers (legacy).isValid());
    }

    SECTION ("controller lanes survive save/load")
    {
        auto lane = model.getOrCreateControllerLane (source, "pitchbend");
        model.addAutomationPoint (lane, 1.0, 0.75f);
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-cc", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel reloaded;
        REQUIRE (reloaded.loadFrom (file));
        auto src2 = reloaded.getSourceById (sourceId);
        auto lane2 = ProjectModel::getControllerLane (src2, "pitchbend");
        REQUIRE (lane2.isValid());
        CHECK (lane2.getNumChildren() == 1);
        CHECK ((float) lane2.getChild (0)[ids::value] == Approx (0.75f));
        file.deleteFile();
    }

    SECTION ("generic point editing keeps controller source time across tempo changes")
    {
        // Arrangement time after this change no longer has a 1:1 mapping to
        // the MIDI Source's base-tempo time. CC editing must use the latter,
        // just like notes in the same Source do.
        model.addTempoPoint (2.0, 60.0);
        auto lane = model.getOrCreateControllerLane (source, "cc11");
        auto point = model.addAutomationPoint (lane, 2.0, 0.25f);
        REQUIRE (point.isValid());
        CHECK ((double) point[ids::time] == Approx (4.0));
        CHECK (model.pointTimeSeconds (point) == Approx (2.0));

        model.moveAutomationPoint (point, 3.0, 0.75f);
        CHECK ((double) point[ids::time] == Approx (6.0));
        CHECK (model.pointTimeSeconds (point) == Approx (3.0));

        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("dishsoap-tempo-safe-cc", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel reloaded;
        REQUIRE (reloaded.loadFrom (file));
        auto restored = ProjectModel::getControllerLane (
            reloaded.getSourceById (sourceId), "cc11");
        REQUIRE (restored.getNumChildren() == 1);
        auto restoredPoint = restored.getChild (0);
        CHECK ((double) restoredPoint[ids::time] == Approx (6.0));
        CHECK (reloaded.pointTimeSeconds (restoredPoint) == Approx (3.0));
        CHECK ((float) restoredPoint[ids::value] == Approx (0.75f));
        file.deleteFile();
    }

    SECTION ("controller edits are bounded before save and channel pitch bend stays 14-bit")
    {
        auto cc = model.getOrCreateControllerLane (source, "cc1");
        auto point = model.addAutomationPoint (cc, -2.0, -0.5f);
        REQUIRE (point.isValid());
        CHECK (model.pointTimeSeconds (point) == Approx (0.0));
        CHECK ((float) point[ids::value] == Approx (0.0f));
        model.moveAutomationPoint (point, -1.0, 1.5f);
        CHECK (model.pointTimeSeconds (point) == Approx (0.0));
        CHECK ((float) point[ids::value] == Approx (1.0f));

        auto bend = model.getOrCreateControllerLane (
            source, ProjectModel::controllerParamRef ("pitchbend", 7));
        model.addControllerPointBeats (bend, 0.0, 0.5000f);
        model.addControllerPointBeats (bend, 0.5, 0.5010f);
        const auto rendered = ProjectModel::renderControllerLane (bend, 0.0, 1.0, 0.5);
        CHECK (rendered.size() >= 2);
        CHECK_FALSE (ProjectModel::controllerToMidi (
            "cc1", std::numeric_limits<float>::quiet_NaN()).has_value());
    }

    SECTION ("polyphonic pressure round-trips as a note-keyed lane")
    {
        const auto message = ProjectModel::controllerToMidi ("keypress60", 0.75f);
        REQUIRE (message.has_value());
        REQUIRE (message->isAftertouch());
        CHECK (message->getChannel() == 1);
        CHECK (message->getNoteNumber() == 60);
        CHECK (message->getAfterTouchValue() == 95);
        juce::String paramRef;
        float value = 0.0f;
        REQUIRE (ProjectModel::midiToController (*message, paramRef, value));
        CHECK (paramRef == "keypress60");
        CHECK (value == Approx (95.0f / 127.0f));

        // Hand-edited project data cannot construct an invalid MIDI message.
        const auto clamped = ProjectModel::controllerToMidi ("keypress999", 1.0f);
        REQUIRE (clamped.has_value());
        CHECK (clamped->getNoteNumber() == 127);
        CHECK_FALSE (ProjectModel::controllerToMidi ("keypress", 1.0f).has_value());
        CHECK_FALSE (ProjectModel::controllerToMidi ("keypressoops", 1.0f).has_value());
        CHECK_FALSE (ProjectModel::controllerToMidi ("cc", 1.0f).has_value());
        CHECK_FALSE (ProjectModel::controllerToMidi ("cc-1", 1.0f).has_value());
    }

    SECTION ("channel-aware lanes remain distinct and survive save/load")
    {
        const auto ref = ProjectModel::controllerParamRef ("cc74", 7);
        CHECK (ref == "ch7:cc74");
        CHECK (ProjectModel::controllerBaseParamRef (ref) == "cc74");
        CHECK (ProjectModel::controllerChannel (ref) == 7);
        const auto message = ProjectModel::controllerToMidi (ref, 0.5f);
        REQUIRE (message.has_value());
        REQUIRE (message->isController());
        CHECK (message->getChannel() == 7);
        CHECK (message->getControllerNumber() == 74);

        auto channelLane = model.getOrCreateControllerLane (source, ref);
        model.addControllerPointBeats (channelLane, 0.5, 0.25f);
        CHECK (channelLane != model.getOrCreateControllerLane (source, "cc74"));

        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-channel-cc", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel reloaded;
        REQUIRE (reloaded.loadFrom (file));
        auto restored = ProjectModel::getControllerLane (
            reloaded.getSourceById (sourceId), ref);
        REQUIRE (restored.isValid());
        CHECK (restored.getNumChildren() == 1);
        const auto restoredMessage = ProjectModel::controllerToMidi (
            restored[ids::paramRef].toString(), 0.5f);
        REQUIRE (restoredMessage.has_value());
        CHECK (restoredMessage->getChannel() == 7);
        file.deleteFile();
    }

    SECTION ("curves render smoothly but collapse duplicate MIDI values")
    {
        auto lane = model.getOrCreateControllerLane (source, "cc74");
        auto first = model.addControllerPointBeats (lane, 0.0, 0.0f);
        model.addControllerPointBeats (lane, 1.0, 1.0f);
        model.setAutomationPointCurve (first, 1.0f); // strong ease-in
        const auto rendered = ProjectModel::renderControllerLane (lane, 0.0, 1.0, 0.25);
        REQUIRE (rendered.size() >= 4);
        CHECK (rendered.front().quarter == Approx (0.0));
        // At half-way, ease-in remains below a straight 0.5 ramp.
        auto middle = std::find_if (rendered.begin(), rendered.end(), [] (const auto& p)
        { return std::abs (p.quarter - 0.5) < 1.0e-9; });
        REQUIRE (middle != rendered.end());
        CHECK (middle->value < 0.25f);
        for (size_t i = 1; i < rendered.size(); ++i)
            CHECK (juce::roundToInt (rendered[i - 1].value * 127.0f)
                   != juce::roundToInt (rendered[i].value * 127.0f));
    }

    SECTION ("manual thinning preserves endpoints and authored curve anchors")
    {
        auto lane = model.getOrCreateControllerLane (source, "cc1");
        model.addControllerPointBeats (lane, 0.0, 0.0f);
        model.addControllerPointBeats (lane, 0.25, 0.251f);
        auto anchor = model.addControllerPointBeats (lane, 0.5, 0.5f);
        model.addControllerPointBeats (lane, 0.75, 0.749f);
        model.addControllerPointBeats (lane, 1.0, 1.0f);
        model.setAutomationPointCurve (anchor, 0.5f);
        model.undo.beginNewTransaction ("thin");
        CHECK (model.thinControllerLane (lane, 2.0f / 127.0f) == 2);
        REQUIRE (lane.getNumChildren() == 3);
        CHECK (lane.getChild (1) == anchor);
        REQUIRE (model.undo.undo());
        CHECK (lane.getNumChildren() == 5);
    }
}

TEST_CASE ("Automation lanes: sorted points, move, thinning writes")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    auto lane  = model.getOrCreateLane (track, ids::gainDb);

    SECTION ("asking again returns the same lane")
    {
        CHECK (model.getOrCreateLane (track, ids::gainDb) == lane);
        CHECK (ProjectModel::getLane (track, ids::gainDb) == lane);
    }

    // Insert out of order; children must come out sorted.
    model.addAutomationPoint (lane, 4.0, -20.0f);
    model.addAutomationPoint (lane, 1.0, 0.0f);
    auto mid = model.addAutomationPoint (lane, 2.5, -10.0f);

    REQUIRE (lane.getNumChildren() == 3);
    CHECK (model.pointTimeSeconds (lane.getChild (0)) == Approx (1.0));
    CHECK (model.pointTimeSeconds (lane.getChild (1)) == Approx (2.5));
    CHECK (model.pointTimeSeconds (lane.getChild (2)) == Approx (4.0));

    SECTION ("moving a point keeps the lane sorted")
    {
        model.moveAutomationPoint (mid, 5.0, -10.0f);
        CHECK (model.pointTimeSeconds (lane.getChild (2)) == Approx (5.0));
    }

    SECTION ("write-mode replaces points inside the window")
    {
        model.writeAutomationPoint (lane, 2.51, -11.0f);   // lands on `mid`
        CHECK (lane.getNumChildren() == 3);                // replaced, not added
        CHECK ((float) lane.getChild (1)[ids::value] == Approx (-11.0f));
    }

    SECTION ("undo removes a point again")
    {
        model.undo.beginNewTransaction();
        model.addAutomationPoint (lane, 9.0, 3.0f);
        CHECK (lane.getNumChildren() == 4);
        model.undo.undo();
        CHECK (lane.getNumChildren() == 3);
    }

    SECTION ("manual simplification uses native values and preserves curve anchors")
    {
        model.setAutomationPointCurve (mid, 0.5f);
        model.addAutomationPoint (lane, 3.25, -15.02f);
        model.undo.beginNewTransaction ("simplify ordinary automation");
        CHECK (model.thinAutomationLane (lane, 0.1f) == 1);
        REQUIRE (lane.getNumChildren() == 3);
        CHECK (lane.getChild (1) == mid);
        REQUIRE (model.undo.undo());
        CHECK (lane.getNumChildren() == 4);
    }
}

TEST_CASE ("Clip automation is local and survives trim, split, copy and undo")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/envelope.wav"));
    auto clip = model.addClip (track, sourceId, 2.0, 4.0, "enveloped take");

    auto startPoint = model.addClipAutomationPoint (clip, ids::gainDb.toString(), 0.0, -6.0f);
    auto middlePoint = model.addClipAutomationPoint (clip, ids::gainDb.toString(), 1.0, -3.0f);
    auto endPoint = model.addClipAutomationPoint (clip, ids::gainDb.toString(), 3.0, 0.0f);
    auto panPoint = model.addClipAutomationPoint (clip, ids::pan.toString(), 2.0, 9.0f);

    auto gainLane = ProjectModel::getClipLane (clip, ids::gainDb.toString());
    REQUIRE (gainLane.isValid());
    REQUIRE (gainLane.getNumChildren() == 3);
    CHECK (model.clipAutomationPointSeconds (clip, startPoint) == Approx (0.0));
    CHECK (model.clipAutomationPointSeconds (clip, middlePoint) == Approx (1.0));
    CHECK ((float) panPoint[ids::value] == Approx (1.0f));

    SECTION ("point moves remain sorted and clamp to the visible clip")
    {
        model.moveClipAutomationPoint (clip, endPoint, 0.5, -30.0f);
        CHECK (gainLane.getChild (1) == endPoint);
        CHECK (model.clipAutomationPointSeconds (clip, endPoint) == Approx (0.5));
        CHECK ((float) endPoint[ids::value] == Approx (-24.0f));
    }

    SECTION ("left trim rebases without destroying hidden points")
    {
        model.undo.beginNewTransaction ("trim envelope");
        model.trimClip (clip, 3.0, 3.0, 1.0);
        CHECK (model.clipAutomationPointSeconds (clip, startPoint) == Approx (-1.0));
        CHECK (model.clipAutomationPointSeconds (clip, middlePoint) == Approx (0.0));

        model.trimClip (clip, 2.0, 4.0, 0.0);
        CHECK (model.clipAutomationPointSeconds (clip, startPoint) == Approx (0.0));
        CHECK (model.clipAutomationPointSeconds (clip, middlePoint) == Approx (1.0));
        REQUIRE (model.undo.undo());
        CHECK (model.clipStartSeconds (clip) == Approx (2.0));
    }

    SECTION ("split rebases the right envelope and copy retains it")
    {
        auto right = model.splitClip (clip, 4.0);
        REQUIRE (right.isValid());
        auto rightGain = ProjectModel::getClipLane (right, ids::gainDb.toString());
        REQUIRE (rightGain.isValid());
        REQUIRE (rightGain.getNumChildren() == 3);
        auto rightEnd = rightGain.getChildWithProperty (ids::value, 0.0f);
        REQUIRE (rightEnd.isValid());
        CHECK (model.clipAutomationPointSeconds (right, rightEnd) == Approx (1.0));

        auto copy = model.duplicateClipCopy (right);
        auto copiedGain = ProjectModel::getClipLane (copy, ids::gainDb.toString());
        REQUIRE (copiedGain.isValid());
        CHECK (copiedGain.getNumChildren() == rightGain.getNumChildren());
        CHECK ((float) copiedGain.getChild (2)[ids::value]
               == Approx ((float) rightGain.getChild (2)[ids::value]));

        auto clone = model.duplicateClipClone (right);
        auto clonedGain = ProjectModel::getClipLane (clone, ids::gainDb.toString());
        REQUIRE (clonedGain.isValid());
        CHECK (clonedGain.getNumChildren() == rightGain.getNumChildren());
    }

    SECTION ("lanes clear independently")
    {
        model.undo.beginNewTransaction ("clear pan envelope");
        model.clearClipAutomationLane (clip, ids::pan.toString());
        CHECK (! ProjectModel::getClipLane (clip, ids::pan.toString()).isValid());
        CHECK (ProjectModel::getClipLane (clip, ids::gainDb.toString()).isValid());
        REQUIRE (model.undo.undo());
        CHECK (ProjectModel::getClipLane (clip, ids::pan.toString()).isValid());
    }
}

TEST_CASE ("Rendered clip region replaces only its middle and resets printed properties")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto originalSourceId = model.addAudioSource (
        juce::File ("/tmp/dishsoap-test/original-region.wav"));
    auto clip = model.addClip (track, originalSourceId, 2.0, 6.0, "long take");
    model.setClipGainDb (clip, -6.0f);
    model.setClipFades (clip, 0.5, 0.75);
    model.setClipFollowTempo (clip, true);
    model.setClipStretchRatio (clip, 2.0);
    model.addClipAutomationPoint (clip, ids::gainDb.toString(), 1.0, -3.0f);
    model.addClipAutomationPoint (clip, ids::pan.toString(), 2.0, 0.5f);
    auto linked = model.duplicateClipClone (clip);

    model.undo.beginNewTransaction ("render middle");
    auto rendered = model.replaceClipRegionWithRender (
        clip, juce::File ("/tmp/dishsoap-test/rendered-region.wav"), 1.0, 4.0);
    REQUIRE (rendered.isValid());
    auto clips = track.getChildWithName (ids::Clips);
    REQUIRE (clips.getNumChildren() == 4); // left + render + right + pre-existing clone
    CHECK (model.clipStartSeconds (rendered) == Approx (3.0));
    CHECK (model.clipLengthSeconds (rendered) == Approx (3.0));
    CHECK (model.clipOffsetSeconds (rendered) == Approx (0.0));
    CHECK (ProjectModel::getClipGainDb (rendered) == Approx (0.0f));
    CHECK (model.clipFadeInSeconds (rendered) == Approx (0.0));
    CHECK (model.clipFadeOutSeconds (rendered) == Approx (0.0));
    CHECK_FALSE (ProjectModel::getClipFollowTempo (rendered));
    CHECK (ProjectModel::getClipStretchRatio (rendered) == Approx (1.0));
    CHECK_FALSE (ProjectModel::getClipLane (rendered, ids::gainDb.toString()).isValid());
    CHECK_FALSE (ProjectModel::getClipLane (rendered, ids::pan.toString()).isValid());
    CHECK (rendered[ids::contentRef].toString() != originalSourceId);
    CHECK (linked[ids::contentRef].toString() == originalSourceId);
    CHECK (model.countSourceRefs (originalSourceId) == 3); // left, right, linked clone

    REQUIRE (model.undo.undo());
    REQUIRE (clips.getNumChildren() == 2);
    CHECK (model.clipStartSeconds (clip) == Approx (2.0));
    CHECK (model.clipLengthSeconds (clip) == Approx (6.0));
    CHECK (model.sources().getNumChildren() == 1);

    SECTION ("whole-clip replacement collects an unreferenced original source")
    {
        ProjectModel isolated;
        auto isolatedTrack = isolated.tracks().getChild (0);
        const auto sourceId = isolated.addAudioSource (
            juce::File ("/tmp/dishsoap-test/whole-original.wav"));
        auto whole = isolated.addClip (isolatedTrack, sourceId, 0.0, 2.0, "whole");
        isolated.undo.beginNewTransaction ("render whole");
        auto result = isolated.replaceClipRegionWithRender (
            whole, juce::File ("/tmp/dishsoap-test/whole-render.wav"), 0.0, 2.0);
        REQUIRE (result.isValid());
        CHECK (! isolated.getSourceById (sourceId).isValid());
        CHECK (isolated.sources().getNumChildren() == 1);
        REQUIRE (isolated.undo.undo());
        CHECK (isolated.getSourceById (sourceId).isValid());
        CHECK (isolated.sources().getNumChildren() == 1);
    }
}

TEST_CASE ("Copy duplicates the Source; clone shares it")
{
    ProjectModel model;
    auto track    = model.tracks().getChild (0);
    auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto clip     = model.addClip (track, sourceId, 0.0, 2.0, "loop");

    SECTION ("copy → independent Source, name travels")
    {
        auto copy = model.duplicateClipCopy (clip);
        CHECK (copy[ids::name].toString() == "loop");
        CHECK (copy[ids::contentRef] != clip[ids::contentRef]);
        CHECK (model.sources().getNumChildren() == 2);
        CHECK (model.clipStartSeconds (copy) == Approx (2.0));   // placed right after
    }

    SECTION ("clone → shared Source, name travels")
    {
        auto clone = model.duplicateClipClone (clip);
        CHECK (clone[ids::name].toString() == "loop");
        CHECK (clone[ids::contentRef] == clip[ids::contentRef]);
        CHECK (model.sources().getNumChildren() == 1);
        CHECK (model.countSourceRefs (sourceId) == 2);
    }
}

TEST_CASE ("Removing the last referencing clip GCs the Source")
{
    ProjectModel model;
    auto track    = model.tracks().getChild (0);
    auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto clip     = model.addClip (track, sourceId, 0.0, 2.0, "loop");

    SECTION ("sole clip removed → Source goes too (and undo restores both)")
    {
        model.undo.beginNewTransaction();
        model.removeClip (clip);
        CHECK (model.sources().getNumChildren() == 0);

        model.undo.undo();
        CHECK (model.sources().getNumChildren() == 1);
        CHECK (track.getChildWithName (ids::Clips).getNumChildren() == 1);
    }

    SECTION ("a clone keeps the Source alive")
    {
        model.duplicateClipClone (clip);
        model.removeClip (clip);
        CHECK (model.sources().getNumChildren() == 1);
    }

    SECTION ("a tray entry keeps the Source alive")
    {
        model.stashClipToTray (clip);
        model.removeClip (clip);
        CHECK (model.sources().getNumChildren() == 1);
    }
}

TEST_CASE ("Clip tray: stash keeps the original; place returns a working clip")
{
    ProjectModel model;
    auto track    = model.tracks().getChild (0);
    auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto clip     = model.addClip (track, sourceId, 1.0, 2.0, "groove");
    model.setClipFades (clip, 0.1, 0.2);

    auto trayClip = model.stashClipToTray (clip);

    // The original is untouched; the tray entry carries name + settings.
    CHECK (track.getChildWithName (ids::Clips).getNumChildren() == 1);
    CHECK (trayClip[ids::name].toString() == "groove");
    CHECK (model.clipLengthSeconds (trayClip) == Approx (2.0));
    CHECK (model.clipFadeInSeconds (trayClip) == Approx (0.1));

    SECTION ("place as clone → shares the Source")
    {
        auto placed = model.placeTrayClip (trayClip, track, 5.0, true);
        CHECK (placed[ids::contentRef].toString() == sourceId);
        CHECK (placed[ids::name].toString() == "groove");
        CHECK (model.clipStartSeconds (placed) == Approx (5.0));
        CHECK (model.sources().getNumChildren() == 1);
    }

    SECTION ("place as copy → independent Source")
    {
        auto placed = model.placeTrayClip (trayClip, track, 5.0, false);
        CHECK (placed[ids::contentRef].toString() != sourceId);
        CHECK (model.sources().getNumChildren() == 2);
    }

    SECTION ("legacy tray entries migrate into the launcher on load")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-tray", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel reloaded;
        REQUIRE (reloaded.loadFrom (file));

        // The tray node is retired; its entry became a launcher slot on the
        // first audio track, first free scene row, name + settings carried.
        CHECK (! reloaded.clipTray().isValid());
        REQUIRE (reloaded.clipLauncher().getNumChildren() == 1);
        auto slot = reloaded.clipLauncher().getChild (0);
        CHECK (slot[ids::name].toString() == "groove");
        CHECK ((int) slot[ids::sceneIndex] == 0);
        CHECK (slot[ids::trackRef].toString()
               == reloaded.tracks().getChild (0)[ids::id].toString());
        CHECK (reloaded.clipLengthSeconds (slot) == Approx (2.0));
        file.deleteFile();
    }

    SECTION ("legacy MIDI tray migration preserves clip-local state")
    {
        auto midiTrack = model.addMidiTrack ("Legacy patterns");
        const auto midiSourceId = model.addMidiSource();
        auto midiSource = model.getSourceById (midiSourceId);
        model.addNote (midiSource, 36, 0.0, 0.25, 0.9f);
        model.addDrumVariation (midiSource, 0);

        auto midiClip = model.addClip (midiTrack, midiSourceId, 4.0, 4.0, "Old pattern");
        model.setMidiClipSourceLoopLengthSeconds (midiClip, 1.0);
        model.setDrumPatternChain (midiClip, { 0, 1, 0, 1 });
        model.setDrumPatternEdit (midiClip, 1);
        model.addClipAutomationPoint (midiClip, ids::gainDb.toString(), 0.25, -4.0f);
        const auto rawLength = midiClip[ids::length];
        const auto rawLoop = midiClip[ids::loopLength];
        model.stashClipToTray (midiClip);

        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("dishsoap-midi-tray", ".dishsoap");
        REQUIRE (model.saveTo (file));

        ProjectModel reloaded;
        REQUIRE (reloaded.loadFrom (file));
        REQUIRE (! reloaded.clipTray().isValid());
        auto slot = reloaded.launcherSlotAt (midiTrack[ids::id].toString(), 0);
        REQUIRE (slot.isValid());
        CHECK (slot[ids::length] == rawLength);
        CHECK (slot[ids::loopLength] == rawLoop);
        CHECK (reloaded.getDrumPatternChain (slot) == std::vector<int> { 0, 1, 0, 1 });
        CHECK (reloaded.getDrumPatternEdit (slot) == 1);
        CHECK (ProjectModel::getClipLane (slot, ids::gainDb.toString()).isValid());

        auto placed = reloaded.placeLauncherSlot (
            slot, reloaded.getTrackById (midiTrack[ids::id].toString()), 12.0, true);
        REQUIRE (placed.isValid());
        CHECK (placed[ids::loopLength] == rawLoop);
        CHECK (reloaded.getDrumPatternChain (placed) == std::vector<int> { 0, 1, 0, 1 });
        CHECK (ProjectModel::getClipLane (placed, ids::gainDb.toString()).isValid());
        file.deleteFile();
    }
}

TEST_CASE ("Clip launcher: slots stash, replace, place, GC and undo")
{
    ProjectModel model;
    auto track    = model.tracks().getChild (0);
    const auto trackId = track[ids::id].toString();
    auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto clip     = model.addClip (track, sourceId, 1.0, 2.0, "groove");

    model.undo.beginNewTransaction ("Add to launcher");
    auto slot = model.addLauncherSlot (clip, trackId, 0);

    // The original stays on the timeline; the slot carries the cell + content.
    CHECK (track.getChildWithName (ids::Clips).getNumChildren() == 1);
    CHECK (slot[ids::name].toString() == "groove");
    CHECK ((int) slot[ids::sceneIndex] == 0);
    CHECK (model.launcherSlotAt (trackId, 0) == slot);
    CHECK (model.firstFreeScene (trackId) == 1);

    SECTION ("stashing into an occupied cell replaces it")
    {
        auto clip2 = model.addClip (track, sourceId, 6.0, 1.0, "fill");
        model.addLauncherSlot (clip2, trackId, 0);
        CHECK (model.clipLauncher().getNumChildren() == 1);
        CHECK (model.launcherSlotAt (trackId, 0)[ids::name].toString() == "fill");
    }

    SECTION ("a slot keeps the Source alive; removing both GCs it")
    {
        model.removeClip (clip);
        CHECK (model.sources().getNumChildren() == 1);   // slot still references it
        model.removeLauncherSlot (slot);
        CHECK (model.sources().getNumChildren() == 0);   // last ref gone -> GC
    }

    SECTION ("place as clone shares the Source; as copy forks it")
    {
        auto placed = model.placeLauncherSlot (slot, track, 5.0, true);
        CHECK (placed[ids::contentRef].toString() == sourceId);
        CHECK (model.sources().getNumChildren() == 1);

        auto copied = model.placeLauncherSlot (slot, track, 9.0, false);
        CHECK (copied[ids::contentRef].toString() != sourceId);
        CHECK (model.sources().getNumChildren() == 2);
    }

    SECTION ("undo removes the stashed slot again")
    {
        CHECK (model.clipLauncher().getNumChildren() == 1);
        model.undo.undo();
        CHECK (model.clipLauncher().getNumChildren() == 0);
    }

    SECTION ("stash + place preserves audio metadata across a tempo change")
    {
        // Give the clip distinctive audio metadata, stash it, THEN change the
        // tempo — placing it back must reproduce the clip exactly (the stash
        // used to drop originalBpm/followTempo/stretchRatio/stretchMode/fades, so the
        // placed clip mis-stretched after any BPM change).
        clip.setProperty (ids::followTempo,  false, nullptr);
        clip.setProperty (ids::stretchRatio, 1.5,   nullptr);
        clip.setProperty (ids::stretchMode,  2,     nullptr);
        clip.setProperty (ids::fadeIn,       0.25,  nullptr);
        auto slot2 = model.addLauncherSlot (clip, trackId, 1);
        const double anchoredBpm = clip[ids::originalBpm];

        model.setBpm (model.getBpm() * 2.0);

        auto placed = model.placeLauncherSlot (slot2, track, 20.0, true);
        CHECK ((bool)   placed[ids::followTempo]  == false);
        CHECK ((double) placed[ids::stretchRatio] == Catch::Approx (1.5));
        CHECK ((int)    placed[ids::stretchMode]  == 2);
        CHECK ((double) placed[ids::fadeIn]       == Catch::Approx (0.25));
        CHECK ((double) placed[ids::originalBpm]  == Catch::Approx (anchoredBpm));
    }
}

TEST_CASE ("Dumpster MIDI clips survive a project save and reopen",
           "[model][launcher][persistence]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Saved session track");
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    model.addNote (source, 67, 0.25, 0.5, 0.75f);
    auto slot = model.addLauncherSlotRaw (
        track[ids::id].toString(), 4, sourceId, "Saved Dumpster clip", 2.0);
    model.setLauncherFollowAction (slot, LauncherFollowAction::next, 2, 0.75);

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-launcher-roundtrip", ".dishsoap");
    REQUIRE (model.saveTo (file));

    ProjectModel restored;
    REQUIRE (restored.loadFrom (file));
    REQUIRE (restored.clipLauncher().getNumChildren() == 1);
    const auto restoredSlot = restored.clipLauncher().getChild (0);
    CHECK (restoredSlot[ids::name].toString() == "Saved Dumpster clip");
    CHECK ((int) restoredSlot[ids::sceneIndex] == 4);
    CHECK (restored.trackForClip (restoredSlot).isValid());
    CHECK (ProjectModel::getLauncherFollowAction (restoredSlot)
           == LauncherFollowAction::next);

    const auto restoredSource = restored.getSourceById (
        restoredSlot[ids::contentRef].toString());
    REQUIRE (restoredSource.isValid());
    REQUIRE (ProjectModel::getNotes (restoredSource).getNumChildren() == 1);
    CHECK ((int) ProjectModel::getNotes (restoredSource).getChild (0)[ids::note] == 67);
    file.deleteFile();
}

TEST_CASE ("Dumpster MIDI clips preserve loop, drum and automation state",
           "[model][launcher][midi][persistence]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Pattern track");
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    model.addNote (source, 36, 0.0, 0.25, 0.9f);
    REQUIRE (model.addDrumVariation (source, 0).isValid());

    auto clip = model.addClip (track, sourceId, 4.0, 4.0, "Chained pattern");
    model.setMidiClipSourceLoopLengthSeconds (clip, 1.0);
    model.setDrumPatternChain (clip, { 0, 1, 1, 0 });
    model.setDrumPatternEdit (clip, 1);
    model.addClipAutomationPoint (clip, ids::gainDb.toString(), 0.5, -3.0f);

    const auto rawLength = clip[ids::length];
    const auto rawOffset = clip[ids::contentOffset];
    const auto rawLoop = clip[ids::loopLength];
    auto slot = model.addLauncherSlot (clip, track[ids::id].toString(), 5);
    REQUIRE (slot.isValid());
    CHECK_FALSE (slot.hasProperty (ids::start));
    CHECK (slot[ids::length] == rawLength);
    CHECK (slot[ids::contentOffset] == rawOffset);
    CHECK (slot[ids::loopLength] == rawLoop);
    CHECK (model.getDrumPatternChain (slot) == std::vector<int> { 0, 1, 1, 0 });
    CHECK (model.getDrumPatternEdit (slot) == 1);
    REQUIRE (ProjectModel::getClipLane (slot, ids::gainDb.toString()).isValid());

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-midi-slot-state", ".dishsoap");
    REQUIRE (model.saveTo (file));

    ProjectModel restored;
    REQUIRE (restored.loadFrom (file));
    auto restoredTrack = restored.getTrackById (track[ids::id].toString());
    auto restoredSlot = restored.launcherSlotAt (restoredTrack[ids::id].toString(), 5);
    REQUIRE (restoredSlot.isValid());
    CHECK (restoredSlot[ids::loopLength] == rawLoop);
    CHECK (restored.getDrumPatternChain (restoredSlot)
           == std::vector<int> { 0, 1, 1, 0 });
    CHECK (restored.getDrumPatternEdit (restoredSlot) == 1);

    auto placed = restored.placeLauncherSlot (restoredSlot, restoredTrack, 12.0, true);
    REQUIRE (placed.isValid());
    CHECK (placed[ids::length] == rawLength);
    CHECK (placed[ids::contentOffset] == rawOffset);
    CHECK (placed[ids::loopLength] == rawLoop);
    CHECK (restored.getDrumPatternChain (placed)
           == std::vector<int> { 0, 1, 1, 0 });
    CHECK (restored.getDrumPatternEdit (placed) == 1);
    REQUIRE (ProjectModel::getClipLane (placed, ids::gainDb.toString()).isValid());

    file.deleteFile();
}

TEST_CASE ("Removing a track collects Sources owned only by its Dumpster cells",
           "[model][launcher][gc]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Disposable");
    const auto sourceId = model.addMidiSource();
    model.addNote (model.getSourceById (sourceId), 60, 0.0, 0.5, 0.8f);
    model.addLauncherSlotRaw (
        track[ids::id].toString(), 0, sourceId, "Only reference", 1.0);
    REQUIRE (model.countSourceRefs (sourceId) == 1);

    model.undo.beginNewTransaction ("Remove track");
    model.removeTrack (track);
    CHECK_FALSE (model.getSourceById (sourceId).isValid());

    REQUIRE (model.undo.undo());
    REQUIRE (model.getSourceById (sourceId).isValid());
    CHECK (model.launcherSlotAt (track[ids::id].toString(), 0).isValid());
}

TEST_CASE ("Auto-crossfade appears on overlap and retreats with it")
{
    ProjectModel model;
    auto track    = model.tracks().getChild (0);
    auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto a = model.addClip (track, sourceId, 0.0, 2.0, "A");
    auto b = model.addClip (track, sourceId, 3.0, 2.0, "B");

    // No overlap: nothing happens.
    model.applyAutoCrossfades (track);
    CHECK (model.clipFadeOutSeconds (a) == Approx (0.0));

    // Slide B back so it overlaps A by 0.5 s.
    model.moveClip (b, 1.5);
    model.applyAutoCrossfades (track);
    CHECK (model.clipFadeOutSeconds (a) == Approx (0.5));
    CHECK (model.clipFadeInSeconds  (b) == Approx (0.5));

    SECTION ("moving apart removes ONLY the auto fades")
    {
        model.moveClip (b, 3.0);
        model.applyAutoCrossfades (track);
        CHECK (model.clipFadeOutSeconds (a) == Approx (0.0));
        CHECK (model.clipFadeInSeconds  (b) == Approx (0.0));
    }

    SECTION ("manual fades are never clobbered by separation")
    {
        model.moveClip (b, 3.0);
        model.setClipFades (b, 0.3, 0.0);    // manual fade-in
        model.applyAutoCrossfades (track);
        CHECK (model.clipFadeInSeconds (b) == Approx (0.3));
    }
}

TEST_CASE ("Cloned MIDI clips share a Source: edits propagate to all links")
{
    ProjectModel model;
    auto track    = model.addMidiTrack ("Keys");
    auto sourceId = model.addMidiSource();
    auto source   = model.getSourceById (sourceId);

    auto clipA = model.addClip (track, sourceId, 0.0, 4.0, "riff");
    auto clipB = model.duplicateClipClone (clipA);     // the linked clone

    // Edit "through" clip A's content reference…
    auto sourceOfA = model.getSourceById (clipA[ids::contentRef]);
    model.addNote (sourceOfA, 60, 0.5, 0.25, 0.8f);

    // …and clip B sees exactly the same notes (same tree node).
    auto sourceOfB = model.getSourceById (clipB[ids::contentRef]);
    REQUIRE (sourceOfB == sourceOfA);
    CHECK (ProjectModel::getNotes (sourceOfB).getNumChildren() == 1);
    CHECK ((int) ProjectModel::getNotes (sourceOfB).getChild (0)[ids::note] == 60);

    SECTION ("a COPY is independent: edits do NOT propagate")
    {
        auto clipC = model.duplicateClipCopy (clipA);
        auto sourceOfC = model.getSourceById (clipC[ids::contentRef]);
        REQUIRE (sourceOfC != sourceOfA);

        model.addNote (sourceOfA, 64, 1.0, 0.25, 0.8f);
        CHECK (ProjectModel::getNotes (sourceOfA).getNumChildren() == 2);
        CHECK (ProjectModel::getNotes (sourceOfC).getNumChildren() == 1);
    }

    (void) source;
}

TEST_CASE ("Piano, score, and drum views are lossless: the MIDI Source never changes")
{
    ProjectModel model;
    auto track    = model.addMidiTrack ("Drums");
    auto sourceId = model.addMidiSource();
    auto source   = model.getSourceById (sourceId);
    model.addClip (track, sourceId, 0.0, 4.0, "beat");

    // Notes both inside and OUTSIDE the drum map (note 61 maps to no pad).
    model.addNote (source, 36, 0.0,  0.1, 1.0f);   // Kick pad
    model.addNote (source, 61, 0.25, 0.5, 0.7f);   // not on any pad

    const auto before = source.createXml()->toString();

    CHECK (ProjectModel::getEditorMode (track) == "piano");
    model.setEditorMode (track, "score");
    CHECK (ProjectModel::getEditorMode (track) == "score");
    model.setEditorMode (track, "drum");
    CHECK (ProjectModel::getEditorMode (track) == "drum");
    model.setEditorMode (track, "piano");
    model.setEditorMode (track, "drum");
    track.setProperty (ids::editorMode, "invalid", nullptr);
    CHECK (ProjectModel::getEditorMode (track) == "piano");

    // However often the view flips, the content is byte-identical.
    CHECK (source.createXml()->toString() == before);

    SECTION ("score-native beat edits retain exact musical positions")
    {
        auto note = ProjectModel::getNotes (source).getChild (0);
        model.moveNoteBeats (note, 64, 1.25);
        model.resizeNoteBeats (note, 0.75);
        CHECK ((int) note[ids::note] == 64);
        CHECK ((double) note[ids::start] == Approx (1.25));
        CHECK ((double) note[ids::length] == Approx (0.75));
        auto copy = model.duplicateNoteBeats (source, note, 2.5);
        REQUIRE (copy.isValid());
        CHECK ((double) copy[ids::start] == Approx (2.5));
        CHECK ((double) copy[ids::length] == Approx (0.75));
    }

    SECTION ("midi tracks ship a default drum map")
    {
        auto map = ProjectModel::getDrumMap (track);
        REQUIRE (map.isValid());
        CHECK (map.getNumChildren() == 8);
        CHECK (map.getChildWithProperty (ids::note, 36)[ids::name].toString() == "Kick");
    }
}

TEST_CASE ("Score notation spells pitches, places clefs, and classifies rhythm",
           "[model][notation]")
{
    using namespace notation;

    const auto middleC = spellPitch (60);
    CHECK (middleC.pitchClass == 0);
    CHECK (middleC.octave == 4);
    CHECK (middleC.accidental == 0);
    CHECK (middleC.clef == Clef::treble);
    CHECK (staffStep (middleC, Clef::treble) == -2);
    CHECK (staffStep (middleC, Clef::bass) == 10);

    const auto cSharp = spellPitch (61, false);
    const auto dFlat = spellPitch (61, true);
    CHECK (cSharp.accidental == 1);
    CHECK (dFlat.accidental == -1);
    CHECK (cSharp.diatonicIndex != dFlat.diatonicIndex);
    CHECK (naturalMidiForStaffStep (0, Clef::treble) == 64); // E4
    CHECK (naturalMidiForStaffStep (0, Clef::bass) == 43);   // G2
    CHECK_FALSE (keyPrefersFlats (5, 0));                    // no-key view
    CHECK (keyPrefersFlats (5, 1));                          // F major

    const auto dottedQuarter = classifyDuration (1.49);
    CHECK (dottedQuarter.denominator == 4);
    CHECK (dottedQuarter.dots == 1);
    CHECK (classifyDuration (0.24).denominator == 16);
    CHECK (classifyDuration (4.0).openHead());
    CHECK (measureQuarters (6, 8) == Approx (3.0));
    CHECK (snappedQuarter (1.37, 4.0) == Approx (1.25));
    CHECK (snappedQuarter (1.49, 4.0, true) == Approx (1.25));
}

TEST_CASE ("Score rhythm decomposition preserves sound while exposing ties and rests",
           "[model][notation]")
{
    using namespace notation;

    SECTION ("a note crossing two barlines becomes three exact tied fragments")
    {
        const auto fragments = decomposeRhythm (3.5, 5.0, 4, 4);
        REQUIRE (fragments.size() == 3);
        CHECK (fragments[0].startQuarter == Approx (3.5));
        CHECK (fragments[0].lengthQuarters == Approx (0.5));
        CHECK (fragments[0].measureIndex == 0);
        CHECK_FALSE (fragments[0].tiedFromPrevious);
        CHECK (fragments[0].tiedToNext);
        CHECK (fragments[1].startQuarter == Approx (4.0));
        CHECK (fragments[1].lengthQuarters == Approx (4.0));
        CHECK (fragments[1].measureIndex == 1);
        CHECK (fragments[1].tiedFromPrevious);
        CHECK (fragments[1].tiedToNext);
        CHECK (fragments[2].startQuarter == Approx (8.0));
        CHECK (fragments[2].lengthQuarters == Approx (0.5));
        CHECK (fragments[2].measureIndex == 2);
        CHECK (fragments[2].tiedFromPrevious);
        CHECK_FALSE (fragments[2].tiedToNext);

        double total = 0.0;
        for (const auto& fragment : fragments) total += fragment.lengthQuarters;
        CHECK (total == Approx (5.0));
    }

    SECTION ("off-beat starts split at the next denominator beat")
    {
        const auto fragments = decomposeRhythm (0.5, 1.0, 4, 4);
        REQUIRE (fragments.size() == 2);
        CHECK (fragments[0].lengthQuarters == Approx (0.5));
        CHECK (fragments[1].startQuarter == Approx (1.0));
        CHECK (fragments[1].lengthQuarters == Approx (0.5));

        const auto dotted = decomposeRhythm (1.0, 1.5, 4, 4);
        REQUIRE (dotted.size() == 1);
        CHECK (dotted[0].duration.denominator == 4);
        CHECK (dotted[0].duration.dots == 1);
    }

    SECTION ("rests are calculated from the union of overlapping notes")
    {
        const auto rests = deriveRestFragments (
            { { 0.0, 2.0 }, { 1.0, 2.0 } }, 0.0, 4.0, 4, 4);
        REQUIRE (rests.size() == 1);
        CHECK (rests[0].startQuarter == Approx (3.0));
        CHECK (rests[0].lengthQuarters == Approx (1.0));
        CHECK_FALSE (rests[0].tiedFromPrevious);
        CHECK_FALSE (rests[0].tiedToNext);

        const auto emptyStaff = deriveRestFragments ({}, 0.0, 4.0, 4, 4);
        REQUIRE (emptyStaff.size() == 1);
        CHECK (emptyStaff[0].duration.denominator == 1);
    }

    CHECK (decomposeRhythm (-1.0, 1.0, 4, 4).empty());
    CHECK (deriveRestFragments ({}, 2.0, 1.0, 4, 4).empty());
}

TEST_CASE ("Score rhythm decomposition follows project meter changes",
           "[model][notation]")
{
    using namespace notation;
    const music::TimeSignatureMap meters ({ { 0.0, { 4, 4 } },
                                             { 8.0, { 3, 4 } },
                                             { 14.0, { 6, 8 } } });

    const auto fragments = decomposeRhythmMapped (7.5, 7.0, meters);
    REQUIRE (fragments.size() == 4);
    CHECK (fragments[0].startQuarter == Approx (7.5));
    CHECK (fragments[1].startQuarter == Approx (8.0));
    CHECK (fragments[2].startQuarter == Approx (11.0));
    CHECK (fragments[3].startQuarter == Approx (14.0));
    CHECK (fragments[0].barEndQuarter == Approx (8.0));
    CHECK (fragments[1].barEndQuarter == Approx (11.0));
    CHECK (fragments[2].barEndQuarter == Approx (14.0));
    CHECK (fragments[3].beatQuarters == Approx (0.5));
    CHECK (fragments[3].measureIndex == 4);
    double total = 0.0;
    for (const auto& fragment : fragments)
    {
        total += fragment.lengthQuarters;
        CHECK (fragment.tiedFromPrevious
               == (&fragment != &fragments.front()));
        CHECK (fragment.tiedToNext
               == (&fragment != &fragments.back()));
    }
    CHECK (total == Approx (7.0));

    const auto rests = deriveRestFragmentsMapped (
        { { 0.0, 7.5 } }, 0.0, 14.5, meters);
    REQUIRE (rests.size() == 4);
    CHECK (rests[0].startQuarter == Approx (7.5));
    CHECK (rests[1].startQuarter == Approx (8.0));
    CHECK (rests[2].startQuarter == Approx (11.0));
    CHECK (rests[3].startQuarter == Approx (14.0));
    for (const auto& rest : rests)
    {
        CHECK_FALSE (rest.tiedFromPrevious);
        CHECK_FALSE (rest.tiedToNext);
    }
    const auto futureSound = deriveRestFragmentsMapped (
        { { 20.0, 1.0 } }, 0.0, 4.0, meters);
    REQUIRE (futureSound.size() == 1);
    CHECK (futureSound[0].lengthQuarters == Approx (4.0));

    std::vector<EngravingEvent> sixEight;
    for (int index = 0; index < 4; ++index)
        sixEight.push_back ({ 14.0 + (double) index * 0.25, 0.25,
            4, 0, 3 + index, 2, 0, 1, -1, 0.5, 14.0, 17.0 });
    const auto beams = groupBeams (sixEight, 4, 4); // event metadata overrides fallback
    REQUIRE (beams.size() == 2);
    CHECK (beams[0].members.size() == 2);
    CHECK (beams[1].members.size() == 2);

    std::vector<EngravingEvent> triplet;
    for (int index = 0; index < 3; ++index)
        triplet.push_back ({ 14.0 + (double) index / 6.0, 1.0 / 6.0,
            4, 0, 3 + index, 2, 0, 1, -1, 0.5, 14.0, 17.0 });
    const auto tuplets = detectTuplets (triplet, 4, 4);
    REQUIRE (tuplets.size() == 1);
    CHECK (tuplets[0].number == 3);
    CHECK (tuplets[0].spanQuarters == Approx (0.5));
}

TEST_CASE ("Score engraving groups beams and common beat triplets",
           "[model][notation]")
{
    using namespace notation;

    SECTION ("adjacent flagged notes beam inside a beat with one stem direction")
    {
        std::vector<EngravingEvent> events {
            { 0.0, 0.5, 0, 0, 1, 1 },
            { 0.5, 0.5, 0, 0, 3, 1 },
            { 1.0, 0.25, 0, 1, 6, 2 },
            { 1.25, 0.25, 0, 1, 8, 2 }
        };
        const auto groups = groupBeams (events, 4, 4);
        REQUIRE (groups.size() == 2);
        CHECK (groups[0].members.size() == 2);
        CHECK (groups[0].stemsUp);
        CHECK (groups[0].maxFlags == 1);
        CHECK (groups[1].members.size() == 2);
        CHECK_FALSE (groups[1].stemsUp);
        CHECK (groups[1].maxFlags == 2);
    }

    SECTION ("rests and beat boundaries break beams")
    {
        const std::vector<EngravingEvent> withGap {
            { 0.0, 0.25, 0, 0, 2, 2 },
            { 0.5, 0.25, 0, 0, 2, 2 },
            { 1.0, 0.5, 0, 0, 2, 1 },
            { 1.5, 0.5, 0, 0, 2, 1 }
        };
        const auto groups = groupBeams (withGap, 4, 4);
        REQUIRE (groups.size() == 1);
        CHECK (groups[0].members[0] == 2);
        CHECK (groups[0].members[1] == 3);
    }

    SECTION ("three equal notes in one beat receive an eighth-note triplet value")
    {
        CHECK (decomposeRhythm (0.0, 1.0 / 3.0, 4, 4).size() == 1);
        CHECK (decomposeRhythm (1.0 / 3.0, 1.0 / 3.0, 4, 4).size() == 1);
        CHECK (decomposeRhythm (2.0 / 3.0, 1.0 / 3.0, 4, 4).size() == 1);
        std::vector<EngravingEvent> triplet {
            { 0.0, 1.0 / 3.0, 0, 0, 2, 2 },
            { 0.0, 1.0 / 3.0, 0, 0, 5, 2 }, // chord tone at first onset
            { 1.0 / 3.0, 1.0 / 3.0, 0, 0, 3, 2 },
            { 2.0 / 3.0, 1.0 / 3.0, 0, 0, 4, 2 }
        };
        const auto tuplets = detectBeatTriplets (triplet, 4, 4);
        REQUIRE (tuplets.size() == 1);
        CHECK (tuplets[0].members.size() == 4);
        CHECK (tuplets[0].number == 3);
        CHECK (tuplets[0].writtenDuration.denominator == 8);
        CHECK (tuplets[0].writtenDuration.flags() == 1);

        for (const auto member : tuplets[0].members)
            triplet[member].flags = tuplets[0].writtenDuration.flags();
        const auto beams = groupBeams (triplet, 4, 4);
        REQUIRE (beams.size() == 1);
        CHECK (beams[0].members.size() == 4);

        triplet.pop_back();
        CHECK (detectBeatTriplets (triplet, 4, 4).empty());
    }
}

TEST_CASE ("Score engraving recognises extended tuplet ratios and spans",
           "[model][notation]")
{
    using namespace notation;

    SECTION ("three quarter-note triplets span two beats without timing splits")
    {
        std::vector<EngravingEvent> events;
        for (int index = 0; index < 3; ++index)
            events.push_back ({ (double) index * 2.0 / 3.0, 2.0 / 3.0,
                                0, 0, 3 + index });
        CHECK (decomposeRhythm (2.0 / 3.0, 2.0 / 3.0, 4, 4).size() == 1);
        CHECK (decomposeRhythm (4.0 / 3.0, 2.0 / 3.0, 4, 4).size() == 1);
        const auto groups = detectTuplets (events, 4, 4);
        REQUIRE (groups.size() == 1);
        CHECK (groups[0].number == 3);
        CHECK (groups[0].inTimeOf == 2);
        CHECK (groups[0].spanQuarters == Approx (2.0));
        CHECK (groups[0].writtenDuration.denominator == 4);
        CHECK (groups[0].writtenDuration.flags() == 0);
        CHECK (detectBeatTriplets (events, 4, 4).empty());
    }

    SECTION ("five-in-four and seven-in-four groups receive sixteenth-note values")
    {
        std::vector<EngravingEvent> quintuplet, septuplet;
        for (int index = 0; index < 5; ++index)
            quintuplet.push_back ({ (double) index / 5.0, 1.0 / 5.0,
                                    0, 0, 2 + index });
        for (int index = 0; index < 7; ++index)
            septuplet.push_back ({ 1.0 + (double) index / 7.0, 1.0 / 7.0,
                                   0, 0, 1 + index });
        CHECK (decomposeRhythm (1.0 / 5.0, 1.0 / 5.0, 4, 4).size() == 1);
        CHECK (decomposeRhythm (1.0 + 1.0 / 7.0, 1.0 / 7.0, 4, 4).size() == 1);

        const auto five = detectTuplets (quintuplet, 4, 4);
        REQUIRE (five.size() == 1);
        CHECK (five[0].number == 5);
        CHECK (five[0].inTimeOf == 4);
        CHECK (five[0].members.size() == 5);
        CHECK (five[0].writtenDuration.denominator == 16);

        const auto seven = detectTuplets (septuplet, 4, 4);
        REQUIRE (seven.size() == 1);
        CHECK (seven[0].number == 7);
        CHECK (seven[0].inTimeOf == 4);
        CHECK (seven[0].members.size() == 7);
        CHECK (seven[0].writtenDuration.denominator == 16);

        quintuplet.pop_back();
        CHECK (detectTuplets (quintuplet, 4, 4).empty());
    }
}

TEST_CASE ("Explicit score tuplets encode, cross barlines, and nest",
           "[model][notation]")
{
    using namespace notation;

    const auto parsed = parseTupletMemberships (
        "9:3:2,10:5:4,9:7:4,bad,0:3:2,11:4:4");
    REQUIRE (parsed.size() == 2);
    CHECK (parsed[0].group == 9);
    CHECK (parsed[0].number == 3); // first valid definition wins duplicate ids
    CHECK (parsed[1].group == 10);
    CHECK (encodeTupletMemberships (parsed) == "9:3:2,10:5:4");

    std::vector<EngravingEvent> events;
    for (int index = 0; index < 5; ++index)
        events.push_back ({ 3.0 + (double) index * 0.5, 0.5,
            index < 2 ? 0 : 1, 0, 2 + index, 1 });

    std::vector<TupletAssignment> assignments;
    for (size_t index = 0; index < events.size(); ++index)
        assignments.push_back ({ index, { 100, 5, 4 } });
    for (size_t index = 1; index <= 3; ++index)
        assignments.push_back ({ index, { 200, 3, 2 } });
    assignments.push_back ({ 0, { 300, 3, 2 } }); // incomplete group is ignored
    assignments.push_back ({ 1, { 300, 3, 2 } });

    const auto groups = buildManualTuplets (events, assignments);
    REQUIRE (groups.size() == 2);
    CHECK (groups[0].manual);
    CHECK (groups[0].forceBracket);
    CHECK (groups[0].manualGroup == 200);
    CHECK (groups[0].number == 3);
    CHECK (groups[0].nestingLevel == 0);
    CHECK (groups[0].spanQuarters == Approx (1.5));
    CHECK (groups[1].manualGroup == 100);
    CHECK (groups[1].number == 5);
    CHECK (groups[1].nestingLevel == 1);
    CHECK (groups[1].spanQuarters == Approx (2.5));
    CHECK (groups[0].members.front() == 1);
    CHECK (events[groups[0].members.front()].measureIndex == 0);
    CHECK (events[groups[0].members.back()].measureIndex == 1);
}

TEST_CASE ("Score slurs nest and text labels use independent collision lanes",
           "[model][notation]")
{
    using namespace notation;
    const auto ids = parsePositiveGroupIds ("9,3,9,0,bad,12");
    REQUIRE (ids.size() == 3);
    CHECK (ids[0] == 3);
    CHECK (ids[1] == 9);
    CHECK (ids[2] == 12);
    CHECK (encodePositiveGroupIds ({ 12, 3, 3, -1, 9 }) == "3,9,12");

    const std::vector<EngravingEvent> events {
        { 3.5, 0.5, 0, 0, 2, 0, 0, 1 },
        { 4.0, 0.5, 1, 0, 4, 0, 0, 1 },
        { 4.5, 0.5, 1, 0, 6, 0, 0, 1 },
        { 5.0, 0.5, 1, 0, 8, 0, 0, 1 }
    };
    std::vector<SlurAssignment> assignments;
    for (size_t index = 0; index < events.size(); ++index)
        assignments.push_back ({ index, 10 });
    assignments.push_back ({ 1, 20 });
    assignments.push_back ({ 2, 20 });
    assignments.push_back ({ 0, 30 }); // incomplete group is ignored

    const auto slurs = buildSlurGroups (events, assignments);
    REQUIRE (slurs.size() == 2);
    CHECK (slurs[0].group == 20);
    CHECK (slurs[0].nestingLevel == 0);
    CHECK (slurs[0].members.size() == 2);
    CHECK (slurs[1].group == 10);
    CHECK (slurs[1].nestingLevel == 1);
    CHECK (slurs[1].members.size() == 4);

    const auto lanes = assignTextCollisionLanes ({
        { 0.0, 2.0, 0, false },
        { 1.0, 3.0, 0, false },
        { 3.0, 4.0, 0, false },
        { 1.0, 3.0, 1, false },
        { 1.0, 3.0, 0, true }
    });
    REQUIRE (lanes.size() == 5);
    CHECK (lanes[0] == 0);
    CHECK (lanes[1] == 1);
    CHECK (lanes[2] == 0);
    CHECK (lanes[3] == 0); // other staff
    CHECK (lanes[4] == 0); // other placement side
}

TEST_CASE ("Score engraving separates overlapping voices without splitting chords",
           "[model][notation]")
{
    using namespace notation;

    std::vector<EngravingEvent> lines {
        { 0.0, 4.0, 0, 0, 9, 0 }, // sustained upper chord
        { 0.0, 4.0, 0, 0, 6, 0 },
        { 0.0, 1.0, 0, 0, 1, 0 }, // independent lower line
        { 1.0, 1.0, 0, 0, 2, 0 },
        { 0.0, 2.0, 0, 1, 5, 0 }  // bass staff is independent
    };
    const auto assignment = assignVoices (lines);
    REQUIRE (assignment.voices.size() == lines.size());
    CHECK (assignment.voiceCounts[0] == 2);
    CHECK (assignment.voiceCounts[1] == 1);
    CHECK (assignment.voices[0] == 0);
    CHECK (assignment.voices[1] == 0); // exact-time chord tones stay together
    CHECK (assignment.voices[2] == 1);
    CHECK (assignment.voices[3] == 1); // reuses the lower line at its boundary
    CHECK (assignment.voices[4] == 0);

    SECTION ("manual overrides reserve their voice before auto assignment")
    {
        const std::vector<EngravingEvent> requested {
            { 0.0, 2.0, 0, 0, 8, 0, 0, 1, 2 },
            { 0.0, 2.0, 0, 0, 2, 0, 0, 1, -1 },
            { 0.0, 1.0, 0, 1, 5, 0, 0, 1, 3 }
        };
        const auto manual = assignVoices (requested);
        CHECK (manual.voices[0] == 2);
        CHECK (manual.voices[1] == 0);
        CHECK (manual.voiceCounts[0] == 3);
        CHECK (manual.voices[2] == 3);
        CHECK (manual.voiceCounts[1] == 4);
    }

    SECTION ("beams never connect events from different voices")
    {
        std::vector<EngravingEvent> beams {
            { 0.0, 0.5, 0, 0, 7, 1, 0 },
            { 0.5, 0.5, 0, 0, 8, 1, 0 },
            { 0.0, 0.5, 0, 0, 1, 1, 1 },
            { 0.5, 0.5, 0, 0, 2, 1, 1 }
        };
        const auto groups = groupBeams (beams, 4, 4);
        REQUIRE (groups.size() == 2);
        CHECK (groups[0].stemsUp);
        CHECK_FALSE (groups[1].stemsUp);
        for (const auto member : groups[0].members) CHECK (beams[member].voice == 0);
        for (const auto member : groups[1].members) CHECK (beams[member].voice == 1);

        const std::vector<EngravingEvent> upperVoiceOnlyVisible {
            { 4.0, 0.5, 1, 0, 8, 1, 0, 2 },
            { 4.5, 0.5, 1, 0, 9, 1, 0, 2 }
        };
        const auto stable = groupBeams (upperVoiceOnlyVisible, 4, 4);
        REQUIRE (stable.size() == 1);
        CHECK (stable[0].stemsUp); // does not flip when voice 2 is off-screen
    }

    SECTION ("each active voice derives its own silence")
    {
        const auto upperRests = deriveRestFragments ({ { 0.0, 4.0 } }, 0.0, 4.0, 4, 4);
        const auto lowerRests = deriveRestFragments (
            { { 0.0, 1.0 }, { 2.0, 1.0 } }, 0.0, 4.0, 4, 4);
        CHECK (upperRests.empty());
        REQUIRE (lowerRests.size() == 2);
        CHECK (lowerRests[0].startQuarter == Approx (1.0));
        CHECK (lowerRests[1].startQuarter == Approx (3.0));
    }

    SECTION ("unisons and seconds receive alternating chord-head offsets")
    {
        const std::vector<EngravingEvent> stemUp {
            { 0.0, 1.0, 0, 0, 1 },
            { 0.0, 1.0, 0, 0, 2 },
            { 0.0, 1.0, 0, 0, 5 }
        };
        const auto upOffsets = chordCollisionOffsets (stemUp);
        REQUIRE (upOffsets.size() == 3);
        CHECK (upOffsets[0] == Approx (0.0f));
        CHECK (upOffsets[1] == Approx (7.0f));
        CHECK (upOffsets[2] == Approx (0.0f));

        const std::vector<EngravingEvent> stemDown {
            { 1.0, 1.0, 0, 0, 5 },
            { 1.0, 1.0, 0, 0, 6 }
        };
        const auto downOffsets = chordCollisionOffsets (stemDown);
        CHECK (downOffsets[0] == Approx (-7.0f));
        CHECK (downOffsets[1] == Approx (0.0f));
    }

    SECTION ("simultaneous accidentals occupy compact non-colliding columns")
    {
        const std::vector<EngravingEvent> accidentals {
            { 0.0, 1.0, 0, 0, 10, 0, 0, 1, -1, 1.0, 0.0, 4.0, 1 },
            { 0.0, 1.0, 0, 0, 8,  0, 0, 1, -1, 1.0, 0.0, 4.0, -1 },
            { 0.0, 1.0, 0, 0, 4,  0, 0, 1, -1, 1.0, 0.0, 4.0, 1 },
            { 0.0, 1.0, 0, 1, 8,  0, 0, 1, -1, 1.0, 0.0, 4.0, 1 }
        };
        const auto offsets = accidentalCollisionOffsets (accidentals);
        REQUIRE (offsets.size() == accidentals.size());
        CHECK (offsets[0] == Approx (0.0f));
        CHECK (offsets[1] == Approx (-8.0f));
        CHECK (offsets[2] == Approx (0.0f));
        CHECK (offsets[3] == Approx (0.0f)); // other staff has its own columns
    }

    SECTION ("manual beam groups connect assigned notes across staves")
    {
        const std::vector<EngravingEvent> crossStaff {
            { 0.0, 0.5, 0, 0, 2, 1, 0, 1, -1, 1.0, 0.0, 4.0, 0, 9 },
            { 0.5, 0.5, 0, 1, 8, 1, 0, 1, -1, 1.0, 0.0, 4.0, 0, 9 },
            { 4.0, 0.5, 1, 1, 7, 1, 0, 1, -1, 1.0, 4.0, 8.0, 0, 9 },
            { 4.5, 0.5, 1, 0, 3, 1, 0, 1, -1, 1.0, 4.0, 8.0, 0, 9 }
        };
        const auto groups = groupBeams (crossStaff, 4, 4);
        REQUIRE (groups.size() == 2);
        CHECK (groups[0].crossStaff);
        CHECK (groups[0].members.size() == 2);
        CHECK (groups[1].crossStaff);
        CHECK (groups[1].members.size() == 2);
        for (const auto& group : groups)
        {
            const int measure = crossStaff[group.members.front()].measureIndex;
            for (const auto member : group.members)
                CHECK (crossStaff[member].measureIndex == measure);
        }
    }

    SECTION ("manual voice metadata persists through project copy and undo")
    {
        ProjectModel model;
        const auto sourceId = model.addMidiSource();
        auto source = model.getSourceById (sourceId);
        auto note = model.addNoteBeats (source, 60, 0.0, 1.0, 0.8f);
        model.undo.beginNewTransaction ("Assign score voice");
        note.setProperty (ids::scoreVoice, 2, &model.undo);
        note.setProperty (ids::scoreStaff, 1, &model.undo);
        note.setProperty (ids::scoreBeamGroup, 42, &model.undo);
        note.setProperty (ids::scoreTuplets, "77:3:2", &model.undo);
        note.setProperty (ids::scoreSlurs, "81,82", &model.undo);
        note.setProperty (ids::scoreText, "dolce", &model.undo);
        note.setProperty (ids::scoreTextPlacement, "above", &model.undo);
        note.setProperty (ids::scoreArticulation, "staccato", &model.undo);
        note.setProperty (ids::scoreDynamic, "ff", &model.undo);
        auto duplicate = model.duplicateNoteBeats (source, note, 1.0);
        CHECK ((int) duplicate.getProperty (ids::scoreVoice, -1) == 2);
        CHECK ((int) duplicate.getProperty (ids::scoreStaff, -1) == 1);
        CHECK ((int) duplicate.getProperty (ids::scoreBeamGroup, 0) == 42);
        CHECK (duplicate.getProperty (ids::scoreTuplets).toString() == "77:3:2");
        CHECK (duplicate.getProperty (ids::scoreSlurs).toString() == "81,82");
        CHECK (duplicate.getProperty (ids::scoreText).toString() == "dolce");
        CHECK (duplicate.getProperty (ids::scoreTextPlacement).toString() == "above");
        CHECK (duplicate.getProperty (ids::scoreArticulation).toString() == "staccato");
        CHECK (duplicate.getProperty (ids::scoreDynamic).toString() == "ff");
        const auto scoreXml = source.createXml()->toString();
        CHECK (scoreXml.contains ("scoreVoice=\"2\""));
        CHECK (scoreXml.contains ("scoreSlurs=\"81,82\""));
        CHECK (scoreXml.contains ("scoreText=\"dolce\""));
        REQUIRE (model.undo.undo());
        CHECK_FALSE (note.hasProperty (ids::scoreVoice));
        CHECK_FALSE (note.hasProperty (ids::scoreStaff));
        CHECK_FALSE (note.hasProperty (ids::scoreBeamGroup));
        CHECK_FALSE (note.hasProperty (ids::scoreTuplets));
        CHECK_FALSE (note.hasProperty (ids::scoreSlurs));
        CHECK_FALSE (note.hasProperty (ids::scoreText));
        CHECK_FALSE (note.hasProperty (ids::scoreTextPlacement));
        CHECK_FALSE (note.hasProperty (ids::scoreArticulation));
        CHECK_FALSE (note.hasProperty (ids::scoreDynamic));
        CHECK (ProjectModel::getNotes (source).getNumChildren() == 1);
    }
}

TEST_CASE ("Score dynamics derive from velocity and suppress repeated staff markings",
           "[model][notation]")
{
    using namespace notation;

    CHECK (dynamicForVelocity (0.1f) == DynamicLevel::pp);
    CHECK (dynamicForVelocity (0.25f) == DynamicLevel::p);
    CHECK (dynamicForVelocity (0.4f) == DynamicLevel::mp);
    CHECK (dynamicForVelocity (0.6f) == DynamicLevel::mf);
    CHECK (dynamicForVelocity (0.8f) == DynamicLevel::f);
    CHECK (dynamicForVelocity (1.0f) == DynamicLevel::ff);
    CHECK (juce::String (dynamicText (DynamicLevel::mf)) == "mf");

    const auto changes = deriveDynamicChanges ({
        { 0.0, 0, 0.30f, -1 },
        { 0.0, 0, 0.80f, -1 }, // chord uses the stronger velocity
        { 1.0, 0, 0.82f, -1 }, // repeated f is suppressed
        { 2.0, 0, 0.90f, -1 },
        { 3.0, 0, 0.90f, 1 },  // manual p overrides velocity
        { 0.0, 1, 0.55f, -1 }
    });
    REQUIRE (changes.size() == 4);
    CHECK (changes[0].staff == 0);
    CHECK (changes[0].level == DynamicLevel::f);
    CHECK_FALSE (changes[0].manual);
    CHECK (changes[1].startQuarter == Approx (2.0));
    CHECK (changes[1].level == DynamicLevel::ff);
    CHECK (changes[2].level == DynamicLevel::p);
    CHECK (changes[2].manual);
    CHECK (changes[3].staff == 1);
    CHECK (changes[3].level == DynamicLevel::mf);
}

TEST_CASE ("Vocal editor view projects edited notes into a gated deterministic viewport",
           "[model][vocal-pitch][editor-view]")
{
    using namespace vocal_editor_view;
    CHECK (productionSurfaceEnabled);

    dsp::vocal::Analysis analysis;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.curve = { { start, midi, 0.9f }, { end, midi, 0.9f } };
        return note;
    };
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.50, 0.80, 64.0f),
        makeNote (3, 1.20, 1.60, 67.0f)
    };
    analysis.notes[0].curve.insert (
        analysis.notes[0].curve.begin() + 1, { 0.25, 61.0f, 0.8f });
    analysis.unpitched.push_back ({
        0.40, 0.50, dsp::vocal::FrameKind::sibilant
    });
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.25f;
    edit.timingOffsetSeconds = 0.10;
    edit.timingScale = 1.5f;

    const Viewport viewport { 0.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0 };
    const auto layout = makeLayout (analysis, { edit }, viewport);
    REQUIRE (layout.ok());
    REQUIRE (layout.notes.size() == 2);
    const auto& first = layout.notes[0];
    CHECK (first.noteId == 1);
    CHECK (first.outputStartSeconds == Approx (0.20));
    CHECK (first.outputEndSeconds == Approx (0.65));
    CHECK (first.displayedMidi == Approx (62.25f));
    CHECK (first.pitchEdited);
    CHECK (first.timingEdited);
    CHECK (first.bounds.x == Approx (200.0));
    CHECK (first.bounds.width == Approx (450.0));
    CHECK (layout.notes[1].outputStartSeconds == Approx (0.75));
    CHECK (viewport.timeAtX (viewport.xForTime (0.375)) == Approx (0.375));
    CHECK (viewport.midiAtY (viewport.yForMidi (66.5f)) == Approx (66.5f));

    REQUIRE (layout.curves.size() == 2);
    REQUIRE (layout.timeAnchors.size() >= 5);
    CHECK (outputAtSource (layout.timeAnchors, 0.25) == Approx (0.425));
    CHECK (sourceAtOutput (layout.timeAnchors, 0.425) == Approx (0.25));
    REQUIRE (layout.curves[0].points.size() == 3);
    CHECK (layout.curves[0].noteId == 1);
    CHECK (layout.curves[0].edited);
    CHECK (layout.curves[0].points[0].outputSeconds == Approx (0.20));
    CHECK (layout.curves[0].points[1].outputSeconds == Approx (0.425));
    CHECK (layout.curves[0].points[1].sourceMidi == Approx (61.0f));
    CHECK (layout.curves[0].points[1].displayedMidi == Approx (63.25f));
    CHECK (layout.curves[0].points[1].x == Approx (425.0));
    REQUIRE (layout.protectedRegions.size() == 1);
    CHECK (layout.protectedRegions[0].kind == dsp::vocal::FrameKind::sibilant);
    CHECK (layout.protectedRegions[0].outputStartSeconds == Approx (0.65));
    CHECK (layout.protectedRegions[0].outputEndSeconds == Approx (0.75));
    CHECK (layout.protectedRegions[0].bounds.x == Approx (650.0));
    CHECK (layout.protectedRegions[0].bounds.width == Approx (100.0));

    const auto* hit = hitTest (layout,
        first.bounds.x + first.bounds.width * 0.5,
        first.bounds.y + first.bounds.height * 0.5);
    REQUIRE (hit != nullptr);
    CHECK (hit->noteId == 1);
    CHECK (hitTest (layout, -20.0, -20.0) == nullptr);

    const vocal_editor_view::Rectangle both { 640.0, 140.0, 120.0, 100.0 };
    const auto lasso = notesInLasso (layout, both);
    REQUIRE (lasso.size() == 2);
    CHECK (lasso[0] == 1);
    CHECK (lasso[1] == 2);

    Selection selection;
    selection.select (1);
    selection.select (2, SelectionMode::add);
    CHECK (selection.ids().size() == 2);
    CHECK (selection.anchorId() == 2);
    selection.select (1, SelectionMode::toggle);
    CHECK_FALSE (selection.contains (1));
    CHECK (selection.contains (2));
    selection.selectMany ({ 1 }, false);
    CHECK (selection.contains (1));
    CHECK_FALSE (selection.contains (2));

    const Viewport later { 0.45, 0.95, 48.0f, 72.0f, 500.0, 480.0 };
    const auto laterLayout = makeLayout (analysis, {}, later);
    REQUIRE (laterLayout.ok());
    selection.retainVisible (laterLayout);
    CHECK (selection.ids().empty());
    CHECK (selection.anchorId() == 0);

    const auto description = describe (first, true);
    CHECK (description.find ("Note 1") != std::string::npos);
    CHECK (description.find ("D3 plus 25 cents") != std::string::npos);
    CHECK (description.find ("pitch and timing edited") != std::string::npos);
    CHECK (description.find ("selected") != std::string::npos);
}

TEST_CASE ("Vocal editor view rejects malformed identities and viewport state",
           "[model][vocal-pitch][editor-view]")
{
    using namespace vocal_editor_view;
    dsp::vocal::Analysis analysis;
    dsp::vocal::Note note;
    note.id = 4;
    note.startSeconds = 0.10;
    note.endSeconds = 0.50;
    note.centerMidi = 60.0f;
    note.curve = { { 0.10, 60.0f, 0.9f }, { 0.50, 60.0f, 0.9f } };
    analysis.notes.push_back (note);
    const Viewport viewport { 0.0, 1.0, 48.0f, 72.0f, 800.0, 400.0 };

    dsp::vocal::NoteRenderEdit missing;
    missing.noteId = 99;
    CHECK_FALSE (makeLayout (analysis, { missing }, viewport).ok());
    dsp::vocal::NoteRenderEdit duplicate;
    duplicate.noteId = 4;
    CHECK_FALSE (makeLayout (analysis, { duplicate, duplicate }, viewport).ok());

    auto duplicateAnalysis = analysis;
    duplicateAnalysis.notes.push_back (note);
    CHECK_FALSE (makeLayout (duplicateAnalysis, {}, viewport).ok());
    auto cancelled = analysis;
    cancelled.cancelled = true;
    CHECK_FALSE (makeLayout (cancelled, {}, viewport).ok());
    auto invalidViewport = viewport;
    invalidViewport.endSeconds = invalidViewport.startSeconds;
    CHECK_FALSE (makeLayout (analysis, {}, invalidViewport).ok());

    auto malformedCurve = analysis;
    malformedCurve.notes[0].curve[1].seconds =
        malformedCurve.notes[0].curve[0].seconds;
    CHECK_FALSE (makeLayout (malformedCurve, {}, viewport).ok());
    auto malformedSpan = analysis;
    malformedSpan.unpitched.push_back ({
        0.20, 0.30, dsp::vocal::FrameKind::voiced
    });
    CHECK_FALSE (makeLayout (malformedSpan, {}, viewport).ok());
    auto overlappingSpans = analysis;
    overlappingSpans.unpitched = {
        { 0.20, 0.35, dsp::vocal::FrameKind::unvoiced },
        { 0.30, 0.45, dsp::vocal::FrameKind::sibilant }
    };
    CHECK_FALSE (makeLayout (overlappingSpans, {}, viewport).ok());
    auto unorderedNotes = analysis;
    auto laterNote = note;
    laterNote.id = 5;
    laterNote.startSeconds = 0.60;
    laterNote.endSeconds = 0.90;
    laterNote.curve = { { 0.60, 60.0f, 0.9f }, { 0.90, 60.0f, 0.9f } };
    unorderedNotes.notes.push_back (laterNote);
    std::swap (unorderedNotes.notes[0], unorderedNotes.notes[1]);
    CHECK_FALSE (makeLayout (unorderedNotes, {}, viewport).ok());
    dsp::vocal::NoteRenderEdit malformedEdit;
    malformedEdit.noteId = 4;
    malformedEdit.drift = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE (makeLayout (analysis, { malformedEdit }, viewport).ok());
    CHECK_FALSE (makeLayout (analysis, {}, viewport, 0.25).ok());
}

TEST_CASE ("Vocal editor interaction plans deterministic pointer gestures",
           "[model][vocal-pitch][editor-interaction]")
{
    using namespace vocal_editor_interaction;
    using vocal_editor_view::Viewport;

    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.curve = { { start, midi, 0.9f }, { end, midi, 0.9f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.40, 0.80, 64.0f)
    };
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    edit.timingOffsetSeconds = 0.10;
    edit.timingScale = 1.5f;
    const Viewport viewport { 0.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0 };
    const auto layout = vocal_editor_view::makeLayout (analysis, { edit }, viewport);
    REQUIRE (layout.ok());
    REQUIRE (layout.notes.size() == 2);
    const auto& first = layout.notes[0];
    const double centreX = first.bounds.x + first.bounds.width * 0.5;
    const double centreY = first.bounds.y + first.bounds.height * 0.5;

    CHECK (targetAt (layout, centreX, centreY).zone == HitZone::body);
    CHECK (targetAt (layout, first.bounds.x, centreY).zone == HitZone::leftEdge);
    CHECK (targetAt (layout, first.bounds.x + first.bounds.width, centreY).zone
           == HitZone::rightEdge);
    CHECK_FALSE (targetAt (layout, -20.0, -20.0).valid());
    CHECK (lockBodyAxis (2.0, 2.0) == DragAxis::undecided);
    CHECK (lockBodyAxis (5.0, 20.0) == DragAxis::pitch);
    CHECK (lockBodyAxis (20.0, 5.0) == DragAxis::time);

    const auto pitch = planBodyDrag (layout, 1, { 2, 2, -1 },
        centreX, centreY, centreX + 5.0, centreY - 40.0, 1.0, 0.25);
    REQUIRE (pitch.valid());
    CHECK (pitch.kind == IntentKind::transposeSelection);
    CHECK (pitch.deltaSemitones == Approx (2.0));
    CHECK (pitch.noteIds == std::vector<int> { 1, 2 });

    const auto time = planBodyDrag (layout, 1, {},
        centreX, centreY, centreX + 300.0, centreY + 5.0, 1.0, 0.25);
    REQUIRE (time.valid());
    CHECK (time.kind == IntentKind::moveSelection);
    CHECK (time.deltaSeconds == Approx (0.30));
    CHECK (time.noteIds == std::vector<int> { 1 });
    const auto unsnapped = planBodyDrag (layout, 1, {},
        centreX, centreY, centreX + 123.0, centreY, 0.0, 0.0, true);
    REQUIRE (unsnapped.valid());
    CHECK (unsnapped.deltaSeconds == Approx (0.123));

    const auto resized = planOutputEndResize (layout, 1, 760.0, 0.25);
    REQUIRE (resized.valid());
    CHECK (resized.kind == IntentKind::resizeOutputEnd);
    CHECK (resized.requestedOutputEndSeconds == Approx (0.75));
    CHECK_FALSE (planOutputEndResize (layout, 1, 100.0, 0.25).valid());

    const auto split = planSplit (layout, 1, 425.0);
    REQUIRE (split.valid());
    CHECK (split.kind == IntentKind::splitNote);
    CHECK (split.requestedSourceSeconds == Approx (0.25));
    CHECK_FALSE (planSplit (layout, 1, first.bounds.x).valid());

    const auto join = planJoin (layout, 1, 2);
    REQUIRE (join.valid());
    CHECK (join.kind == IntentKind::joinNotes);
    CHECK (join.noteIds == std::vector<int> { 1, 2 });
    CHECK_FALSE (planJoin (layout, 2, 1).valid());

    const auto boundary = planSharedBoundary (layout, 1, 2, 500.0);
    REQUIRE (boundary.valid());
    CHECK (boundary.kind == IntentKind::moveSharedBoundary);
    CHECK (boundary.noteIds == std::vector<int> { 1, 2 });
    CHECK (boundary.requestedSourceSeconds == Approx (0.30));
    CHECK_FALSE (planSharedBoundary (layout, 2, 1, 500.0).valid());

    const auto lasso = normalisedLasso (100.0, 200.0, 20.0, 50.0);
    CHECK (lasso.x == Approx (20.0));
    CHECK (lasso.y == Approx (50.0));
    CHECK (lasso.width == Approx (80.0));
    CHECK (lasso.height == Approx (150.0));
}

TEST_CASE ("Vocal editor interaction plans keyboard nudges and rejects bad input",
           "[model][vocal-pitch][editor-interaction]")
{
    using namespace vocal_editor_interaction;

    const auto up = planKeyCommand (KeyCommand::pitchUp, 2, { 4, 2, 4, 0 },
                                    0.5, 0.01);
    REQUIRE (up.valid());
    CHECK (up.kind == IntentKind::transposeSelection);
    CHECK (up.deltaSemitones == Approx (0.5));
    CHECK (up.noteIds == std::vector<int> { 2, 4 });
    CHECK (planKeyCommand (KeyCommand::pitchDown, 2, {}, 1.0, 0.01)
               .deltaSemitones == Approx (-1.0));
    CHECK (planKeyCommand (KeyCommand::timeLater, 2, {}, 1.0, 0.025)
               .deltaSeconds == Approx (0.025));
    CHECK (planKeyCommand (KeyCommand::timeEarlier, 2, {}, 1.0, 0.025)
               .deltaSeconds == Approx (-0.025));
    CHECK_FALSE (planKeyCommand (KeyCommand::pitchUp, 0, {}, 1.0, 0.01).valid());
    CHECK_FALSE (planKeyCommand (KeyCommand::pitchUp, 2, {}, 0.0, 0.01).valid());

    vocal_editor_view::Layout invalidLayout;
    invalidLayout.invalid = true;
    CHECK_FALSE (planBodyDrag (invalidLayout, 1, {}, 0.0, 0.0, 20.0, 0.0,
                               1.0, 0.01).valid());
    CHECK_FALSE (planOutputEndResize (invalidLayout, 1, 20.0, 0.01).valid());
    CHECK_FALSE (targetAt (invalidLayout, 0.0, 0.0).valid());
    CHECK_FALSE (normalisedLasso (
        std::numeric_limits<double>::quiet_NaN(), 0.0, 1.0, 1.0).valid());
}

TEST_CASE ("Vocal editor continuous drags emit only uncommitted movement",
           "[model][vocal-pitch][editor-interaction]")
{
    using namespace vocal_editor_interaction;

    Intent absolute;
    absolute.kind = IntentKind::transposeSelection;
    absolute.anchorNoteId = 1;
    absolute.noteIds = { 1, 2 };
    absolute.deltaSemitones = 1.0;

    ContinuousDrag drag;
    auto update = drag.next (absolute);
    REQUIRE (update.status == DragUpdateStatus::change);
    CHECK (update.incrementalIntent.deltaSemitones == Approx (1.0));
    CHECK (drag.awaitingAcknowledgement());
    CHECK (drag.next (absolute).status == DragUpdateStatus::invalid);
    drag.acknowledge (true);
    CHECK (drag.active());
    CHECK_FALSE (drag.awaitingAcknowledgement());
    CHECK (drag.next (absolute).status == DragUpdateStatus::noChange);

    absolute.deltaSemitones = 2.5;
    update = drag.next (absolute);
    REQUIRE (update.status == DragUpdateStatus::change);
    CHECK (update.incrementalIntent.deltaSemitones == Approx (1.5));
    drag.acknowledge (false);
    update = drag.next (absolute);
    REQUIRE (update.status == DragUpdateStatus::change);
    CHECK (update.incrementalIntent.deltaSemitones == Approx (1.5));
    drag.acknowledge (true);

    auto changedSelection = absolute;
    changedSelection.noteIds = { 1, 3 };
    CHECK (drag.next (changedSelection).status == DragUpdateStatus::invalid);
    auto changedAxis = absolute;
    changedAxis.kind = IntentKind::moveSelection;
    changedAxis.deltaSemitones = 0.0;
    changedAxis.deltaSeconds = 0.25;
    CHECK (drag.next (changedAxis).status == DragUpdateStatus::invalid);

    drag.reset();
    CHECK_FALSE (drag.active());
    update = drag.next (changedAxis);
    REQUIRE (update.status == DragUpdateStatus::change);
    CHECK (update.incrementalIntent.deltaSeconds == Approx (0.25));
    drag.acknowledge (true);
    changedAxis.deltaSeconds = 0.40;
    update = drag.next (changedAxis);
    REQUIRE (update.status == DragUpdateStatus::change);
    CHECK (update.incrementalIntent.deltaSeconds == Approx (0.15));
}

TEST_CASE ("Vocal editor controller preserves group selection and lasso modes",
           "[model][vocal-pitch][editor-controller]")
{
    using namespace vocal_editor_controller;
    using namespace vocal_editor_view;

    dsp::vocal::Analysis analysis;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.curve = { { start, midi, 0.9f }, { end, midi, 0.9f } };
        return note;
    };
    analysis.notes = {
        makeNote (1, 0.10, 0.30, 60.0f),
        makeNote (2, 0.40, 0.60, 64.0f),
        makeNote (3, 0.70, 0.90, 67.0f)
    };
    const Viewport viewport { 0.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0 };
    const auto layout = makeLayout (analysis, {}, viewport);
    REQUIRE (layout.ok());
    REQUIRE (layout.notes.size() == 3);
    const auto centre = [] (const NoteBlob& note)
    {
        return std::pair<double, double> {
            note.bounds.x + note.bounds.width * 0.5,
            note.bounds.y + note.bounds.height * 0.5
        };
    };

    Controller controller;
    auto [x1, y1] = centre (layout.notes[0]);
    auto pressed = controller.pointerDown (layout, x1, y1);
    REQUIRE (pressed.canDrag());
    CHECK (pressed.target.noteId == 1);
    CHECK (pressed.selectionChanged);
    CHECK (pressed.dragNoteIds == std::vector<int> { 1 });
    CHECK (controller.focusedNoteId() == 1);

    auto [x2, y2] = centre (layout.notes[1]);
    pressed = controller.pointerDown (
        layout, x2, y2, SelectionMode::add);
    REQUIRE (pressed.canDrag());
    CHECK (pressed.dragNoteIds == std::vector<int> { 1, 2 });
    CHECK (controller.selection().ids().size() == 2);
    pressed = controller.pointerDown (layout, x1, y1);
    CHECK_FALSE (pressed.selectionChanged);
    CHECK (pressed.dragNoteIds == std::vector<int> { 1, 2 });

    pressed = controller.pointerDown (
        layout, x1, y1, SelectionMode::toggle);
    CHECK_FALSE (pressed.canDrag());
    CHECK_FALSE (controller.selection().contains (1));
    CHECK (controller.selection().contains (2));

    const auto blank = controller.pointerDown (layout, -20.0, -20.0);
    CHECK (blank.beginLasso);
    CHECK (blank.selectionChanged);
    CHECK (controller.selection().ids().empty());
    const auto hits = controller.finishLasso (
        layout, 620.0, 250.0, 350.0, 100.0);
    CHECK (hits == std::vector<int> { 2 });
    CHECK (controller.selection().contains (2));
    CHECK (controller.focusedNoteId() == 2);

    controller.finishLasso (
        layout, 680.0, 80.0, 920.0, 180.0, SelectionMode::add);
    CHECK (controller.selection().contains (2));
    CHECK (controller.selection().contains (3));
    controller.finishLasso (
        layout, 350.0, 100.0, 620.0, 250.0, SelectionMode::toggle);
    CHECK_FALSE (controller.selection().contains (2));
    CHECK (controller.selection().contains (3));
    const auto beforeInvalidLasso = controller.selection().ids();
    CHECK_FALSE (controller.pointerDown (layout,
        std::numeric_limits<double>::quiet_NaN(), 0.0).beginLasso);
    CHECK (controller.selection().ids() == beforeInvalidLasso);
    CHECK (controller.finishLasso (layout,
        std::numeric_limits<double>::quiet_NaN(), 0.0, 10.0, 10.0).empty());
    CHECK (controller.selection().ids() == beforeInvalidLasso);
}

TEST_CASE ("Vocal editor controller navigation is deterministic and reconciles focus",
           "[model][vocal-pitch][editor-controller]")
{
    using namespace vocal_editor_controller;
    using namespace vocal_editor_view;

    const auto blob = [] (int id, double start, float midi)
    {
        NoteBlob note;
        note.noteId = id;
        note.outputStartSeconds = start;
        note.outputEndSeconds = start + 0.20;
        note.sourceStartSeconds = start;
        note.sourceEndSeconds = start + 0.20;
        note.displayedMidi = midi;
        note.bounds = { start * 1000.0, 100.0, 200.0, 20.0 };
        return note;
    };
    Layout layout;
    layout.viewport = { 0.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0 };
    layout.notes = { blob (3, 0.50, 67.0f), blob (1, 0.10, 60.0f),
                     blob (2, 0.10, 64.0f) };
    CHECK (navigationOrder (layout) == std::vector<int> { 2, 1, 3 });

    Controller controller;
    REQUIRE (controller.navigate (layout, NavigationDirection::next));
    CHECK (controller.focusedNoteId() == 2);
    REQUIRE (controller.navigate (layout, NavigationDirection::next, true));
    CHECK (controller.focusedNoteId() == 1);
    CHECK (controller.selection().contains (2));
    CHECK (controller.selection().contains (1));
    REQUIRE (controller.navigate (layout, NavigationDirection::next));
    CHECK (controller.focusedNoteId() == 3);
    CHECK_FALSE (controller.navigate (layout, NavigationDirection::next));
    CHECK (controller.focusedDescription (layout).find ("Note 3")
           != std::string::npos);

    auto invalid = layout;
    invalid.invalid = true;
    CHECK (navigationOrder (invalid).empty());
    CHECK (controller.focusedDescription (invalid).empty());

    auto reduced = layout;
    reduced.notes.erase (reduced.notes.begin());
    controller.reconcile (reduced);
    CHECK (controller.focusedNoteId() == 0);
    CHECK (controller.selection().ids().empty());
    controller.reconcile (invalid);
    CHECK (controller.focusedNoteId() == 0);
    CHECK (controller.focusedDescription (layout).empty());
}

TEST_CASE ("Vocal editor viewport pans and zooms within deterministic bounds",
           "[model][vocal-pitch][editor-viewport]")
{
    using namespace vocal_editor_viewport;
    const Limits limits { 0.0, 10.0, 24.0f, 96.0f, 0.10, 6.0f };
    const vocal_editor_view::Viewport original {
        2.0, 6.0, 48.0f, 72.0f, 1000.0, 480.0
    };

    auto moved = pan (original, limits, -10.0, -50.0f);
    REQUIRE (moved.has_value());
    CHECK (moved->startSeconds == Approx (0.0));
    CHECK (moved->endSeconds == Approx (4.0));
    CHECK (moved->lowestMidi == Approx (24.0f));
    CHECK (moved->highestMidi == Approx (48.0f));
    moved = pan (original, limits, 10.0, 50.0f);
    REQUIRE (moved.has_value());
    CHECK (moved->startSeconds == Approx (6.0));
    CHECK (moved->endSeconds == Approx (10.0));
    CHECK (moved->lowestMidi == Approx (72.0f));
    CHECK (moved->highestMidi == Approx (96.0f));

    const auto timeZoom = zoomTimeAtX (original, limits, 250.0, 2.0);
    REQUIRE (timeZoom.has_value());
    CHECK (timeZoom->startSeconds == Approx (2.5));
    CHECK (timeZoom->endSeconds == Approx (4.5));
    CHECK (timeZoom->xForTime (3.0) == Approx (250.0));
    const auto fullTime = zoomTimeAtX (original, limits, 250.0, 0.01);
    REQUIRE (fullTime.has_value());
    CHECK (fullTime->startSeconds == Approx (0.0));
    CHECK (fullTime->endSeconds == Approx (10.0));

    const auto pitchZoom = zoomPitchAtY (original, limits, 120.0, 2.0);
    REQUIRE (pitchZoom.has_value());
    CHECK (pitchZoom->lowestMidi == Approx (57.0f));
    CHECK (pitchZoom->highestMidi == Approx (69.0f));
    CHECK (pitchZoom->yForMidi (66.0f) == Approx (120.0));

    CHECK_FALSE (zoomTimeAtX (original, limits, -1.0, 2.0).has_value());
    CHECK_FALSE (zoomPitchAtY (original, limits, 20.0, 0.0).has_value());
    CHECK_FALSE (pan (original, limits,
        std::numeric_limits<double>::quiet_NaN(), 0.0f).has_value());
}

TEST_CASE ("Vocal editor viewport fits validated visible selections",
           "[model][vocal-pitch][editor-viewport]")
{
    using namespace vocal_editor_viewport;
    using namespace vocal_editor_view;
    const Limits limits { 0.0, 10.0, 24.0f, 96.0f, 0.10, 6.0f };
    Layout layout;
    layout.viewport = { 0.0, 10.0, 24.0f, 96.0f, 1200.0, 600.0 };
    NoteBlob first;
    first.noteId = 1;
    first.outputStartSeconds = 1.0;
    first.outputEndSeconds = 2.0;
    first.displayedMidi = 60.0f;
    NoteBlob second;
    second.noteId = 2;
    second.outputStartSeconds = 4.0;
    second.outputEndSeconds = 5.0;
    second.displayedMidi = 67.0f;
    layout.notes = { first, second };

    const auto fitted = fitSelection (layout, { 2, 1, 2 }, limits, 0.5, 2.0f);
    REQUIRE (fitted.has_value());
    CHECK (fitted->startSeconds == Approx (0.5));
    CHECK (fitted->endSeconds == Approx (5.5));
    CHECK (fitted->lowestMidi == Approx (58.0f));
    CHECK (fitted->highestMidi == Approx (69.0f));
    CHECK (fitted->widthPixels == Approx (1200.0));
    CHECK (fitted->heightPixels == Approx (600.0));

    CHECK_FALSE (fitSelection (layout, {}, limits).has_value());
    CHECK_FALSE (fitSelection (layout, { 1, 99 }, limits).has_value());
    layout.invalid = true;
    CHECK_FALSE (fitSelection (layout, { 1 }, limits).has_value());
    layout.invalid = false;
    layout.notes[0].outputEndSeconds =
        std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE (fitSelection (layout, { 1 }, limits).has_value());
    auto invalidLimits = limits;
    invalidLimits.minimumTimeSpanSeconds = 20.0;
    CHECK_FALSE (clamp (layout.viewport, invalidLimits).has_value());
    invalidLimits = limits;
    invalidLimits.lowestMidi = -1.0f;
    CHECK_FALSE (clamp (layout.viewport, invalidLimits).has_value());
}

TEST_CASE ("Vocal editor viewport input is local and frame revision bound",
           "[model][vocal-pitch][editor-viewport-input]")
{
    using namespace vocal_editor_viewport_input;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 3.0;
    note.endSeconds = 4.0;
    note.centerMidi = 60.0f;
    note.curve = { { 3.0, 60.0f, 0.9f }, { 4.0, 60.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { note };
    const vocal_editor_view::Viewport viewport {
        2.0, 6.0, 48.0f, 72.0f, 1000.0, 480.0
    };
    const auto frame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, {}, 10.0, viewport, { 1 }), 1);
    REQUIRE (frame.ok());
    const vocal_editor_viewport::Limits limits {
        0.0, 10.0, 24.0f, 96.0f, 0.10, 6.0f
    };

    const auto panRequest = panPixels (frame, 250.0, -120.0);
    REQUIRE (panRequest.enabled());
    CHECK (panRequest.frameRevision == frame.revision);
    CHECK (panRequest.label == "Pan vocal editor");
    const auto panned = dispatch (frame, panRequest, limits);
    REQUIRE (panned.ok());
    REQUIRE (panned.viewport.has_value());
    CHECK (panned.accepted);
    CHECK (panned.changed);
    CHECK (panned.frameNeedsRefresh);
    CHECK (panned.viewport->startSeconds == Approx (3.0));
    CHECK (panned.viewport->endSeconds == Approx (7.0));
    CHECK (panned.viewport->lowestMidi == Approx (54.0f));
    CHECK (panned.viewport->highestMidi == Approx (78.0f));
    CHECK (frame.snapshot.layout.viewport.startSeconds == Approx (2.0));

    const auto timeRequest = zoomTime (frame, 250.0, 2.0);
    const auto timeZoomed = dispatch (frame, timeRequest, limits);
    REQUIRE (timeZoomed.ok());
    REQUIRE (timeZoomed.viewport.has_value());
    CHECK (timeZoomed.viewport->startSeconds == Approx (2.5));
    CHECK (timeZoomed.viewport->endSeconds == Approx (4.5));
    CHECK (timeZoomed.viewport->xForTime (3.0) == Approx (250.0));

    const auto pitchRequest = zoomPitch (frame, 120.0, 2.0);
    const auto pitchZoomed = dispatch (frame, pitchRequest, limits);
    REQUIRE (pitchZoomed.ok());
    REQUIRE (pitchZoomed.viewport.has_value());
    CHECK (pitchZoomed.viewport->lowestMidi == Approx (57.0f));
    CHECK (pitchZoomed.viewport->highestMidi == Approx (69.0f));
    CHECK (pitchZoomed.viewport->yForMidi (66.0f) == Approx (120.0));

    const auto unchanged = dispatch (
        frame, panPixels (frame, 0.0, 0.0), limits);
    REQUIRE (unchanged.ok());
    CHECK (unchanged.accepted);
    CHECK_FALSE (unchanged.changed);
    CHECK_FALSE (unchanged.frameNeedsRefresh);

    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 61.0f;
    const auto changedFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { edit }, 10.0, viewport, { 1 }), 1);
    REQUIRE (changedFrame.ok());
    REQUIRE (changedFrame.revision != frame.revision);
    const auto replayed = dispatch (changedFrame, timeRequest, limits);
    REQUIRE_FALSE (replayed.ok());
    CHECK (replayed.error.find ("another frame") != std::string::npos);

    CHECK_FALSE (panPixels (frame,
        std::numeric_limits<double>::quiet_NaN(), 0.0).enabled());
    CHECK_FALSE (dispatch (frame, panPixels (frame,
        std::numeric_limits<double>::max(),
        std::numeric_limits<double>::max()), limits).ok());
    CHECK_FALSE (zoomTime (frame, -1.0, 2.0).enabled());
    CHECK_FALSE (zoomPitch (frame, 20.0, 0.0).enabled());
    auto disabled = panRequest;
    disabled.kind = Kind::none;
    CHECK_FALSE (dispatch (frame, disabled, limits).ok());
    auto invalidLimits = limits;
    invalidLimits.minimumTimeSpanSeconds = 20.0;
    CHECK_FALSE (dispatch (frame, panRequest, invalidLimits).ok());
}

TEST_CASE ("A collected project relocates vocal audio without orphaning its editor",
           "[model][vocal-pitch][identity]")
{
    using dishsoap::vocal_editor_identity::boundSourceFileMatches;
    const juce::String bound = "/Users/x/Samples/take.wav";
    const juce::String collected = "/Users/x/Project/Audio/take.wav";
    constexpr juce::int64 bytes = 441000;

    SECTION ("the same path is trivially still bound")
    {
        CHECK (boundSourceFileMatches (bound, bytes, bound, true, bytes));
    }

    SECTION ("saving moves the audio into the project and the editor survives")
    {
        // collectMediaInto copies byte-for-byte, so the size is the evidence
        // that this is the same recording in a new folder. Requiring the path
        // to match is what locked the editor the moment the project was saved.
        CHECK (boundSourceFileMatches (bound, bytes, collected, true, bytes));
    }

    SECTION ("a genuinely different recording is still refused")
    {
        CHECK_FALSE (boundSourceFileMatches (bound, bytes, "/Users/x/other.wav",
                                             true, bytes + 1));
        CHECK_FALSE (boundSourceFileMatches (bound, bytes, "/Users/x/other.wav",
                                             true, bytes / 2));
    }

    SECTION ("a path that is gone, empty or unmeasurable fails closed")
    {
        CHECK_FALSE (boundSourceFileMatches (bound, bytes, collected, false, bytes));
        CHECK_FALSE (boundSourceFileMatches (bound, bytes, {}, true, bytes));
        CHECK_FALSE (boundSourceFileMatches ({}, bytes, collected, true, bytes));
        // No recorded size means no evidence, so a move cannot be confirmed.
        CHECK_FALSE (boundSourceFileMatches (bound, 0, collected, true, bytes));
    }
}

TEST_CASE ("Plugin automation lane ids round-trip the way the engine parses them",
           "[model][automation]")
{
    // Two surfaces create these lanes - the device chain's menu and the
    // inspector's Automate picker - and if they disagreed by so much as the
    // separator, one parameter would end up with two lanes each holding half
    // its curve. They share this helper so they cannot drift.
    const auto ref = ProjectModel::pluginParameterLaneId ("node-42", 7);
    CHECK (ref == "pl_node-42_7");

    // The engine splits on the LAST underscore, so a node id containing one
    // must still resolve to the right node and index.
    const auto body = ref.fromFirstOccurrenceOf ("pl_", false, false);
    CHECK (body.upToLastOccurrenceOf ("_", false, false) == "node-42");
    CHECK (body.fromLastOccurrenceOf ("_", false, false).getIntValue() == 7);

    const auto awkward = ProjectModel::pluginParameterLaneId ("a_b_c", 130);
    const auto awkwardBody = awkward.fromFirstOccurrenceOf ("pl_", false, false);
    CHECK (awkwardBody.upToLastOccurrenceOf ("_", false, false) == "a_b_c");
    CHECK (awkwardBody.fromLastOccurrenceOf ("_", false, false).getIntValue() == 130);

    // Past the old 32-parameter cap, which used to make these unreachable.
    CHECK (ProjectModel::pluginParameterLaneId ("n", 200) == "pl_n_200");
}

TEST_CASE ("Vocal editor grid derives adaptive time ticks and scale rows",
           "[model][vocal-pitch][editor-grid]")
{
    using namespace vocal_editor_grid;
    const vocal_editor_view::Viewport viewport {
        0.12, 1.12, 59.2f, 72.2f, 1000.0, 520.0
    };
    const auto grid = makeGrid (viewport, { 50.0, 200.0, 0, 1 });
    REQUIRE (grid.ok());
    CHECK (grid.timeSnapSeconds == Approx (0.05));
    REQUIRE (grid.timeTicks.size() == 20);
    CHECK (grid.timeTicks.front().seconds == Approx (0.15));
    CHECK (grid.timeTicks.front().x == Approx (30.0));
    const auto major = std::find_if (grid.timeTicks.begin(), grid.timeTicks.end(),
        [] (const auto& tick) { return tick.major; });
    REQUIRE (major != grid.timeTicks.end());
    CHECK (major->seconds == Approx (0.20));
    CHECK (major->label == "0.20 s");

    REQUIRE (grid.pitchRows.size() == 13);
    CHECK (grid.pitchRows.front().midi == 60);
    // MIDI 60 is C3 app-wide (see music::octaveOf); the grid must agree.
    CHECK (grid.pitchRows.front().label == "C3");
    CHECK (grid.pitchRows.front().inScale);
    CHECK (grid.pitchRows.front().scaleRoot);
    CHECK (grid.pitchRows.front().octaveBoundary);
    CHECK_FALSE (grid.pitchRows[1].inScale);
    CHECK (grid.pitchRows.back().midi == 72);
    CHECK (grid.pitchRows.back().y == Approx (8.0).margin (0.001));
}

TEST_CASE ("Vocal editor grid rejects invalid density and stays bounded",
           "[model][vocal-pitch][editor-grid]")
{
    using namespace vocal_editor_grid;
    CHECK (niceInterval (0.003) == Approx (0.005));
    CHECK (niceInterval (0.021) == Approx (0.05));
    CHECK (timeLabel (1.25, 0.05) == "1.25 s");
    CHECK (niceInterval (std::numeric_limits<double>::quiet_NaN()) == Approx (0.0));

    vocal_editor_view::Viewport viewport {
        0.0, 10.0, 48.0f, 72.0f, 1000.0, 480.0
    };
    Options invalid;
    invalid.minimumTickPixels = 0.0;
    CHECK_FALSE (makeGrid (viewport, invalid).ok());
    viewport.endSeconds = viewport.startSeconds;
    CHECK_FALSE (makeGrid (viewport).ok());
    viewport = { -1.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0 };
    CHECK_FALSE (makeGrid (viewport).ok());
    viewport = { 0.0, 1.0, -1.0f, 72.0f, 1000.0, 480.0 };
    CHECK_FALSE (makeGrid (viewport).ok());
}

TEST_CASE ("Vocal editor inspector aggregates shared and mixed selection values",
           "[model][vocal-pitch][editor-inspector]")
{
    using namespace vocal_editor_inspector;
    const auto makeNote = [] (int id, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = 0.10 * id;
        note.endSeconds = note.startSeconds + 0.20;
        note.centerMidi = midi;
        note.curve = { { note.startSeconds, midi, 0.9f },
                       { note.endSeconds, midi, 0.9f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = { makeNote (1, 60.0f), makeNote (2, 64.0f),
                       makeNote (3, 67.0f) };
    const auto makeEdit = [] (int id, float target)
    {
        dsp::vocal::NoteRenderEdit edit;
        edit.noteId = id;
        edit.useTarget = true;
        edit.targetMidi = target;
        edit.pitchCenter = 0.8f;
        edit.drift = 0.5f;
        edit.modulation = 0.6f;
        edit.formantSemitones = -1.0f;
        edit.gainDb = 2.0f;
        edit.timingOffsetSeconds = 0.10;
        edit.timingScale = 1.2f;
        edit.transition = 0.7f;
        return edit;
    };
    const std::vector<dsp::vocal::NoteRenderEdit> edits {
        makeEdit (1, 62.0f), makeEdit (2, 66.0f)
    };

    const auto inspector = makeInspector (analysis, edits, { 2, 1, 2 });
    REQUIRE (inspector.ok());
    CHECK (inspector.noteIds == std::vector<int> { 1, 2 });
    CHECK (inspector.editedNotes == 2);
    CHECK (inspector.targetEnabled.available);
    CHECK_FALSE (inspector.targetEnabled.mixed);
    CHECK (inspector.targetEnabled.value);
    CHECK (inspector.effectiveTargetMidi.mixed);
    CHECK_FALSE (inspector.drift.mixed);
    CHECK (inspector.drift.value == Approx (0.5f));
    CHECK (inspector.modulation.value == Approx (0.6f));
    CHECK (inspector.formantSemitones.value == Approx (-1.0f));
    CHECK (inspector.gainDb.value == Approx (2.0f));
    CHECK (inspector.timingOffsetSeconds.value == Approx (0.10));
    CHECK (inspector.timingScale.value == Approx (1.2f));
    CHECK (inspector.transition.value == Approx (0.7f));
    CHECK (inspector.description.find ("2 vocal notes selected")
           != std::string::npos);
    CHECK (inspector.description.find ("mixed target pitch")
           != std::string::npos);
    CHECK (inspector.description.find ("drift 50 percent")
           != std::string::npos);

    const auto mixed = makeInspector (analysis, edits, { 1, 3 });
    REQUIRE (mixed.ok());
    CHECK (mixed.editedNotes == 1);
    CHECK (mixed.targetEnabled.mixed);
    CHECK (mixed.drift.mixed);
    const auto single = makeInspector (analysis, edits, { 1 });
    CHECK (single.description.find ("target D3") != std::string::npos);
    const auto empty = makeInspector (analysis, edits, {});
    REQUIRE (empty.ok());
    CHECK (empty.description == "No vocal notes selected.");
}

TEST_CASE ("Vocal editor inspector rejects malformed or unresolved state",
           "[model][vocal-pitch][editor-inspector]")
{
    using namespace vocal_editor_inspector;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.50;
    note.centerMidi = 60.0f;
    dsp::vocal::Analysis analysis;
    analysis.notes = { note };
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;

    CHECK_FALSE (makeInspector (analysis, { edit }, { 99 }).ok());
    CHECK_FALSE (makeInspector (analysis, { edit, edit }, { 1 }).ok());
    auto orphan = edit;
    orphan.noteId = 99;
    CHECK_FALSE (makeInspector (analysis, { orphan }, { 1 }).ok());
    auto malformed = edit;
    malformed.gainDb = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE (makeInspector (analysis, { malformed }, { 1 }).ok());
    auto duplicateAnalysis = analysis;
    duplicateAnalysis.notes.push_back (note);
    CHECK_FALSE (makeInspector (duplicateAnalysis, {}, { 1 }).ok());
    auto malformedAnalysis = analysis;
    malformedAnalysis.notes[0].endSeconds = malformedAnalysis.notes[0].startSeconds;
    CHECK_FALSE (makeInspector (malformedAnalysis, {}, { 1 }).ok());
    auto oversized = analysis;
    oversized.notes.resize (4097, note);
    CHECK_FALSE (makeInspector (oversized, {}, { 1 }).ok());
    analysis.cancelled = true;
    CHECK_FALSE (makeInspector (analysis, {}, { 1 }).ok());
}

TEST_CASE ("Vocal editor snapshot binds layout grid inspector and selection",
           "[model][vocal-pitch][editor-snapshot]")
{
    using namespace vocal_editor_snapshot;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.confidence = 0.95f;
        note.curve = { { start, midi, 0.95f }, { end, midi, 0.95f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.70, 0.90, 64.0f)
    };
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    const vocal_editor_view::Viewport viewport {
        0.0, 0.60, 48.0f, 72.0f, 600.0, 360.0
    };

    const auto snapshot = makeSnapshot (
        analysis, { edit }, 1.0, viewport, { 2, 1, 2 });
    REQUIRE (snapshot.ok());
    REQUIRE (snapshot.layout.notes.size() == 1);
    CHECK (snapshot.layout.notes.front().noteId == 1);
    CHECK (snapshot.layout.notes.front().displayedMidi == Approx (62.0f));
    CHECK_FALSE (snapshot.grid.timeTicks.empty());
    CHECK_FALSE (snapshot.grid.pitchRows.empty());
    CHECK (snapshot.inspector.noteIds == std::vector<int> { 1, 2 });
    CHECK (snapshot.inspector.editedNotes == 1);
    CHECK (snapshot.inspector.effectiveTargetMidi.mixed);
    CHECK (snapshot.visibleSelectedNoteIds == std::vector<int> { 1 });
    CHECK (snapshot.hiddenSelectedNotes == 1);
    CHECK (snapshot.description.find ("1 visible note") != std::string::npos);
    CHECK (snapshot.description.find (
        "1 selected note outside the viewport") != std::string::npos);
}

TEST_CASE ("Vocal editor snapshot fails closed without partial frame state",
           "[model][vocal-pitch][editor-snapshot]")
{
    using namespace vocal_editor_snapshot;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.40;
    note.centerMidi = 60.0f;
    note.curve = { { 0.10, 60.0f, 0.9f }, { 0.40, 60.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { note };
    const vocal_editor_view::Viewport viewport {
        0.0, 0.50, 48.0f, 72.0f, 500.0, 300.0
    };

    const auto missing = makeSnapshot (analysis, {}, 0.5, viewport, { 99 });
    REQUIRE_FALSE (missing.ok());
    CHECK_FALSE (missing.error.empty());
    CHECK (missing.layout.notes.empty());
    CHECK (missing.grid.timeTicks.empty());
    CHECK (missing.inspector.noteIds.empty());
    CHECK (missing.visibleSelectedNoteIds.empty());
    CHECK (missing.description.empty());

    vocal_editor_grid::Options badGrid;
    badGrid.minimumTickPixels = 0.0;
    const auto invalidGrid = makeSnapshot (
        analysis, {}, 0.5, viewport, { 1 }, badGrid);
    REQUIRE_FALSE (invalidGrid.ok());
    CHECK (invalidGrid.layout.notes.empty());
    CHECK (invalidGrid.grid.timeTicks.empty());
    CHECK (invalidGrid.inspector.noteIds.empty());

    auto invalidViewport = viewport;
    invalidViewport.endSeconds = invalidViewport.startSeconds;
    CHECK_FALSE (makeSnapshot (
        analysis, {}, 0.5, invalidViewport, { 1 }).ok());
    dsp::vocal::NoteRenderEdit malformed;
    malformed.noteId = 1;
    malformed.gainDb = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE (makeSnapshot (
        analysis, { malformed }, 0.5, viewport, { 1 }).ok());
}

TEST_CASE ("Vocal editor presentation derives deterministic semantic paint state",
           "[model][vocal-pitch][editor-presentation]")
{
    using namespace vocal_editor_presentation;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.confidence = 0.95f;
        note.curve = { { start, midi - 0.2f, 0.9f },
                       { end, midi + 0.2f, 0.9f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.70, 0.90, 64.0f)
    };
    analysis.unpitched.push_back ({
        0.45, 0.55, dsp::vocal::FrameKind::sibilant
    });
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    edit.timingOffsetSeconds = 0.02;
    const vocal_editor_view::Viewport viewport {
        0.0, 0.60, 48.0f, 72.0f, 600.0, 360.0
    };
    const auto snapshot = vocal_editor_snapshot::makeSnapshot (
        analysis, { edit }, 1.0, viewport, { 2, 1 });
    REQUIRE (snapshot.ok());

    const auto scene = makeScene (snapshot, 1);
    REQUIRE (scene.ok());
    CHECK (paintOrder.front() == PaintLayer::pitchGrid);
    CHECK (paintOrder.back() == PaintLayer::labels);
    CHECK (scene.viewport.widthPixels == Approx (600.0));
    CHECK (scene.pitchGrid.size() == snapshot.grid.pitchRows.size());
    CHECK (scene.timeGrid.size() == snapshot.grid.timeTicks.size());
    CHECK (std::any_of (scene.pitchGrid.begin(), scene.pitchGrid.end(),
        [] (const auto& line) { return line.tone == GridTone::root; }));
    CHECK (std::any_of (scene.timeGrid.begin(), scene.timeGrid.end(),
        [] (const auto& line) { return line.tone == GridTone::major; }));
    REQUIRE (scene.protectedRegions.size() == 1);
    CHECK (scene.protectedRegions.front().tone == ProtectionTone::sibilant);
    CHECK (scene.protectedRegions.front().description.find ("sibilant")
           != std::string::npos);
    REQUIRE (scene.notes.size() == 1);
    CHECK (scene.notes.front().noteId == 1);
    CHECK (scene.notes.front().tone == NoteTone::pitchAndTimingEdited);
    CHECK (scene.notes.front().selected);
    CHECK (scene.notes.front().focused);
    CHECK (scene.notes.front().label == "D3");
    REQUIRE (scene.selectionOutlines.size() == 1);
    CHECK (scene.selectionOutlines.front().focused);
    REQUIRE (scene.sourceCurves.size() == 1);
    REQUIRE (scene.correctedCurves.size() == 1);
    CHECK (scene.sourceCurves.front().tone == CurveTone::source);
    CHECK (scene.correctedCurves.front().tone == CurveTone::corrected);
    REQUIRE_FALSE (scene.sourceCurves.front().points.empty());
    CHECK (scene.sourceCurves.front().points.front().y
           != Approx (scene.correctedCurves.front().points.front().y));
    REQUIRE (scene.accessibilityOrder.size() == 1);
    CHECK (scene.accessibilityOrder.front().ordinal == 1);
    CHECK (scene.accessibilityOrder.front().selected);
    CHECK (scene.accessibilityOrder.front().focused);
    CHECK (scene.accessibilityOrder.front().description.find ("selected")
           != std::string::npos);
    CHECK (scene.hiddenSelectedNotes == 1);
    CHECK (scene.description == snapshot.description);
}

TEST_CASE ("Vocal viewport edges never turn valid notes or protected regions into invalid frames",
           "[model][vocal-pitch][editor-viewport-edge]")
{
    dsp::vocal::Analysis analysis;
    for (int id : { 1, 2 })
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = id == 1 ? .1 : .4;
        note.endSeconds = note.startSeconds + .1;
        note.centerMidi = 60;
        note.curve = { { note.startSeconds, 60, .9f }, { note.endSeconds, 60, .9f } };
        analysis.notes.push_back (note);
    }
    analysis.unpitched.push_back ({ .2, .4, dsp::vocal::FrameKind::sibilant });
    for (double end : { .2, .2001, .4, .4001, .5 })
        for (double width : { .5, 100.0 })
        {
            CAPTURE (end, width);
            const vocal_editor_view::Viewport viewport { 0, end, 48, 72, width, 100 };
            const auto snapshot = vocal_editor_snapshot::makeSnapshot (
                analysis, {}, 1.0, viewport, {});
            REQUIRE (snapshot.ok());
            const auto frame = vocal_editor_frame::makeFrame (snapshot, 0);
            INFO (frame.error);
            CHECK (frame.ok());
            for (const auto& note : snapshot.layout.notes)
            {
                CHECK (note.outputStartSeconds < end);
                CHECK (note.bounds.x + note.bounds.width <= width);
            }
            for (const auto& region : snapshot.layout.protectedRegions)
            {
                CHECK (region.outputStartSeconds < end);
                CHECK (region.bounds.x + region.bounds.width <= width);
            }
        }
}

TEST_CASE ("Vocal editor presentation rejects partial or inconsistent scenes",
           "[model][vocal-pitch][editor-presentation]")
{
    using namespace vocal_editor_presentation;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.40;
    note.centerMidi = 60.0f;
    note.curve = { { 0.10, 60.0f, 0.9f }, { 0.40, 60.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { note };
    const vocal_editor_view::Viewport viewport {
        0.0, 0.50, 48.0f, 72.0f, 500.0, 300.0
    };
    const auto original = vocal_editor_snapshot::makeSnapshot (
        analysis, {}, 0.5, viewport, { 1 });
    REQUIRE (original.ok());
    CHECK (makeScene (original, 1).ok());
    CHECK_FALSE (makeScene (original, 99).ok());

    auto malformed = original;
    malformed.visibleSelectedNoteIds.push_back (1);
    auto rejected = makeScene (malformed, 1);
    REQUIRE_FALSE (rejected.ok());
    CHECK (rejected.notes.empty());
    CHECK (rejected.timeGrid.empty());
    CHECK_FALSE (rejected.error.empty());

    malformed = original;
    malformed.hiddenSelectedNotes = 1;
    CHECK_FALSE (makeScene (malformed, 1).ok());
    malformed = original;
    malformed.layout.curves.clear();
    CHECK_FALSE (makeScene (malformed, 1).ok());
    malformed = original;
    malformed.grid.timeTicks.front().x = -10.0;
    CHECK_FALSE (makeScene (malformed, 1).ok());
    malformed = original;
    malformed.layout.notes.front().bounds.width = 0.0;
    CHECK_FALSE (makeScene (malformed, 1).ok());
    malformed = original;
    malformed.invalid = true;
    CHECK_FALSE (makeScene (malformed, 1).ok());
}

TEST_CASE ("Vocal editor actions expose only model-compatible commands",
           "[model][vocal-pitch][editor-actions]")
{
    using namespace vocal_editor_actions;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.confidence = 0.95f;
        note.curve = { { start, midi, 0.95f }, { end, midi, 0.95f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.40, 0.80, 64.0f)
    };
    const auto makeEdit = [] (int id)
    {
        dsp::vocal::NoteRenderEdit edit;
        edit.noteId = id;
        edit.useTarget = true;
        edit.targetMidi = 62.0f;
        return edit;
    };
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 800.0, 360.0
    };
    const auto snapshot = vocal_editor_snapshot::makeSnapshot (
        analysis, { makeEdit (1), makeEdit (2) }, 1.0, viewport, { 2, 1 });
    REQUIRE (snapshot.ok());
    CHECK (snapshot.totalEditedNotes == 2);
    CHECK (snapshot.automaticCorrectionAllowed);
    CHECK (snapshot.joinNoteIds == std::vector<int> { 1, 2 });
    CHECK (snapshot.sharedBoundaryNoteIds == std::vector<int> { 1, 2 });

    const auto actions = makeState (snapshot, 1);
    REQUIRE (actions.ok());
    CHECK (actions.pitchNudge.enabled);
    CHECK (actions.timeNudge.enabled);
    CHECK (actions.inspectorControls.enabled);
    CHECK (actions.resetSelection.enabled);
    CHECK (actions.fitSelection.enabled);
    CHECK (actions.joinNotes.enabled);
    CHECK (actions.joinNotes.noteIds == std::vector<int> { 1, 2 });
    CHECK (actions.moveSharedBoundary.enabled);
    CHECK_FALSE (actions.resizeOutputEnd.enabled);
    CHECK_FALSE (actions.splitNote.enabled);
    CHECK (actions.toggleBypass.enabled);
    CHECK (actions.automaticAudition.enabled);
    CHECK (actions.bypassActionLabel == "Hear original");
    CHECK (actions.description.find ("2 edited") != std::string::npos);

    auto incompatibleEdit = makeEdit (2);
    incompatibleEdit.targetMidi = 67.0f;
    const auto incompatibleSnapshot = vocal_editor_snapshot::makeSnapshot (
        analysis, { makeEdit (1), incompatibleEdit }, 1.0, viewport, { 1, 2 });
    REQUIRE (incompatibleSnapshot.ok());
    CHECK (incompatibleSnapshot.joinNoteIds.empty());
    CHECK (incompatibleSnapshot.sharedBoundaryNoteIds
           == std::vector<int> { 1, 2 });
    const auto incompatible = makeState (incompatibleSnapshot, 1);
    REQUIRE (incompatible.ok());
    CHECK_FALSE (incompatible.joinNotes.enabled);
    CHECK (incompatible.moveSharedBoundary.enabled);

    const auto singleSnapshot = vocal_editor_snapshot::makeSnapshot (
        analysis, { makeEdit (1), makeEdit (2) }, 1.0, viewport, { 1 });
    const auto single = makeState (singleSnapshot, 1);
    REQUIRE (single.ok());
    CHECK (single.resizeOutputEnd.enabled);
    CHECK (single.splitNote.enabled);
    CHECK_FALSE (single.joinNotes.enabled);
    CHECK_FALSE (single.moveSharedBoundary.enabled);

    const auto bypassedSnapshot = vocal_editor_snapshot::makeSnapshot (
        analysis, { makeEdit (1), makeEdit (2) }, 1.0, viewport, { 1 }, {}, true);
    const auto bypassed = makeState (bypassedSnapshot, 1);
    REQUIRE (bypassed.ok());
    CHECK (bypassed.bypassed);
    CHECK (bypassed.bypassActionLabel == "Hear corrected");
    CHECK_FALSE (bypassed.automaticAudition.enabled);
    CHECK_FALSE (bypassed.automaticAudition.disabledReason.empty());
}

TEST_CASE ("Vocal editor actions explain disabled and inconsistent state",
           "[model][vocal-pitch][editor-actions]")
{
    using namespace vocal_editor_actions;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.13;
    note.centerMidi = 60.0f;
    note.curve = { { 0.10, 60.0f, 0.9f }, { 0.13, 60.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { note };
    const vocal_editor_view::Viewport viewport {
        0.0, 0.50, 48.0f, 72.0f, 500.0, 300.0
    };
    const auto emptySnapshot = vocal_editor_snapshot::makeSnapshot (
        analysis, {}, 0.5, viewport, {});
    const auto empty = makeState (emptySnapshot, 0);
    REQUIRE (empty.ok());
    CHECK_FALSE (empty.pitchNudge.enabled);
    CHECK_FALSE (empty.inspectorControls.enabled);
    CHECK_FALSE (empty.resetSelection.enabled);
    CHECK_FALSE (empty.fitSelection.enabled);
    CHECK_FALSE (empty.toggleBypass.enabled);
    CHECK_FALSE (empty.automaticAudition.enabled);
    CHECK_FALSE (empty.pitchNudge.disabledReason.empty());

    const auto selectedSnapshot = vocal_editor_snapshot::makeSnapshot (
        analysis, {}, 0.5, viewport, { 1 });
    const auto selected = makeState (selectedSnapshot, 1);
    REQUIRE (selected.ok());
    CHECK (selected.resizeOutputEnd.enabled);
    CHECK_FALSE (selected.splitNote.enabled);
    CHECK (selected.splitNote.disabledReason.find ("too short")
           != std::string::npos);
    CHECK_FALSE (selected.resetSelection.enabled);

    auto bypassedWindow = selectedSnapshot;
    bypassedWindow.bypassed = true;
    const auto bypassed = makeState (bypassedWindow, 1);
    REQUIRE (bypassed.ok());
    CHECK (bypassed.toggleBypass.enabled);
    CHECK (bypassed.pitchNudge.enabled);
    CHECK_FALSE (bypassed.automaticAudition.enabled);

    auto inconsistent = selectedSnapshot;
    inconsistent.inspector.editedNotes = inconsistent.totalEditedNotes + 1;
    const auto rejected = makeState (inconsistent, 1);
    REQUIRE_FALSE (rejected.ok());
    CHECK_FALSE (rejected.error.empty());
    CHECK_FALSE (rejected.pitchNudge.enabled);
}

TEST_CASE ("Vocal editor keyboard routes accessible commands to canonical requests",
           "[model][vocal-pitch][editor-keyboard]")
{
    using namespace vocal_editor_keyboard;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.confidence = 0.95f;
        note.curve = { { start, midi, 0.95f }, { end, midi, 0.95f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.40, 0.80, 64.0f)
    };
    const auto makeEdit = [] (int id)
    {
        dsp::vocal::NoteRenderEdit edit;
        edit.noteId = id;
        edit.useTarget = true;
        edit.targetMidi = 62.0f;
        return edit;
    };
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 800.0, 360.0
    };
    const auto pair = vocal_editor_snapshot::makeSnapshot (
        analysis, { makeEdit (1), makeEdit (2) }, 1.0, viewport, { 1, 2 });
    REQUIRE (pair.ok());

    const auto previous = plan (pair, 1, Command::navigatePrevious);
    CHECK (previous.enabled());
    CHECK (previous.kind == RequestKind::navigatePrevious);
    CHECK (previous.shortcut == "Shift+Tab");
    const auto next = plan (pair, 1, Command::navigateNext);
    CHECK (next.kind == RequestKind::navigateNext);
    CHECK (next.label == "Next vocal note");

    const auto pitch = plan (pair, 1, Command::pitchUp, 0.5, 0.01);
    REQUIRE (pitch.enabled());
    CHECK (pitch.kind == RequestKind::editIntent);
    CHECK (pitch.intent.kind
           == vocal_editor_interaction::IntentKind::transposeSelection);
    CHECK (pitch.intent.deltaSemitones == Approx (0.5));
    CHECK (pitch.noteIds == std::vector<int> { 1, 2 });
    const auto earlier = plan (pair, 1, Command::timeEarlier, 0.5, 0.025);
    REQUIRE (earlier.enabled());
    CHECK (earlier.intent.deltaSeconds == Approx (-0.025));

    const auto boundary = plan (pair, 1, Command::boundaryLater, 1.0, 0.01);
    REQUIRE (boundary.enabled());
    CHECK (boundary.intent.kind
           == vocal_editor_interaction::IntentKind::moveSharedBoundary);
    CHECK (boundary.intent.noteIds == std::vector<int> { 1, 2 });
    CHECK (boundary.intent.requestedSourceSeconds == Approx (0.41));
    const auto join = plan (pair, 1, Command::joinNotes);
    REQUIRE (join.enabled());
    CHECK (join.intent.kind == vocal_editor_interaction::IntentKind::joinNotes);
    CHECK (join.shortcut == "J");

    const auto reset = plan (pair, 1, Command::resetSelection);
    CHECK (reset.kind == RequestKind::resetSelection);
    CHECK (reset.noteIds == std::vector<int> { 1, 2 });
    const auto fit = plan (pair, 1, Command::fitSelection);
    CHECK (fit.kind == RequestKind::fitSelection);
    const auto bypass = plan (pair, 1, Command::toggleBypass);
    CHECK (bypass.kind == RequestKind::setBypassed);
    CHECK (bypass.requestedBypassed);
    const auto audition = plan (pair, 1, Command::automaticAudition);
    CHECK (audition.kind == RequestKind::automaticAudition);

    const auto single = vocal_editor_snapshot::makeSnapshot (
        analysis, { makeEdit (1), makeEdit (2) }, 1.0, viewport, { 1 });
    const auto split = plan (single, 1, Command::splitNote);
    REQUIRE (split.enabled());
    CHECK (split.intent.kind == vocal_editor_interaction::IntentKind::splitNote);
    CHECK (split.intent.requestedSourceSeconds == Approx (0.25));
    const auto resize = plan (single, 1, Command::resizeEarlier, 1.0, 0.05);
    REQUIRE (resize.enabled());
    CHECK (resize.intent.kind
           == vocal_editor_interaction::IntentKind::resizeOutputEnd);
    CHECK (resize.intent.requestedOutputEndSeconds == Approx (0.35));
    const auto unavailableJoin = plan (single, 1, Command::joinNotes);
    CHECK_FALSE (unavailableJoin.enabled());
    CHECK_FALSE (unavailableJoin.disabledReason.empty());
}

TEST_CASE ("Vocal editor keyboard fails closed for disabled or invalid commands",
           "[model][vocal-pitch][editor-keyboard]")
{
    using namespace vocal_editor_keyboard;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.40;
    note.centerMidi = 60.0f;
    note.curve = { { 0.10, 60.0f, 0.9f }, { 0.40, 60.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { note };
    const vocal_editor_view::Viewport viewport {
        0.0, 0.50, 48.0f, 72.0f, 500.0, 300.0
    };
    const auto empty = vocal_editor_snapshot::makeSnapshot (
        analysis, {}, 0.5, viewport, {});
    const auto noPitch = plan (empty, 0, Command::pitchUp);
    CHECK_FALSE (noPitch.enabled());
    CHECK_FALSE (noPitch.invalid);
    CHECK_FALSE (noPitch.disabledReason.empty());
    const auto navigation = plan (empty, 0, Command::navigateNext);
    CHECK (navigation.enabled());

    auto noNotes = empty;
    noNotes.layout.notes.clear();
    noNotes.layout.curves.clear();
    const auto noNavigation = plan (noNotes, 0, Command::navigateNext);
    CHECK_FALSE (noNavigation.enabled());
    CHECK (noNavigation.disabledReason.find ("No visible") != std::string::npos);

    const auto badStep = plan (
        empty, 0, Command::navigateNext, 0.0, 0.01);
    REQUIRE (badStep.invalid);
    CHECK_FALSE (badStep.enabled());
    CHECK_FALSE (badStep.error.empty());
    auto invalidSnapshot = empty;
    invalidSnapshot.invalid = true;
    const auto invalid = plan (
        invalidSnapshot, 0, Command::toggleBypass);
    REQUIRE (invalid.invalid);
    CHECK_FALSE (invalid.enabled());
}

TEST_CASE ("Vocal editor frame atomically binds snapshot scene focus and actions",
           "[model][vocal-pitch][editor-frame]")
{
    using namespace vocal_editor_frame;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.40;
    note.centerMidi = 60.0f;
    note.confidence = 0.95f;
    note.curve = { { 0.10, 59.8f, 0.9f }, { 0.40, 60.2f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    analysis.notes = { note };
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    const vocal_editor_view::Viewport viewport {
        0.0, 0.50, 48.0f, 72.0f, 500.0, 300.0
    };
    const auto snapshot = vocal_editor_snapshot::makeSnapshot (
        analysis, { edit }, 0.5, viewport, { 1 });
    REQUIRE (snapshot.ok());

    const auto frame = makeFrame (snapshot, 1);
    REQUIRE (frame.ok());
    CHECK (frame.revision != 0);
    CHECK (frame.snapshot.inspector.noteIds == std::vector<int> { 1 });
    REQUIRE (frame.scene.notes.size() == 1);
    CHECK (frame.scene.notes.front().focused);
    CHECK (frame.scene.notes.front().selected);
    CHECK (frame.actions.pitchNudge.enabled);
    CHECK (frame.actions.resizeOutputEnd.enabled);
    CHECK (frame.focusedNoteId == 1);
    CHECK (frame.focusedDescription.find ("Note 1") != std::string::npos);
    CHECK (frame.description.find ("Focused: Note 1") != std::string::npos);
    const auto keyboard = vocal_editor_keyboard::plan (
        frame, vocal_editor_keyboard::Command::pitchUp, 0.5, 0.01);
    REQUIRE (keyboard.enabled());
    CHECK (keyboard.frameRevision == frame.revision);
    CHECK (keyboard.intent.deltaSemitones == Approx (0.5));
    const auto repeatedFrame = makeFrame (snapshot, 1);
    REQUIRE (repeatedFrame.ok());
    CHECK (repeatedFrame.revision == frame.revision);
    auto changedEdit = edit;
    changedEdit.targetMidi = 63.0f;
    const auto changedFrame = makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { changedEdit }, 0.5, viewport, { 1 }), 1);
    REQUIRE (changedFrame.ok());
    CHECK (changedFrame.revision != frame.revision);

    const auto noFocus = makeFrame (snapshot, 0);
    REQUIRE (noFocus.ok());
    CHECK (noFocus.revision != frame.revision);
    CHECK (noFocus.focusedDescription.empty());
    CHECK_FALSE (noFocus.actions.pitchNudge.enabled);
    CHECK_FALSE (makeFrame (snapshot, 99).ok());

    auto inconsistent = snapshot;
    inconsistent.hiddenSelectedNotes = 1;
    const auto rejected = makeFrame (inconsistent, 1);
    REQUIRE_FALSE (rejected.ok());
    CHECK (rejected.snapshot.layout.notes.empty());
    CHECK (rejected.scene.notes.empty());
    CHECK_FALSE (rejected.error.empty());
}

TEST_CASE ("Vocal editor frame rejects invalid constituents without partial state",
           "[model][vocal-pitch][editor-frame]")
{
    using namespace vocal_editor_frame;
    vocal_editor_snapshot::Snapshot invalidSnapshot;
    invalidSnapshot.invalid = true;
    invalidSnapshot.error = "stale frame";
    const auto stale = makeFrame (invalidSnapshot, 0);
    REQUIRE_FALSE (stale.ok());
    CHECK (stale.error == "stale frame");
    CHECK (stale.description.empty());
    CHECK (stale.scene.notes.empty());
    const auto keyboard = vocal_editor_keyboard::plan (
        stale, vocal_editor_keyboard::Command::toggleBypass);
    REQUIRE (keyboard.invalid);
    CHECK_FALSE (keyboard.enabled());
    CHECK (keyboard.error == "stale frame");
}

TEST_CASE ("Vocal editor workflow dispatches frame-bound local requests",
           "[model][vocal-pitch][editor-workflow]")
{
    using namespace vocal_editor_workflow;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.curve = { { start, midi, 0.9f }, { end, midi, 0.9f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    analysis.notes = {
        makeNote (1, 0.10, 0.35, 60.0f),
        makeNote (2, 0.55, 0.80, 64.0f)
    };
    dsp::vocal::NoteRenderEdit firstEdit;
    firstEdit.noteId = 1;
    firstEdit.useTarget = true;
    firstEdit.targetMidi = 62.0f;
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 800.0, 360.0
    };
    const auto frame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { firstEdit }, 1.0, viewport, { 1 }), 1);
    REQUIRE (frame.ok());
    auto changedEdit = firstEdit;
    changedEdit.targetMidi = 63.0f;
    const auto changedFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { changedEdit }, 1.0, viewport, { 1 }), 1);
    REQUIRE (changedFrame.ok());
    REQUIRE (changedFrame.revision != frame.revision);
    VocalAnalysisCoordinator coordinator;
    VocalEditorSession idleSession (coordinator);
    Options options;
    options.viewport = { 0.0, 1.0, 0.0f, 127.0f, 0.05, 6.0f };
    const auto idleRecovery = requestForStaleRecovery (idleSession);
    CHECK_FALSE (idleRecovery.enabled());
    CHECK_FALSE (idleRecovery.disabledReason.empty());

    vocal_project::NoteControlPatch controlPatch;
    controlPatch.drift = 0.5f;
    const auto controlRequest = requestForInspectorControls (
        frame, controlPatch);
    REQUIRE (controlRequest.enabled());
    CHECK (controlRequest.frameRevision == frame.revision);
    CHECK (controlRequest.noteIds == std::vector<int> { 1 });
    const auto rejectedControl = dispatchInspectorControls (
        frame, controlRequest, idleSession, nullptr);
    REQUIRE (rejectedControl.ok());
    CHECK_FALSE (rejectedControl.accepted);
    CHECK (rejectedControl.frameNeedsRefresh);
    auto forgedControl = controlRequest;
    forgedControl.noteIds = { 2 };
    CHECK_FALSE (dispatchInspectorControls (
        frame, forgedControl, idleSession, nullptr).ok());
    auto invalidPatch = controlPatch;
    invalidPatch.gainDb = std::numeric_limits<float>::quiet_NaN();
    const auto invalidControl = requestForInspectorControls (
        frame, invalidPatch);
    CHECK_FALSE (invalidControl.enabled());
    CHECK (invalidControl.invalid);
    const auto emptyFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { firstEdit }, 1.0, viewport, {}), 0);
    REQUIRE (emptyFrame.ok());
    const auto disabledControl = requestForInspectorControls (
        emptyFrame, controlPatch);
    CHECK_FALSE (disabledControl.enabled());
    CHECK_FALSE (disabledControl.disabledReason.empty());

    auto automaticOptions = vocal_project::AutomaticCorrectionOptions {};
    automaticOptions.strength =
        vocal_project::AutomaticCorrectionStrength::strong;
    const auto automaticApplyRequest = requestForAutomaticApply (
        frame, automaticOptions);
    REQUIRE (automaticApplyRequest.enabled());
    CHECK (automaticApplyRequest.frameRevision == frame.revision);
    const auto rejectedAutomatic = dispatchAutomaticApply (
        frame, automaticApplyRequest, idleSession, nullptr);
    REQUIRE (rejectedAutomatic.ok());
    CHECK_FALSE (rejectedAutomatic.accepted);
    CHECK (rejectedAutomatic.correction.blocked);
    CHECK (rejectedAutomatic.frameNeedsRefresh);
    CHECK_FALSE (dispatchAutomaticApply (
        changedFrame, automaticApplyRequest, idleSession, nullptr).ok());
    auto invalidAutomaticOptions = automaticOptions;
    invalidAutomaticOptions.minimumDurationSeconds =
        std::numeric_limits<double>::quiet_NaN();
    const auto invalidAutomatic = requestForAutomaticApply (
        frame, invalidAutomaticOptions);
    CHECK_FALSE (invalidAutomatic.enabled());
    CHECK (invalidAutomatic.invalid);
    const auto bypassedFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { firstEdit }, 1.0, viewport, { 1 }, {}, true), 1);
    REQUIRE (bypassedFrame.ok());
    const auto disabledAutomatic = requestForAutomaticApply (
        bypassedFrame, automaticOptions);
    CHECK_FALSE (disabledAutomatic.enabled());
    CHECK_FALSE (disabledAutomatic.disabledReason.empty());

    const auto nextRequest = vocal_editor_keyboard::plan (
        frame, vocal_editor_keyboard::Command::navigateNext);
    CHECK (nextRequest.frameRevision == frame.revision);
    CHECK_FALSE (dispatch (
        changedFrame, nextRequest, idleSession, options, nullptr).ok());
    const auto next = dispatch (
        frame, nextRequest, idleSession, options, nullptr);
    REQUIRE (next.ok());
    CHECK (next.accepted);
    CHECK (next.changed);
    CHECK (next.focusedNoteId == 2);
    CHECK (next.selectedNoteIds == std::vector<int> { 2 });
    CHECK (next.frameNeedsRefresh);

    const auto previousRequest = vocal_editor_keyboard::plan (
        frame, vocal_editor_keyboard::Command::navigatePrevious);
    const auto previous = dispatch (
        frame, previousRequest, idleSession, options, nullptr);
    REQUIRE (previous.ok());
    CHECK_FALSE (previous.accepted);
    CHECK (previous.error.find ("no previous") != std::string::npos);

    const auto fitRequest = vocal_editor_keyboard::plan (
        frame, vocal_editor_keyboard::Command::fitSelection);
    const auto fitted = dispatch (
        frame, fitRequest, idleSession, options, nullptr);
    REQUIRE (fitted.ok());
    REQUIRE (fitted.viewport.has_value());
    CHECK (fitted.accepted);
    CHECK (fitted.frameNeedsRefresh);
    CHECK (fitted.viewport->startSeconds < 0.10);
    CHECK (fitted.viewport->endSeconds > 0.35);

    const auto auditionRequest = vocal_editor_keyboard::plan (
        frame, vocal_editor_keyboard::Command::automaticAudition);
    const auto audition = dispatch (
        frame, auditionRequest, idleSession, options, nullptr);
    REQUIRE (audition.ok());
    CHECK (audition.accepted);
    CHECK (audition.auditionRequested);
    CHECK_FALSE (audition.frameNeedsRefresh);

    auto forged = fitRequest;
    forged.noteIds = { 2 };
    const auto rejected = dispatch (
        frame, forged, idleSession, options, nullptr);
    REQUIRE_FALSE (rejected.ok());
    CHECK_FALSE (rejected.error.empty());
    auto disabled = vocal_editor_keyboard::plan (
        frame, vocal_editor_keyboard::Command::joinNotes);
    REQUIRE_FALSE (disabled.enabled());
    CHECK_FALSE (dispatch (
        frame, disabled, idleSession, options, nullptr).ok());
    juce::AudioBuffer<float> dryInput (1, 16);
    dryInput.clear();
    const auto invalidAudition = renderAutomaticAudition (
        frame, fitRequest, idleSession, dryInput, 48000.0, 0.0);
    REQUIRE_FALSE (invalidAudition.ok());
    CHECK_FALSE (invalidAudition.accepted);
    CHECK (invalidAudition.preview.correction.blocked);
    CHECK (invalidAudition.preview.render.audio.getNumSamples() == 16);
    CHECK (invalidAudition.preview.render.plan.invalidAnalysis);
    const auto crossFrameAudition = renderAutomaticAudition (
        changedFrame, auditionRequest, idleSession,
        dryInput, 48000.0, 0.0);
    REQUIRE_FALSE (crossFrameAudition.ok());
    CHECK (crossFrameAudition.preview.correction.blocked);
    CHECK (crossFrameAudition.error.find ("another frame")
           != std::string::npos);
}

TEST_CASE ("Vocal editor painter renders deterministic gated scene layers",
           "[model][vocal-pitch][editor-painter]")
{
    using namespace vocal_editor_painter;
    struct GraphicsCacheCleanup
    {
        ~GraphicsCacheCleanup()
        {
            juce::Typeface::clearTypefaceCache();
            juce::DeletedAtShutdown::deleteAll();
        }
    } graphicsCacheCleanup;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.42;
    note.centerMidi = 60.0f;
    note.confidence = 0.95f;
    note.curve = { { 0.10, 59.8f, 0.9f },
                   { 0.26, 60.2f, 0.95f },
                   { 0.42, 60.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    analysis.notes = { note };
    analysis.unpitched.push_back ({
        0.45, 0.58, dsp::vocal::FrameKind::sibilant
    });
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    edit.timingOffsetSeconds = 0.02;
    const vocal_editor_view::Viewport viewport {
        0.0, 0.80, 48.0f, 72.0f, 640.0, 360.0
    };
    const auto frame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { edit }, 0.8, viewport, { 1 }), 1);
    REQUIRE (frame.ok());
    CHECK (productionRegistrationEnabled);

    juce::Image first (juce::Image::ARGB, 680, 400, true);
    juce::Image repeated (juce::Image::ARGB, 680, 400, true);
    const juce::Rectangle<float> target { 20.0f, 20.0f, 640.0f, 360.0f };
    // Each Graphics ends before its image is read: on Windows the image is
    // drawn with Direct2D and reads as blank while a Graphics is still open.
    const auto painted = [&] {
        juce::Graphics graphics (first);
        return paint (graphics, frame, target, theme::palettes::graphite);
    }();
    const auto repeatedPaint = [&] {
        juce::Graphics graphics (repeated);
        return paint (graphics, frame, target, theme::palettes::graphite);
    }();
    REQUIRE (painted.ok());
    REQUIRE (repeatedPaint.ok());
    CHECK (painted.gridLines == frame.scene.pitchGrid.size()
        + frame.scene.timeGrid.size());
    CHECK (painted.protectedRegions == 1);
    CHECK (painted.curves == 2);
    CHECK (painted.notes == 1);
    CHECK (painted.selectionOutlines == 1);
    CHECK (painted.labels > 0);
    CHECK (first.getPixelAt (0, 0).isTransparent());

    size_t opaquePixels = 0;
    size_t repeatedDifferences = 0;
    for (int y = 0; y < first.getHeight(); ++y)
        for (int x = 0; x < first.getWidth(); ++x)
        {
            const auto left = first.getPixelAt (x, y);
            const auto right = repeated.getPixelAt (x, y);
            if (! left.isTransparent()) ++opaquePixels;
            if (left.getARGB() != right.getARGB()) ++repeatedDifferences;
        }
    CHECK (opaquePixels > 640u * 300u);
    CHECK (repeatedDifferences == 0);

    juce::Image safe (juce::Image::ARGB, 680, 400, true);
    const auto safePaint = [&] {
        juce::Graphics graphics (safe);
        return paint (graphics, frame, target,
            theme::palettes::graphite, { true, false });
    }();
    REQUIRE (safePaint.ok());
    CHECK (safePaint.labels == 0);
    size_t safeDifferences = 0;
    for (int y = 20; y < 380; ++y)
        for (int x = 20; x < 660; ++x)
            if (first.getPixelAt (x, y).getARGB()
                != safe.getPixelAt (x, y).getARGB())
                ++safeDifferences;
    CHECK (safeDifferences > 100);
}

TEST_CASE ("Vocal editor minor grid lines are the theme's soft hairline in every theme",
           "[model][vocal-pitch][editor-painter][theme]")
{
    // The minor grid was lineSoft.withAlpha (0.42f), which replaced the
    // token's own alpha: 42% white in Graphite, brighter than the major grid,
    // and 42% of High Contrast's deliberately visible grey.
    using test::contrastRatio;
    for (const auto* palette : { &theme::palettes::graphite, &theme::palettes::paper,
                                 &theme::palettes::contrast })
    {
        const auto colours = vocal_editor_painter::coloursFor (*palette, false);
        const auto background = colours.background;
        const auto strength = [&] (juce::Colour line)
        {
            return contrastRatio (background.overlaidWith (line), background);
        };

        INFO ("palette background #" << background.toDisplayString (false));
        CHECK (strength (colours.minorGrid) < strength (colours.majorGrid));
        CHECK (strength (colours.minorGrid) >= strength (palette->lineSoft) - 0.01f);
    }
}

TEST_CASE ("Vocal editor painter rejects invalid frames before touching pixels",
           "[model][vocal-pitch][editor-painter]")
{
    using namespace vocal_editor_painter;
    vocal_editor_frame::Frame invalidFrame;
    invalidFrame.invalid = true;
    juce::Image image (juce::Image::ARGB, 64, 64, true);
    const auto rejected = [&] {
        juce::Graphics graphics (image);   // ended before the image is read (Direct2D)
        return paint (graphics, invalidFrame, { 0.0f, 0.0f, 64.0f, 64.0f });
    }();
    REQUIRE_FALSE (rejected.ok());
    CHECK_FALSE (rejected.error.empty());
    CHECK (image.getPixelAt (32, 32).isTransparent());
    const auto badBounds = [&] {
        juce::Graphics graphics (image);
        return paint (graphics, {}, { 0.0f, 0.0f, 0.0f, 64.0f });
    }();
    CHECK_FALSE (badBounds.ok());
    CHECK (image.getPixelAt (32, 32).isTransparent());
}

TEST_CASE ("Vocal editor overlay projects transient interaction without mutation",
           "[model][vocal-pitch][editor-overlay]")
{
    using namespace vocal_editor_overlay;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.curve = { { start, midi, 0.9f }, { end, midi, 0.9f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.40, 0.80, 64.0f)
    };
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 640.0, 360.0
    };
    const auto frame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, {}, 1.0, viewport, { 1, 2 }), 1);
    REQUIRE (frame.ok());
    vocal_editor_interaction::Intent drag;
    drag.kind = vocal_editor_interaction::IntentKind::transposeSelection;
    drag.anchorNoteId = 1;
    drag.noteIds = { 1, 2 };
    drag.deltaSemitones = 2.0;
    Input input;
    input.hover = { 1, vocal_editor_interaction::HitZone::rightEdge };
    input.previewIntent = drag;
    input.lasso = vocal_editor_view::Rectangle { 30.0, 40.0, 180.0, 120.0 };
    input.playheadSeconds = 0.50;
    const auto overlay = makeOverlay (frame, input);
    REQUIRE (overlay.ok());
    CHECK (overlay.hover.noteId == 1);
    REQUIRE (overlay.hoverHandle.has_value());
    CHECK (overlay.hoverHandle->width == Approx (6.0));
    REQUIRE (overlay.ghostNotes.size() == 2);
    CHECK (overlay.ghostNotes[0].bounds.y
           == Approx (frame.snapshot.layout.notes[0].bounds.y - 30.0));
    REQUIRE (overlay.lasso.has_value());
    CHECK (overlay.lasso->width == Approx (180.0));
    REQUIRE (overlay.verticalGuides.size() == 1);
    CHECK (overlay.verticalGuides.front().kind == GuideKind::playhead);
    CHECK (overlay.verticalGuides.front().position == Approx (320.0));
    CHECK (overlay.description.find ("drag preview") != std::string::npos);
    CHECK (overlay.description.find ("lasso") != std::string::npos);

    juce::Image image (juce::Image::ARGB, 640, 360, true);
    // Each Graphics ends before the image is read or copied: on Windows the
    // image is drawn with Direct2D and reads as blank while one is open.
    const auto basePaint = [&] {
        juce::Graphics graphics (image);
        return vocal_editor_painter::paint (
            graphics, frame, { 0.0f, 0.0f, 640.0f, 360.0f },
            theme::palettes::graphite, { false, false });
    }();
    REQUIRE (basePaint.ok());
    const auto beforeOverlay = image.createCopy();
    const auto overlayPaint = [&] {
        juce::Graphics graphics (image);
        return vocal_editor_painter::paintOverlay (
            graphics, frame, overlay, { 0.0f, 0.0f, 640.0f, 360.0f });
    }();
    REQUIRE (overlayPaint.ok());
    CHECK (overlayPaint.notes == 2);
    CHECK (overlayPaint.selectionOutlines == 1);
    CHECK (overlayPaint.gridLines == 1);
    size_t changedPixels = 0;
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
            if (image.getPixelAt (x, y).getARGB()
                != beforeOverlay.getPixelAt (x, y).getARGB())
                ++changedPixels;
    CHECK (changedPixels > 100);
}

TEST_CASE ("Vocal editor overlay maps structural guides and rejects stale input",
           "[model][vocal-pitch][editor-overlay]")
{
    using namespace vocal_editor_overlay;
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.10;
    first.endSeconds = 0.40;
    first.centerMidi = 60.0f;
    first.curve = { { 0.10, 60.0f, 0.9f }, { 0.40, 60.0f, 0.9f } };
    dsp::vocal::Note second;
    second.id = 2;
    second.startSeconds = 0.40;
    second.endSeconds = 0.80;
    second.centerMidi = 64.0f;
    second.curve = { { 0.40, 64.0f, 0.9f }, { 0.80, 64.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { first, second };
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0
    };
    const auto frame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, {}, 1.0, viewport, { 1, 2 }), 1);
    REQUIRE (frame.ok());

    Input splitInput;
    splitInput.previewIntent = vocal_editor_interaction::planSplit (
        frame.snapshot.layout, 1, 250.0);
    const auto split = makeOverlay (frame, splitInput);
    REQUIRE (split.ok());
    REQUIRE (split.verticalGuides.size() == 1);
    CHECK (split.verticalGuides.front().kind == GuideKind::split);
    CHECK (split.verticalGuides.front().position == Approx (250.0));

    Input boundaryInput;
    boundaryInput.previewIntent =
        vocal_editor_interaction::planSharedBoundary (
            frame.snapshot.layout, 1, 2, 450.0);
    const auto boundary = makeOverlay (frame, boundaryInput);
    REQUIRE (boundary.ok());
    CHECK (boundary.verticalGuides.front().kind == GuideKind::sharedBoundary);
    CHECK (boundary.verticalGuides.front().position == Approx (450.0));

    Input joinInput;
    joinInput.previewIntent = vocal_editor_interaction::planJoin (
        frame.snapshot.layout, 1, 2);
    const auto join = makeOverlay (frame, joinInput);
    REQUIRE (join.ok());
    CHECK (join.verticalGuides.front().position == Approx (400.0));
    CHECK (join.verticalGuides.front().description == "Join boundary");

    Input missingHover;
    missingHover.hover = { 99, vocal_editor_interaction::HitZone::body };
    CHECK_FALSE (makeOverlay (frame, missingHover).ok());
    Input badPlayhead;
    badPlayhead.playheadSeconds = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE (makeOverlay (frame, badPlayhead).ok());
    Input outsideLasso;
    outsideLasso.lasso = vocal_editor_view::Rectangle {
        1200.0, 600.0, 10.0, 10.0
    };
    CHECK_FALSE (makeOverlay (frame, outsideLasso).ok());
    auto invalidFrame = frame;
    invalidFrame.invalid = true;
    CHECK_FALSE (makeOverlay (invalidFrame, {}).ok());
}

TEST_CASE ("Vocal editor accessibility exposes stable notes and command reasons",
           "[model][vocal-pitch][editor-accessibility]")
{
    using namespace vocal_editor_accessibility;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.curve = { { start, midi, 0.9f }, { end, midi, 0.9f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.40, 0.80, 64.0f)
    };
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 800.0, 360.0
    };
    const auto frame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { edit }, 1.0, viewport, { 1 }), 1);
    REQUIRE (frame.ok());
    const auto tree = makeTree (frame);
    REQUIRE (tree.ok());
    CHECK (tree.root.id == "vocal-editor");
    CHECK (tree.root.role == Role::editor);
    CHECK (tree.root.value == "Corrections active");
    CHECK (tree.root.bounds.width == Approx (800.0));
    REQUIRE (tree.notes.size() == 2);
    CHECK (tree.notes[0].id == "vocal-note-1");
    CHECK (tree.notes[0].role == Role::note);
    CHECK (tree.notes[0].value == "Note 1 of 2");
    CHECK (tree.notes[0].selected);
    CHECK (tree.notes[0].focused);
    CHECK_FALSE (tree.notes[1].selected);
    CHECK (tree.notes[1].value == "Note 2 of 2");
    REQUIRE (tree.commands.size() == commandOrder.size());
    CHECK (tree.traversalOrder.size()
           == 1 + tree.notes.size() + tree.commands.size());
    CHECK (tree.traversalOrder[0] == "vocal-editor");
    CHECK (tree.traversalOrder[1] == "vocal-note-1");
    const auto findCommand = [&tree] (const std::string& label)
    {
        return std::find_if (tree.commands.begin(), tree.commands.end(),
            [&label] (const auto& node) { return node.label == label; });
    };
    const auto pitch = findCommand ("Raise selected notes");
    REQUIRE (pitch != tree.commands.end());
    CHECK (pitch->enabled);
    CHECK (pitch->value == "Up");
    const auto join = findCommand ("Join selected notes");
    REQUIRE (join != tree.commands.end());
    CHECK_FALSE (join->enabled);
    CHECK_FALSE (join->description.empty());
    const auto automatic = findCommand ("Audition automatic correction");
    REQUIRE (automatic != tree.commands.end());
    CHECK_FALSE (automatic->enabled);
    CHECK (automatic->description.find ("unavailable") != std::string::npos);

    const auto pairFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { edit }, 1.0, viewport, { 1, 2 }), 1);
    const auto pairTree = makeTree (pairFrame);
    REQUIRE (pairTree.ok());
    const auto enabledJoin = std::find_if (
        pairTree.commands.begin(), pairTree.commands.end(),
        [] (const auto& node) { return node.label == "Join selected notes"; });
    REQUIRE (enabledJoin != pairTree.commands.end());
    CHECK (enabledJoin->enabled);
}

TEST_CASE ("Vocal editor accessibility announces meaningful frame changes once",
           "[model][vocal-pitch][editor-accessibility]")
{
    using namespace vocal_editor_accessibility;
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.10;
    first.endSeconds = 0.40;
    first.centerMidi = 60.0f;
    first.curve = { { 0.10, 60.0f, 0.9f }, { 0.40, 60.0f, 0.9f } };
    dsp::vocal::Note second;
    second.id = 2;
    second.startSeconds = 0.40;
    second.endSeconds = 0.80;
    second.centerMidi = 64.0f;
    second.curve = { { 0.40, 64.0f, 0.9f }, { 0.80, 64.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { first, second };
    dsp::vocal::NoteRenderEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 800.0, 360.0
    };
    const auto firstFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { edit }, 1.0, viewport, { 1 }), 1);
    const auto secondFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { edit }, 1.0, viewport, { 2 }), 2);
    REQUIRE (firstFrame.ok());
    REQUIRE (secondFrame.ok());
    const auto initial = announceInitial (firstFrame);
    CHECK (initial.priority == AnnouncementPriority::polite);
    CHECK_FALSE (initial.empty());
    const auto focus = announceChange (firstFrame, secondFrame);
    CHECK (focus.priority == AnnouncementPriority::polite);
    CHECK (focus.text.find ("Note 2") != std::string::npos);

    const auto selectedPair = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { edit }, 1.0, viewport, { 1, 2 }), 1);
    const auto selection = announceChange (firstFrame, selectedPair);
    CHECK (selection.text.find ("2 vocal notes selected") != std::string::npos);
    const auto bypassed = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { edit }, 1.0, viewport, { 1 }, {}, true), 1);
    const auto bypass = announceChange (firstFrame, bypassed);
    CHECK (bypass.text == "Vocal corrections bypassed.");
    CHECK (announceChange (firstFrame, firstFrame).empty());

    auto stale = firstFrame;
    stale.invalid = true;
    stale.error = "Vocal editor belongs to stale audio.";
    const auto alert = announceChange (firstFrame, stale);
    CHECK (alert.priority == AnnouncementPriority::assertive);
    CHECK (alert.text.find ("stale audio") != std::string::npos);
    const auto invalidTreeResult = makeTree (stale);
    REQUIRE_FALSE (invalidTreeResult.ok());
    CHECK (invalidTreeResult.notes.empty());
    CHECK (invalidTreeResult.commands.empty());
}

TEST_CASE ("Vocal editor component layout wraps recovery controls at release minimum",
           "[model][vocal-pitch][editor-layout]")
{
    using namespace vocal_pitch_component_layout;
    const auto standard = makeLayout (980, 620, 7);
    REQUIRE (standard.ok());
    REQUIRE (standard.buttons.size() == 7);
    CHECK (standard.canvas.height >= 96);
    CHECK (standard.buttons.front().y == standard.buttons.back().y);

    // The 820x520 application minimum leaves a centred floating panel at most
    // 772x472 including its 32-pixel title bar, or 772x440 for this content.
    const auto releaseMinimum = makeLayout (772, 440, 7);
    REQUIRE (releaseMinimum.ok());
    REQUIRE (releaseMinimum.buttons.size() == 7);
    CHECK (releaseMinimum.buttons.front().y
           == releaseMinimum.buttons.back().y);
    CHECK (releaseMinimum.canvas.height >= 96);

    const auto recovery = makeLayout (772, 440, 8);
    REQUIRE (recovery.ok());
    REQUIRE (recovery.buttons.size() == 8);
    CHECK (recovery.buttons[0].y == recovery.buttons[3].y);
    CHECK (recovery.buttons[4].y > recovery.buttons[3].y);
    CHECK (recovery.buttons[4].y == recovery.buttons[7].y);
    CHECK (recovery.canvas.bottom() < recovery.buttons.front().y);
    for (const auto& button : recovery.buttons)
    {
        CHECK_FALSE (button.empty());
        CHECK (button.x >= 12);
        CHECK (button.right() <= 760);
        CHECK (button.bottom() <= 428);
    }

    CHECK_FALSE (makeLayout (180, 120, 8).ok());

    // The editor's FULL control set - nine buttons plus the recovery button -
    // has to lay out at the release-minimum panel size. Exceeding the cap does
    // not degrade gracefully: makeLayout goes invalid and the component
    // collapses every child to zero size, so an editor that grew one control
    // too many would simply vanish. That is not hypothetical; it is what
    // happened when the playback transport was first added.
    const auto fullControls = makeLayout (772, 440, 10);
    REQUIRE (fullControls.ok());
    REQUIRE (fullControls.buttons.size() == 10);
    CHECK (fullControls.canvas.height >= 96);
    for (const auto& button : fullControls.buttons)
    {
        CHECK_FALSE (button.empty());
        CHECK (button.x >= 12);
        CHECK (button.right() <= 760);
        CHECK (button.bottom() <= 428);
    }

    // One past the cap is refused rather than silently mis-laid.
    CHECK_FALSE (makeLayout (772, 440, 11).ok());
}

TEST_CASE ("Vocal editor pointer reducer preserves groups and plans drag geometry",
           "[model][vocal-pitch][editor-pointer]")
{
    using namespace vocal_editor_pointer;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.curve = { { start, midi, 0.9f }, { end, midi, 0.9f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.40, 0.80, 64.0f)
    };
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0
    };
    const auto frame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, {}, 1.0, viewport, { 1, 2 }), 1);
    REQUIRE (frame.ok());
    const auto& first = frame.snapshot.layout.notes[0];
    const auto& second = frame.snapshot.layout.notes[1];
    Gesture gesture;
    const double firstX = first.bounds.x + first.bounds.width * 0.5;
    const double firstY = first.bounds.y + first.bounds.height * 0.5;
    auto began = gesture.begin (frame, firstX, firstY);
    REQUIRE (began.ok());
    CHECK (began.active);
    CHECK_FALSE (began.lasso);
    CHECK (began.selectedNoteIds == std::vector<int> { 1, 2 });
    auto dragged = gesture.update (
        frame, firstX + 4.0, firstY - 40.0, 1.0, 0.05);
    REQUIRE (dragged.ok());
    REQUIRE (dragged.absoluteIntent.valid());
    CHECK (dragged.absoluteIntent.kind
           == vocal_editor_interaction::IntentKind::transposeSelection);
    CHECK (dragged.absoluteIntent.deltaSemitones == Approx (2.0));
    CHECK (dragged.absoluteIntent.noteIds == std::vector<int> { 1, 2 });
    CHECK (dragged.overlay.ghostNotes.size() == 2);
    const auto finishedDrag = gesture.finish (
        frame, firstX + 4.0, firstY - 40.0);
    CHECK (finishedDrag.intent.valid());
    CHECK_FALSE (finishedDrag.selectionChanged);
    CHECK_FALSE (gesture.active());
    const auto pointerRequest =
        vocal_editor_workflow::requestForPointerFinish (frame, finishedDrag);
    REQUIRE (pointerRequest.enabled());
    CHECK (pointerRequest.kind
           == vocal_editor_keyboard::RequestKind::editIntent);
    CHECK (pointerRequest.noteIds == std::vector<int> { 1, 2 });
    CHECK (pointerRequest.intent.kind
           == vocal_editor_interaction::IntentKind::transposeSelection);
    CHECK (pointerRequest.label == "Drag selected vocal notes in pitch");
    CHECK (pointerRequest.shortcut == "Pointer");
    VocalAnalysisCoordinator coordinator;
    VocalEditorSession idleSession (coordinator);
    vocal_editor_workflow::Options workflowOptions;
    const auto rejectedByIdleProject = vocal_editor_workflow::dispatch (
        frame, pointerRequest, idleSession, workflowOptions, nullptr);
    REQUIRE (rejectedByIdleProject.ok());
    CHECK_FALSE (rejectedByIdleProject.accepted);
    CHECK (rejectedByIdleProject.frameNeedsRefresh);
    vocal_editor_interaction::ContinuousDrag rejectedFinishDrag;
    const auto rejectedFinish = vocal_editor_workflow::dispatchPointerFinish (
        frame, finishedDrag, rejectedFinishDrag,
        idleSession, workflowOptions, nullptr);
    REQUIRE (rejectedFinish.ok());
    CHECK_FALSE (rejectedFinish.accepted);
    CHECK (rejectedFinish.frameNeedsRefresh);
    CHECK_FALSE (rejectedFinishDrag.active());
    dsp::vocal::NoteRenderEdit replayEdit;
    replayEdit.noteId = 1;
    replayEdit.useTarget = true;
    replayEdit.targetMidi = 61.0f;
    const auto replayFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, { replayEdit }, 1.0, viewport, { 1, 2 }), 1);
    REQUIRE (replayFrame.ok());
    REQUIRE (replayFrame.revision != frame.revision);
    vocal_editor_interaction::ContinuousDrag replayDrag;
    CHECK_FALSE (vocal_editor_workflow::dispatchPointerUpdate (
        replayFrame, dragged, replayDrag,
        idleSession, workflowOptions, nullptr).ok());
    CHECK_FALSE (replayDrag.active());
    const auto replayedFinishRequest =
        vocal_editor_workflow::requestForPointerFinish (
            replayFrame, finishedDrag);
    CHECK_FALSE (replayedFinishRequest.enabled());
    CHECK (replayedFinishRequest.error.find ("another frame")
           != std::string::npos);
    auto forgedUpdate = dragged;
    forgedUpdate.absoluteIntent.noteIds = { 99 };
    vocal_editor_interaction::ContinuousDrag forgedDrag;
    CHECK_FALSE (vocal_editor_workflow::dispatchPointerUpdate (
        frame, forgedUpdate, forgedDrag,
        idleSession, workflowOptions, nullptr).ok());
    CHECK_FALSE (forgedDrag.active());

    vocal_editor_interaction::ContinuousDrag cancelledDrag;
    REQUIRE (cancelledDrag.next (finishedDrag.intent).status
             == vocal_editor_interaction::DragUpdateStatus::change);
    cancelledDrag.acknowledge (true);
    vocal_editor_pointer::Finish cancelledFinish;
    cancelledFinish.cancelled = true;
    const auto cancelledResult = vocal_editor_workflow::dispatchPointerFinish (
        frame, cancelledFinish, cancelledDrag,
        idleSession, workflowOptions, nullptr);
    CHECK_FALSE (cancelledResult.ok());
    CHECK_FALSE (cancelledDrag.active());

    const double firstRight = first.bounds.x + first.bounds.width;
    began = gesture.begin (frame, firstRight, firstY);
    REQUIRE (began.ok());
    auto resized = gesture.update (
        frame, firstRight + 50.0, firstY, 1.0, 0.05);
    REQUIRE (resized.ok());
    CHECK (resized.absoluteIntent.kind
           == vocal_editor_interaction::IntentKind::resizeOutputEnd);
    CHECK (resized.absoluteIntent.requestedOutputEndSeconds == Approx (0.45));
    REQUIRE (resized.overlay.ghostNotes.size() == 1);
    CHECK (resized.overlay.ghostNotes.front().bounds.width
           == Approx (first.bounds.width + 50.0));
    vocal_editor_interaction::ContinuousDrag structuralPreviewDrag;
    const auto structuralPreview = vocal_editor_workflow::dispatchPointerUpdate (
        frame, resized, structuralPreviewDrag,
        idleSession, workflowOptions, nullptr);
    REQUIRE (structuralPreview.ok());
    CHECK_FALSE (structuralPreview.accepted);
    CHECK_FALSE (structuralPreview.frameNeedsRefresh);
    CHECK_FALSE (structuralPreviewDrag.active());
    gesture.cancel();

    const double secondLeft = second.bounds.x;
    const double secondY = second.bounds.y + second.bounds.height * 0.5;
    began = gesture.begin (frame, secondLeft, secondY);
    REQUIRE (began.ok());
    const auto boundary = gesture.update (
        frame, secondLeft + 50.0, secondY, 1.0, 0.05);
    REQUIRE (boundary.ok());
    CHECK (boundary.absoluteIntent.kind
           == vocal_editor_interaction::IntentKind::moveSharedBoundary);
    CHECK (boundary.absoluteIntent.requestedSourceSeconds == Approx (0.45));
    REQUIRE (boundary.overlay.verticalGuides.size() == 1);
    gesture.cancel();
}

TEST_CASE ("Vocal editor pointer reducer finishes lassos and cancels invalid state",
           "[model][vocal-pitch][editor-pointer]")
{
    using namespace vocal_editor_pointer;
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.10;
    first.endSeconds = 0.40;
    first.centerMidi = 60.0f;
    first.curve = { { 0.10, 60.0f, 0.9f }, { 0.40, 60.0f, 0.9f } };
    dsp::vocal::Note second;
    second.id = 2;
    second.startSeconds = 0.40;
    second.endSeconds = 0.80;
    second.centerMidi = 64.0f;
    second.curve = { { 0.40, 64.0f, 0.9f }, { 0.80, 64.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { first, second };
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0
    };
    const auto frame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, {}, 1.0, viewport, {}), 0);
    REQUIRE (frame.ok());
    Gesture gesture;
    const auto began = gesture.begin (frame, 900.0, 320.0);
    REQUIRE (began.ok());
    CHECK (began.active);
    CHECK (began.lasso);
    CHECK (gesture.selectingLasso());
    const auto selecting = gesture.update (
        frame, 50.0, 100.0, 1.0, 0.05);
    REQUIRE (selecting.ok());
    REQUIRE (selecting.overlay.lasso.has_value());
    CHECK (selecting.overlay.lasso->x == Approx (50.0));
    CHECK (selecting.overlay.lasso->width == Approx (850.0));
    const auto finished = gesture.finish (frame, 50.0, 100.0);
    CHECK (finished.selectedNoteIds == std::vector<int> { 1, 2 });
    CHECK (finished.focusedNoteId == 2);
    CHECK (finished.selectionChanged);
    CHECK_FALSE (finished.intent.valid());
    CHECK_FALSE (gesture.active());
    const auto selectionRequest =
        vocal_editor_workflow::requestForPointerFinish (frame, finished);
    REQUIRE (selectionRequest.enabled());
    CHECK (selectionRequest.kind
           == vocal_editor_keyboard::RequestKind::setSelection);
    CHECK (selectionRequest.noteIds == std::vector<int> { 1, 2 });
    CHECK (selectionRequest.focusedNoteId == 2);
    CHECK (selectionRequest.label == "Change vocal note selection");
    CHECK (selectionRequest.shortcut == "Pointer");
    VocalAnalysisCoordinator coordinator;
    VocalEditorSession idleSession (coordinator);
    vocal_editor_workflow::Options workflowOptions;
    const auto selected = vocal_editor_workflow::dispatch (
        frame, selectionRequest, idleSession, workflowOptions, nullptr);
    REQUIRE (selected.ok());
    CHECK (selected.accepted);
    CHECK (selected.changed);
    CHECK (selected.selectedNoteIds == std::vector<int> { 1, 2 });
    CHECK (selected.focusedNoteId == 2);
    CHECK (selected.frameNeedsRefresh);
    auto forgedSelection = selectionRequest;
    forgedSelection.noteIds = { 2, 1 };
    CHECK_FALSE (vocal_editor_workflow::dispatch (
        frame, forgedSelection, idleSession, workflowOptions, nullptr).ok());
    forgedSelection.noteIds = { 1, 2 };
    forgedSelection.focusedNoteId = 99;
    CHECK_FALSE (vocal_editor_workflow::dispatch (
        frame, forgedSelection, idleSession, workflowOptions, nullptr).ok());
    forgedSelection.focusedNoteId = 0;
    CHECK_FALSE (vocal_editor_workflow::dispatch (
        frame, forgedSelection, idleSession, workflowOptions, nullptr).ok());

    CHECK_FALSE (gesture.update (
        frame, 50.0, 100.0, 1.0, 0.05).ok());
    auto stale = frame;
    stale.invalid = true;
    CHECK_FALSE (gesture.begin (stale, 100.0, 100.0).ok());
    CHECK_FALSE (gesture.active());
    CHECK_FALSE (gesture.synchronise (stale));

    vocal_editor_controller::Controller controller;
    CHECK_FALSE (controller.restore (
        frame.snapshot.layout, { 2, 1 }, 1));
    CHECK_FALSE (controller.restore (
        frame.snapshot.layout, { 99 }, 99));
    CHECK (controller.restore (
        frame.snapshot.layout, { 1, 2 }, 2));
}

TEST_CASE ("Vocal editor pointer press publishes selection before drag dispatch",
           "[model][vocal-pitch][editor-pointer][editor-workflow]")
{
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.10;
    first.endSeconds = 0.35;
    first.centerMidi = 60.0f;
    first.curve = { { 0.10, 60.0f, 0.9f }, { 0.35, 60.0f, 0.9f } };
    dsp::vocal::Note second;
    second.id = 2;
    second.startSeconds = 0.50;
    second.endSeconds = 0.80;
    second.centerMidi = 64.0f;
    second.curve = { { 0.50, 64.0f, 0.9f }, { 0.80, 64.0f, 0.9f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { first, second };
    const vocal_editor_view::Viewport viewport {
        0.0, 1.0, 48.0f, 72.0f, 1000.0, 480.0
    };
    const auto beforeFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, {}, 1.0, viewport, { 1 }), 1);
    REQUIRE (beforeFrame.ok());
    const auto& secondBlob = beforeFrame.snapshot.layout.notes[1];
    const double x = secondBlob.bounds.x + secondBlob.bounds.width * 0.5;
    const double y = secondBlob.bounds.y + secondBlob.bounds.height * 0.5;
    vocal_editor_pointer::Gesture gesture;
    const auto began = gesture.begin (beforeFrame, x, y);
    REQUIRE (began.ok());
    REQUIRE (began.active);
    CHECK (began.selectedNoteIds == std::vector<int> { 2 });
    CHECK (began.focusedNoteId == 2);

    const auto beginRequest =
        vocal_editor_workflow::requestForPointerBegin (beforeFrame, began);
    REQUIRE (beginRequest.enabled());
    CHECK (beginRequest.kind
           == vocal_editor_keyboard::RequestKind::setSelection);
    CHECK (beginRequest.noteIds == std::vector<int> { 2 });
    CHECK (beginRequest.focusedNoteId == 2);
    CHECK (beginRequest.label == "Begin vocal pointer gesture");
    VocalAnalysisCoordinator coordinator;
    VocalEditorSession idleSession (coordinator);
    vocal_editor_workflow::Options options;
    const auto selected = vocal_editor_workflow::dispatchPointerBegin (
        beforeFrame, began, idleSession, options);
    REQUIRE (selected.ok());
    CHECK (selected.accepted);
    CHECK (selected.changed);
    CHECK (selected.selectedNoteIds == std::vector<int> { 2 });
    CHECK (selected.focusedNoteId == 2);
    CHECK (selected.frameNeedsRefresh);

    const auto afterFrame = vocal_editor_frame::makeFrame (
        vocal_editor_snapshot::makeSnapshot (
            analysis, {}, 1.0, viewport, selected.selectedNoteIds),
        selected.focusedNoteId);
    REQUIRE (afterFrame.ok());
    const auto dragged = gesture.update (
        afterFrame, x + 2.0, y - 20.0, 0.5, 0.05);
    REQUIRE (dragged.ok());
    REQUIRE (dragged.absoluteIntent.valid());
    CHECK (dragged.absoluteIntent.noteIds == std::vector<int> { 2 });
    vocal_editor_interaction::ContinuousDrag staleFrameDrag;
    CHECK_FALSE (vocal_editor_workflow::dispatchPointerUpdate (
        beforeFrame, dragged, staleFrameDrag,
        idleSession, options, nullptr).ok());
    CHECK_FALSE (staleFrameDrag.active());
    vocal_editor_interaction::ContinuousDrag reboundDrag;
    const auto rebound = vocal_editor_workflow::dispatchPointerUpdate (
        afterFrame, dragged, reboundDrag, idleSession, options, nullptr);
    REQUIRE (rebound.ok());
    CHECK_FALSE (rebound.accepted);
    CHECK (rebound.frameNeedsRefresh);
    CHECK_FALSE (reboundDrag.active());

    auto forgedBegin = began;
    forgedBegin.selectedNoteIds = { 2, 1 };
    CHECK_FALSE (vocal_editor_workflow::dispatchPointerBegin (
        beforeFrame, forgedBegin, idleSession, options).ok());
    auto inactiveBegin = began;
    inactiveBegin.active = false;
    inactiveBegin.selectedNoteIds = { 1 };
    inactiveBegin.focusedNoteId = 1;
    CHECK_FALSE (vocal_editor_workflow::requestForPointerBegin (
        beforeFrame, inactiveBegin).enabled());
    gesture.cancel();

    vocal_editor_pointer::Gesture toggleGesture;
    const auto toggled = toggleGesture.begin (
        afterFrame, x, y, vocal_editor_view::SelectionMode::toggle);
    REQUIRE (toggled.ok());
    CHECK_FALSE (toggled.active);
    CHECK (toggled.selectedNoteIds.empty());
    CHECK (toggled.focusedNoteId == 0);
    const auto deselected = vocal_editor_workflow::dispatchPointerBegin (
        afterFrame, toggled, idleSession, options);
    REQUIRE (deselected.ok());
    CHECK (deselected.accepted);
    CHECK (deselected.changed);
    CHECK (deselected.selectedNoteIds.empty());
    CHECK (deselected.focusedNoteId == 0);
    CHECK (deselected.frameNeedsRefresh);
}

TEST_CASE ("Vocal editor commands apply planned intents through atomic model operations",
           "[model][vocal-pitch][editor-commands]")
{
    using namespace vocal_editor_commands;
    using namespace vocal_editor_interaction;

    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.confidence = 0.95f;
        note.curve = { { start, midi, 0.95f }, { end, midi, 0.95f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = {
        makeNote (1, 0.10, 0.40, 60.0f),
        makeNote (2, 0.40, 0.80, 64.0f)
    };
    const juce::String fingerprint = "editor-command-fingerprint";
    const Options options { 1.5, vocal_project::PitchSnapMode::none, 0, 0 };

    juce::ValueTree pitchClip (ids::Clip);
    juce::UndoManager pitchUndo;
    pitchUndo.beginNewTransaction ("Move vocal selection pitch");
    Intent pitch;
    pitch.kind = IntentKind::transposeSelection;
    pitch.anchorNoteId = 1;
    pitch.noteIds = { 1, 2 };
    pitch.deltaSemitones = 1.0;
    const auto pitched = applyIntent (
        pitchClip, fingerprint, analysis, pitch, options, &pitchUndo);
    REQUIRE (pitched.accepted);
    CHECK (pitched.changed);
    CHECK (pitched.changedNotes == 2);
    auto pitchEdits = vocal_project::clipEdits (pitchClip, fingerprint);
    REQUIRE (pitchEdits.ok());
    REQUIRE (pitchEdits.edits.size() == 2);
    CHECK (pitchEdits.edits[0].targetMidi == Approx (61.0f));
    CHECK (pitchEdits.edits[1].targetMidi == Approx (65.0f));
    REQUIRE (pitchUndo.undo());
    CHECK_FALSE (pitchClip.getChildWithName (ids::VocalPitchEdits).isValid());
    REQUIRE (pitchUndo.redo());
    CHECK (vocal_project::clipEdits (pitchClip, fingerprint).edits.size() == 2);

    juce::ValueTree timingClip (ids::Clip);
    juce::UndoManager timingUndo;
    timingUndo.beginNewTransaction ("Move vocal selection time");
    Intent timing;
    timing.kind = IntentKind::moveSelection;
    timing.anchorNoteId = 1;
    timing.noteIds = { 1, 2 };
    timing.deltaSeconds = 0.10;
    const auto moved = applyIntent (
        timingClip, fingerprint, analysis, timing, options, &timingUndo);
    REQUIRE (moved.accepted);
    CHECK (moved.changedNotes == 2);
    const auto timingEdits = vocal_project::clipEdits (timingClip, fingerprint);
    REQUIRE (timingEdits.edits.size() == 2);
    CHECK (timingEdits.edits[0].timingOffsetSeconds == Approx (0.10));
    CHECK (timingEdits.edits[1].timingOffsetSeconds == Approx (0.10));
    REQUIRE (timingUndo.undo());
    CHECK_FALSE (timingClip.getChildWithName (ids::VocalPitchEdits).isValid());

    juce::ValueTree resizeClip (ids::Clip);
    Intent resize;
    resize.kind = IntentKind::resizeOutputEnd;
    resize.anchorNoteId = 1;
    resize.noteIds = { 1 };
    resize.requestedOutputEndSeconds = 0.325;
    const auto resized = applyIntent (
        resizeClip, fingerprint, analysis, resize, options, nullptr);
    REQUIRE (resized.accepted);
    CHECK (resized.changed);
    const auto resizedEdits = vocal_project::clipEdits (resizeClip, fingerprint);
    REQUIRE (resizedEdits.edits.size() == 1);
    CHECK (resizedEdits.edits[0].timingScale == Approx (0.75f));

    juce::ValueTree splitClip (ids::Clip);
    juce::UndoManager structuralUndo;
    structuralUndo.beginNewTransaction ("Split vocal note");
    Intent split;
    split.kind = IntentKind::splitNote;
    split.anchorNoteId = 1;
    split.noteIds = { 1 };
    split.requestedSourceSeconds = 0.25;
    const auto splitResult = applyIntent (
        splitClip, fingerprint, analysis, split, options, &structuralUndo);
    REQUIRE (splitResult.accepted);
    CHECK (splitResult.createdNoteId == 3);
    CHECK (vocal_project::structuredNotes (splitClip, fingerprint, analysis)
               .notes.size() == 3);
    Intent joinIntent;
    joinIntent.kind = IntentKind::joinNotes;
    joinIntent.anchorNoteId = 1;
    joinIntent.noteIds = { 1, 3 };
    structuralUndo.beginNewTransaction ("Join vocal notes");
    const auto joinResult = applyIntent (
        splitClip, fingerprint, analysis, joinIntent, options, &structuralUndo);
    REQUIRE (joinResult.accepted);
    CHECK (joinResult.changedNotes == 2);
    CHECK (vocal_project::structuredNotes (splitClip, fingerprint, analysis)
               .notes.size() == 2);
    REQUIRE (structuralUndo.undo());
    CHECK (vocal_project::structuredNotes (splitClip, fingerprint, analysis)
               .notes.size() == 3);
    REQUIRE (structuralUndo.redo());
    CHECK (vocal_project::structuredNotes (splitClip, fingerprint, analysis)
               .notes.size() == 2);

    juce::ValueTree boundaryClip (ids::Clip);
    Intent boundary;
    boundary.kind = IntentKind::moveSharedBoundary;
    boundary.anchorNoteId = 1;
    boundary.noteIds = { 1, 2 };
    boundary.requestedSourceSeconds = 0.35;
    const auto boundaryResult = applyIntent (
        boundaryClip, fingerprint, analysis, boundary, options, nullptr);
    REQUIRE (boundaryResult.accepted);
    CHECK (boundaryResult.changedNotes == 2);
    const auto boundaryNotes = vocal_project::structuredNotes (
        boundaryClip, fingerprint, analysis);
    REQUIRE (boundaryNotes.ok());
    REQUIRE (boundaryNotes.notes.size() == 2);
    CHECK (boundaryNotes.notes[0].endSeconds == Approx (0.35));
    CHECK (boundaryNotes.notes[1].startSeconds == Approx (0.35));
}

TEST_CASE ("Vocal editor commands preserve state on no-op and rejected intents",
           "[model][vocal-pitch][editor-commands]")
{
    using namespace vocal_editor_commands;
    using namespace vocal_editor_interaction;

    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.50;
    note.centerMidi = 60.0f;
    note.confidence = 0.95f;
    note.curve = { { 0.10, 60.0f, 0.95f }, { 0.50, 60.0f, 0.95f } };
    dsp::vocal::Analysis analysis;
    analysis.notes = { note };
    const juce::String fingerprint = "editor-command-fingerprint";
    const Options options { 1.0, vocal_project::PitchSnapMode::none, 0, 0 };
    juce::ValueTree clip (ids::Clip);

    Intent neutral;
    neutral.kind = IntentKind::transposeSelection;
    neutral.anchorNoteId = 1;
    neutral.noteIds = { 1 };
    const auto beforeNeutral = clip.toXmlString();
    const auto noOp = applyIntent (
        clip, fingerprint, analysis, neutral, options, nullptr);
    CHECK (noOp.accepted);
    CHECK_FALSE (noOp.changed);
    CHECK (clip.toXmlString() == beforeNeutral);

    Intent malformed = neutral;
    malformed.noteIds = { 1, 1 };
    const auto beforeMalformed = clip.toXmlString();
    CHECK_FALSE (applyIntent (
        clip, fingerprint, analysis, malformed, options, nullptr).accepted);
    CHECK (clip.toXmlString() == beforeMalformed);

    vocal_project::NoteEdit staleEdit;
    staleEdit.noteId = 1;
    staleEdit.useTarget = true;
    staleEdit.targetMidi = 62.0f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, "old-fingerprint", staleEdit, nullptr));
    const auto beforeStale = clip.toXmlString();
    const auto stale = applyIntent (
        clip, fingerprint, analysis, neutral, options, nullptr);
    CHECK_FALSE (stale.accepted);
    CHECK_FALSE (stale.changed);
    CHECK (clip.toXmlString() == beforeStale);

    Intent collision;
    collision.kind = IntentKind::moveSelection;
    collision.anchorNoteId = 1;
    collision.noteIds = { 1 };
    collision.deltaSeconds = -0.50;
    juce::ValueTree collisionClip (ids::Clip);
    const auto beforeCollision = collisionClip.toXmlString();
    const auto rejected = applyIntent (
        collisionClip, fingerprint, analysis, collision, options, nullptr);
    CHECK_FALSE (rejected.accepted);
    CHECK (rejected.renderPlanRejected);
    CHECK (collisionClip.toXmlString() == beforeCollision);
}

TEST_CASE ("Vocal editor inspector actions are atomic, resettable and bypassable",
           "[model][vocal-pitch][editor-commands]")
{
    using namespace vocal_editor_commands;
    const auto makeNote = [] (int id, double start, double end, float midi)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = midi;
        note.curve = { { start, midi, 0.9f }, { end, midi, 0.9f } };
        return note;
    };
    dsp::vocal::Analysis analysis;
    analysis.notes = { makeNote (1, 0.10, 0.40, 60.0f),
                       makeNote (2, 0.50, 0.80, 64.0f) };
    const juce::String fingerprint = "editor-inspector-actions";
    juce::ValueTree clip (ids::Clip);
    vocal_project::NoteControlPatch patch;
    patch.drift = 0.4f;
    patch.modulation = 0.6f;
    patch.gainDb = 2.0f;

    juce::UndoManager controlUndo;
    controlUndo.beginNewTransaction ("Adjust vocal selection");
    const auto controlled = applyControlPatch (
        clip, fingerprint, analysis, { 2, 1, 2 }, patch, &controlUndo);
    REQUIRE (controlled.accepted);
    CHECK (controlled.changed);
    CHECK (controlled.changedNotes == 2);
    auto state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 2);
    CHECK (state.edits[0].drift == Approx (0.4f));
    CHECK (state.edits[1].modulation == Approx (0.6f));
    REQUIRE (controlUndo.undo());
    CHECK_FALSE (clip.getChildWithName (ids::VocalPitchEdits).isValid());

    const auto beforeNeutral = clip.toXmlString();
    const auto neutral = applyControlPatch (
        clip, fingerprint, analysis, { 1, 2 }, {}, nullptr);
    CHECK (neutral.accepted);
    CHECK_FALSE (neutral.changed);
    CHECK (clip.toXmlString() == beforeNeutral);
    CHECK_FALSE (applyControlPatch (
        clip, fingerprint, analysis, { 1, 99 }, patch, nullptr).accepted);
    CHECK (clip.toXmlString() == beforeNeutral);

    REQUIRE (applyControlPatch (
        clip, fingerprint, analysis, { 1, 2 }, patch, nullptr).accepted);
    juce::UndoManager resetUndo;
    resetUndo.beginNewTransaction ("Reset selected vocal note");
    const auto reset = resetSelection (
        clip, fingerprint, analysis, { 1 }, &resetUndo);
    REQUIRE (reset.accepted);
    CHECK (reset.changedNotes == 1);
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 1);
    CHECK (state.edits.front().noteId == 2);
    REQUIRE (resetUndo.undo());
    CHECK (vocal_project::clipEdits (clip, fingerprint).edits.size() == 2);

    juce::UndoManager bypassUndo;
    bypassUndo.beginNewTransaction ("Bypass vocal corrections");
    const auto bypassed = setBypassed (
        clip, fingerprint, analysis, true, &bypassUndo);
    REQUIRE (bypassed.accepted);
    CHECK (bypassed.changed);
    CHECK (bypassed.bypassed);
    CHECK (vocal_project::resolveClipRenderState (
        clip, fingerprint, analysis).bypassed);
    const auto repeated = setBypassed (
        clip, fingerprint, analysis, true, &bypassUndo);
    CHECK (repeated.accepted);
    CHECK_FALSE (repeated.changed);
    CHECK (repeated.bypassed);
    REQUIRE (bypassUndo.undo());
    CHECK_FALSE (vocal_project::resolveClipRenderState (
        clip, fingerprint, analysis).bypassed);

    juce::ValueTree emptyClip (ids::Clip);
    const auto emptyBypass = setBypassed (
        emptyClip, fingerprint, analysis, true, nullptr);
    CHECK (emptyBypass.accepted);
    CHECK_FALSE (emptyBypass.changed);
    CHECK_FALSE (emptyBypass.bypassed);

    juce::ValueTree staleClip (ids::Clip);
    vocal_project::NoteEdit staleEdit;
    staleEdit.noteId = 1;
    REQUIRE (vocal_project::setClipNoteEdit (
        staleClip, "old-fingerprint", staleEdit, nullptr));
    const auto beforeStale = staleClip.toXmlString();
    CHECK_FALSE (applyControlPatch (
        staleClip, fingerprint, analysis, { 1 }, patch, nullptr).accepted);
    CHECK_FALSE (resetSelection (
        staleClip, fingerprint, analysis, { 1 }, nullptr).accepted);
    CHECK_FALSE (setBypassed (
        staleClip, fingerprint, analysis, true, nullptr).accepted);
    CHECK (staleClip.toXmlString() == beforeStale);
}

TEST_CASE ("Vocal analysis coordinator caches, supersedes and invalidates safely",
           "[model][vocal-pitch][background]")
{
    auto makeVoice = [] (double hz, int samples)
    {
        auto audio = std::make_shared<std::vector<float>> ((size_t) samples);
        for (int sample = 0; sample < samples; ++sample)
            (*audio)[(size_t) sample] = 0.2f * (float) std::sin (
                2.0 * juce::MathConstants<double>::pi * hz * sample / 48000.0);
        return std::shared_ptr<const std::vector<float>> (audio);
    };
    dsp::vocal::Options options;
    options.frameSize = 1024;
    options.hopSize = 256;
    options.minHz = 100.0f;
    options.maxHz = 500.0f;
    options.clarityThreshold = 0.6f;

    VocalAnalysisCoordinator coordinator (2);
    const auto a = coordinator.request ({ "fingerprint-a", makeVoice (220.0, 14400),
                                           48000.0, options });
    REQUIRE (coordinator.waitUntilFinished (a, 5000));
    auto result = coordinator.snapshot();
    REQUIRE (result.ticket.generation == a.generation);
    REQUIRE (result.state == VocalAnalysisCoordinator::State::complete);
    REQUIRE (result.analysis != nullptr);
    CHECK_FALSE (result.fromCache);
    CHECK (result.progress == Approx (1.0f));
    REQUIRE_FALSE (result.analysis->notes.empty());
    CHECK (result.analysis->notes.front().centerMidi == Approx (57.0).margin (0.12));
    CHECK (coordinator.cachedEntryCount() == 1);

    const auto cached = coordinator.request ({ "fingerprint-a", makeVoice (330.0, 14400),
                                                48000.0, options });
    REQUIRE (coordinator.waitUntilFinished (cached, 10));
    result = coordinator.snapshot();
    CHECK (result.fromCache);
    CHECK (result.analysis->notes.front().centerMidi == Approx (57.0).margin (0.12));

    auto preciseA = options;
    preciseA.clarityThreshold = 0.6000001f;
    const auto preciseFirst = coordinator.request ({
        "precision-sensitive-options", makeVoice (220.0, 14400),
        48000.0, preciseA
    });
    REQUIRE (coordinator.waitUntilFinished (preciseFirst, 5000));
    CHECK_FALSE (coordinator.snapshot().fromCache);
    auto preciseB = preciseA;
    preciseB.clarityThreshold = 0.6000002f;
    const auto preciseSecond = coordinator.request ({
        "precision-sensitive-options", makeVoice (220.0, 14400),
        48000.0, preciseB
    });
    REQUIRE (coordinator.waitUntilFinished (preciseSecond, 5000));
    CHECK_FALSE (coordinator.snapshot().fromCache);
    const auto preciseRepeat = coordinator.request ({
        "precision-sensitive-options", makeVoice (330.0, 14400),
        48000.0, preciseB
    });
    REQUIRE (coordinator.waitUntilFinished (preciseRepeat, 10));
    CHECK (coordinator.snapshot().fromCache);

    const auto rateFirst = coordinator.request ({
        "sample-rate-sensitive-options", makeVoice (220.0, 14400),
        48000.0, options
    });
    REQUIRE (coordinator.waitUntilFinished (rateFirst, 5000));
    CHECK_FALSE (coordinator.snapshot().fromCache);
    const auto rateSecond = coordinator.request ({
        "sample-rate-sensitive-options", makeVoice (220.0, 14400),
        44100.0, options
    });
    REQUIRE (coordinator.waitUntilFinished (rateSecond, 5000));
    CHECK_FALSE (coordinator.snapshot().fromCache);
    REQUIRE (coordinator.snapshot().analysis != nullptr);
    CHECK (coordinator.snapshot().analysis->sampleRate
           == Approx (44100.0));
    const auto rateRepeat = coordinator.request ({
        "sample-rate-sensitive-options", makeVoice (330.0, 14400),
        44100.0, options
    });
    REQUIRE (coordinator.waitUntilFinished (rateRepeat, 10));
    CHECK (coordinator.snapshot().fromCache);

    // The queued/running A request cannot replace a newer B request.
    auto slowOptions = options;
    slowOptions.hopSize = 64;
    const auto superseded = coordinator.request ({ "old-source", makeVoice (196.0, 96000),
                                                    48000.0, slowOptions });
    const auto newest = coordinator.request ({ "new-source", makeVoice (246.94165, 14400),
                                                48000.0, options });
    REQUIRE (coordinator.waitUntilFinished (newest, 5000));
    result = coordinator.snapshot();
    CHECK_FALSE (coordinator.isCurrent (superseded));
    CHECK (coordinator.isCurrent (newest));
    CHECK (result.ticket.fingerprint == "new-source");
    REQUIRE (result.state == VocalAnalysisCoordinator::State::complete);
    CHECK (result.analysis->notes.front().centerMidi == Approx (59.0).margin (0.12));

    coordinator.invalidate ("new-source");
    const auto recalculated = coordinator.request ({ "new-source", makeVoice (246.94165, 14400),
                                                      48000.0, options });
    REQUIRE (coordinator.waitUntilFinished (recalculated, 5000));
    CHECK_FALSE (coordinator.snapshot().fromCache);
    CHECK (coordinator.cachedEntryCount() <= 2);
}

TEST_CASE ("Vocal analysis coordinator cancellation and errors are observable",
           "[model][vocal-pitch][background]")
{
    VocalAnalysisCoordinator coordinator;
    auto audio = std::make_shared<std::vector<float>> (96000, 0.0f);
    for (int sample = 0; sample < (int) audio->size(); ++sample)
        (*audio)[(size_t) sample] = 0.2f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0 * sample / 48000.0);
    dsp::vocal::Options options;
    options.hopSize = 64;
    const auto ticket = coordinator.request ({ "cancel-me", audio, 48000.0, options });
    coordinator.cancel (ticket);
    REQUIRE (coordinator.waitUntilFinished (ticket, 100));
    auto status = coordinator.snapshot();
    CHECK (status.state == VocalAnalysisCoordinator::State::cancelled);
    CHECK (status.analysis == nullptr);
    CHECK (status.error.isNotEmpty());
    CHECK_FALSE (coordinator.isCurrent (ticket));

    const auto invalid = coordinator.request ({ "bad-request", {}, 48000.0, {} });
    status = coordinator.snapshot();
    CHECK (status.ticket.generation == invalid.generation);
    CHECK (status.state == VocalAnalysisCoordinator::State::failed);
    CHECK (status.error.isNotEmpty());
    CHECK (status.analysis == nullptr);

    auto invalidOptions = dsp::vocal::Options {};
    invalidOptions.minHz = std::numeric_limits<float>::quiet_NaN();
    const auto badOptions = coordinator.request ({
        "bad-options", audio, 48000.0, invalidOptions
    });
    status = coordinator.snapshot();
    CHECK (status.ticket.generation == badOptions.generation);
    CHECK (status.state == VocalAnalysisCoordinator::State::failed);
    CHECK (status.analysis == nullptr);

    auto nonFiniteAudio = std::make_shared<std::vector<float>> (
        4096, 0.0f);
    (*nonFiniteAudio)[2048] = std::numeric_limits<float>::infinity();
    const auto badSamples = coordinator.request ({
        "bad-samples", nonFiniteAudio, 48000.0, {}
    });
    REQUIRE (coordinator.waitUntilFinished (badSamples, 5000));
    status = coordinator.snapshot();
    CHECK (status.ticket.generation == badSamples.generation);
    CHECK (status.state == VocalAnalysisCoordinator::State::failed);
    CHECK (status.analysis == nullptr);
    CHECK (status.error.isNotEmpty());
}

TEST_CASE ("Vocal editor session hands background analysis into project and render state",
           "[model][vocal-pitch][background]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-session.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (track, sourceId, 0.0, 0.5, "Session vocal");
    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> audio (2, 24000);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
    {
        const float value = 0.18f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0 * sample / sampleRate);
        audio.setSample (0, sample, value);
        audio.setSample (1, sample, value * 0.8f);
    }

    VocalAnalysisCoordinator coordinator (2);
    VocalEditorSession session (coordinator);
    auto status = session.begin (source, clip, audio, sampleRate);
    REQUIRE (status.ticket.isValid());
    REQUIRE ((status.state == VocalEditorSession::State::analysing
              || status.state == VocalEditorSession::State::ready));
    if (status.state != VocalEditorSession::State::ready)
    {
        REQUIRE (coordinator.waitUntilFinished (status.ticket, 5000));
        status = session.poll();
    }
    REQUIRE (status.state == VocalEditorSession::State::ready);
    REQUIRE (status.analysis != nullptr);
    REQUIRE_FALSE (status.analysis->notes.empty());
    CHECK (status.progress == Approx (1.0f));
    CHECK_FALSE (status.fromProjectCache);
    const auto cachedTree = source.getChildWithName (ids::VocalAnalysis);
    REQUIRE (cachedTree.isValid());
    CHECK (cachedTree.getProperty (ids::analysisFingerprint).toString()
           == status.fingerprint);
    const auto window = session.resolveWindow (0.0, 0.5);
    REQUIRE (window.ok());
    REQUIRE_FALSE (window.analysis.notes.empty());

    vocal_project::NoteEdit edit;
    edit.noteId = status.analysis->notes.front().id;
    edit.useTarget = true;
    edit.targetMidi = status.analysis->notes.front().centerMidi + 2.0f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, status.fingerprint, edit, nullptr));
    const vocal_editor_view::Viewport editorViewport {
        0.0, 0.5, 48.0f, 84.0f, 800.0, 360.0
    };
    const auto editorLayout = session.editorLayout (0.0, 0.5, editorViewport);
    REQUIRE (editorLayout.ok());
    REQUIRE_FALSE (editorLayout.notes.empty());
    CHECK (editorLayout.notes.front().noteId == edit.noteId);
    CHECK (editorLayout.notes.front().pitchEdited);
    const auto inspector = session.editorInspector (0.0, 0.5, { edit.noteId });
    REQUIRE (inspector.ok());
    CHECK (inspector.noteIds == std::vector<int> { edit.noteId });
    CHECK (inspector.effectiveTargetMidi.value == Approx (edit.targetMidi));
    const auto editorSnapshot = session.editorSnapshot (
        0.0, 0.5, editorViewport, { edit.noteId });
    REQUIRE (editorSnapshot.ok());
    CHECK (editorSnapshot.layout.notes.size() == editorLayout.notes.size());
    CHECK_FALSE (editorSnapshot.grid.timeTicks.empty());
    CHECK (editorSnapshot.inspector.noteIds
           == std::vector<int> { edit.noteId });
    CHECK (editorSnapshot.visibleSelectedNoteIds
           == std::vector<int> { edit.noteId });
    CHECK (editorSnapshot.hiddenSelectedNotes == 0);
    const auto editorFrame = session.editorFrame (
        0.0, 0.5, editorViewport, { edit.noteId }, edit.noteId);
    REQUIRE (editorFrame.ok());
    CHECK (editorFrame.focusedNoteId == edit.noteId);
    CHECK (editorFrame.scene.notes.size() == editorSnapshot.layout.notes.size());
    CHECK (editorFrame.actions.pitchNudge.enabled);
    vocal_editor_workflow::Options workflowOptions;
    workflowOptions.commands = {
        0.5, vocal_project::PitchSnapMode::none, 0, 0
    };
    workflowOptions.viewport = {
        0.0, 0.5, 0.0f, 127.0f, 0.05, 6.0f
    };
    vocal_editor_runtime::Runtime editorRuntime (
        0.0, 0.5, editorViewport, { edit.noteId }, edit.noteId,
        workflowOptions);
    const auto& editorState = editorRuntime.state();
    static_assert (std::is_same_v<
        decltype (editorRuntime.state()),
        const vocal_editor_state::State&>);
    static_assert (std::is_same_v<
        decltype (editorRuntime.options()),
        const vocal_editor_workflow::Options&>);
    const auto& lockedWorkflowOptions = editorRuntime.options();
    CHECK (lockedWorkflowOptions.commands.clipDurationSeconds
           == Approx (workflowOptions.commands.clipDurationSeconds));
    CHECK (lockedWorkflowOptions.commands.pitchSnap
           == workflowOptions.commands.pitchSnap);
    CHECK (lockedWorkflowOptions.viewport.valid());
    CHECK (lockedWorkflowOptions.fitTimePaddingSeconds
           == Approx (workflowOptions.fitTimePaddingSeconds));
    CHECK (lockedWorkflowOptions.fitPitchPaddingSemitones
           == Approx (workflowOptions.fitPitchPaddingSemitones));
    auto invalidRuntimeOptions = workflowOptions;
    invalidRuntimeOptions.fitTimePaddingSeconds = -1.0;
    vocal_editor_runtime::Runtime invalidEditorRuntime (
        0.0, 0.5, editorViewport, { edit.noteId }, edit.noteId,
        invalidRuntimeOptions);
    const auto beforeInvalidRuntimeXml = clip.toXmlString();
    const auto invalidRuntimeInitialization =
        invalidEditorRuntime.initialize (session);
    CHECK_FALSE (invalidRuntimeInitialization.ok());
    CHECK_FALSE (invalidRuntimeInitialization.error.empty());
    CHECK (invalidEditorRuntime.state().frame().revision == 0);
    CHECK (clip.toXmlString() == beforeInvalidRuntimeXml);
    auto outsideRuntimeViewport = editorViewport;
    outsideRuntimeViewport.startSeconds = 10.0;
    outsideRuntimeViewport.endSeconds = 11.0;
    outsideRuntimeViewport.lowestMidi = -12.0f;
    outsideRuntimeViewport.highestMidi = 140.0f;
    vocal_editor_runtime::Runtime normalizedEditorRuntime (
        0.0, 0.5, outsideRuntimeViewport, {}, 0, workflowOptions);
    const auto normalizedRuntimeInitialization =
        normalizedEditorRuntime.initialize (session);
    REQUIRE (normalizedRuntimeInitialization.ok());
    REQUIRE (normalizedRuntimeInitialization.accepted);
    const auto& normalizedRuntimeViewport =
        normalizedEditorRuntime.state().viewport();
    CHECK (normalizedRuntimeViewport.startSeconds == Approx (0.0));
    CHECK (normalizedRuntimeViewport.endSeconds == Approx (0.5));
    CHECK (normalizedRuntimeViewport.lowestMidi == Approx (0.0f));
    CHECK (normalizedRuntimeViewport.highestMidi == Approx (127.0f));
    CHECK (normalizedRuntimeViewport.widthPixels
           == Approx (outsideRuntimeViewport.widthPixels));
    CHECK (normalizedRuntimeViewport.heightPixels
           == Approx (outsideRuntimeViewport.heightPixels));
    const auto initialEditorState = editorRuntime.initialize (session);
    REQUIRE (initialEditorState.ok());
    REQUIRE (initialEditorState.accepted);
    CHECK (initialEditorState.frame.revision == editorFrame.revision);
    const auto repeatedInitialization = editorRuntime.initialize (session);
    REQUIRE (repeatedInitialization.ok());
    REQUIRE (repeatedInitialization.accepted);
    CHECK_FALSE (repeatedInitialization.stateChanged);
    CHECK (repeatedInitialization.frame.revision == editorFrame.revision);
    auto sameAudioClip = model.addClip (
        track, sourceId, 0.0, 0.5, "Same audio, other vocal clip");
    VocalEditorSession sameAudioSession (coordinator);
    const auto sameAudioStatus = sameAudioSession.begin (
        source, sameAudioClip, audio, sampleRate);
    REQUIRE (sameAudioStatus.state == VocalEditorSession::State::ready);
    REQUIRE (sameAudioStatus.canEdit());
    CHECK (sameAudioSession.identity().sourceId
           == session.identity().sourceId);
    CHECK (sameAudioSession.identity().fingerprint
           == session.identity().fingerprint);
    CHECK (sameAudioSession.identity().clipId
           != session.identity().clipId);
    const auto beforeSameAudioOriginalXml = clip.toXmlString();
    const auto beforeSameAudioOtherXml = sameAudioClip.toXmlString();
    const auto beforeSameAudioUndo = model.undo.getUndoDescription();
    const auto sameAudioWrongClipCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::pitchUp,
        sameAudioSession, &model.undo, 0.5, 0.01);
    CHECK_FALSE (sameAudioWrongClipCommand.ok());
    CHECK (sameAudioWrongClipCommand.request.enabled());
    CHECK_FALSE (sameAudioWrongClipCommand.dispatch.workflow.ok());
    CHECK (clip.toXmlString() == beforeSameAudioOriginalXml);
    CHECK (sameAudioClip.toXmlString() == beforeSameAudioOtherXml);
    CHECK (model.undo.getUndoDescription() == beforeSameAudioUndo);

    model.undo.clearUndoHistory();
    const auto pitchCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::pitchUp,
        session, &model.undo, 0.5, 0.01);
    REQUIRE (pitchCommand.ok());
    REQUIRE (pitchCommand.request.enabled());
    CHECK (pitchCommand.request.frameRevision == editorFrame.revision);
    CHECK (pitchCommand.request.label == "Raise selected notes");
    CHECK (model.undo.getUndoDescription()
           == juce::String (pitchCommand.request.label));
    const auto& workflowResult = pitchCommand.dispatch.workflow;
    REQUIRE (workflowResult.ok());
    REQUIRE (workflowResult.accepted);
    CHECK (workflowResult.changed);
    CHECK (workflowResult.frameNeedsRefresh);
    REQUIRE (pitchCommand.dispatch.transition.ok());
    CHECK (pitchCommand.dispatch.transition.stateChanged);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value == Approx (edit.targetMidi + 0.5f));
    const auto pitchUndo = editorRuntime.undo (model.undo, session);
    REQUIRE (pitchUndo.ok());
    CHECK (pitchUndo.historyChanged);
    CHECK_FALSE (pitchUndo.redo);
    CHECK_FALSE (pitchUndo.refreshDeferred);
    REQUIRE (pitchUndo.transition.ok());
    CHECK (editorState.frame().revision == editorFrame.revision);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value == Approx (edit.targetMidi));
    VocalEditorSession mismatchedHistorySession (coordinator);
    const auto beforeMismatchedRedoXml = clip.toXmlString();
    const auto beforeMismatchedRedoDescription =
        model.undo.getRedoDescription();
    const auto mismatchedRedo = editorRuntime.redo (
        model.undo, mismatchedHistorySession);
    CHECK_FALSE (mismatchedRedo.ok());
    CHECK_FALSE (mismatchedRedo.historyChanged);
    CHECK_FALSE (mismatchedRedo.transition.ok());
    CHECK (model.undo.getRedoDescription()
           == beforeMismatchedRedoDescription);
    CHECK (clip.toXmlString() == beforeMismatchedRedoXml);
    CHECK (editorState.frame().revision == editorFrame.revision);
    const auto pitchRedo = editorRuntime.redo (model.undo, session);
    REQUIRE (pitchRedo.ok());
    CHECK (pitchRedo.historyChanged);
    CHECK (pitchRedo.redo);
    CHECK_FALSE (pitchRedo.refreshDeferred);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value == Approx (edit.targetMidi + 0.5f));
    const auto restoredPitchUndo = editorRuntime.undo (
        model.undo, session);
    REQUIRE (restoredPitchUndo.ok());
    CHECK (editorState.frame().revision == editorFrame.revision);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value == Approx (edit.targetMidi));
    const auto beforeEmptyUndoXml = clip.toXmlString();
    const auto emptyUndo = editorRuntime.undo (model.undo, session);
    CHECK_FALSE (emptyUndo.ok());
    CHECK_FALSE (emptyUndo.historyChanged);
    CHECK_FALSE (emptyUndo.transition.ok());
    CHECK (editorState.frame().revision == editorFrame.revision);
    CHECK (clip.toXmlString() == beforeEmptyUndoXml);

    vocal_editor_keyboard::Request clearCommandSelection;
    clearCommandSelection.kind =
        vocal_editor_keyboard::RequestKind::setSelection;
    clearCommandSelection.frameRevision = editorState.frame().revision;
    clearCommandSelection.label = "Clear selection before command navigation";
    const auto clearCommandDispatch = editorRuntime.dispatch (
        clearCommandSelection, session, nullptr);
    REQUIRE (clearCommandDispatch.ok());
    CHECK (clearCommandDispatch.transition.stateChanged);
    CHECK (editorState.selectedNoteIds().empty());
    const auto beforeNavigationXml = clip.toXmlString();
    const auto navigationFrameRevision = editorState.frame().revision;
    const auto navigationCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::navigateNext,
        session, nullptr);
    REQUIRE (navigationCommand.ok());
    CHECK (navigationCommand.request.frameRevision
           == navigationFrameRevision);
    CHECK (navigationCommand.dispatch.workflow.accepted);
    CHECK (navigationCommand.dispatch.transition.stateChanged);
    CHECK (editorState.selectedNoteIds()
           == std::vector<int> { edit.noteId });
    CHECK (editorState.focusedNoteId() == edit.noteId);
    CHECK (clip.toXmlString() == beforeNavigationXml);
    const auto beforeDisabledFrame = editorState.frame();
    const auto beforeDisabledUndo = model.undo.getUndoDescription();
    const auto disabledCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::joinNotes,
        session, &model.undo);
    CHECK_FALSE (disabledCommand.ok());
    CHECK_FALSE (disabledCommand.request.enabled());
    CHECK_FALSE (disabledCommand.request.disabledReason.empty());
    CHECK_FALSE (disabledCommand.dispatch.workflow.ok());
    CHECK_FALSE (disabledCommand.dispatch.transition.ok());
    CHECK (editorState.frame().revision == beforeDisabledFrame.revision);
    CHECK (clip.toXmlString() == beforeNavigationXml);
    CHECK (model.undo.getUndoDescription() == beforeDisabledUndo);

    const auto normalizedWindowDispatch = editorRuntime.retargetWindow (
        0.0, 0.5, outsideRuntimeViewport, session);
    REQUIRE (normalizedWindowDispatch.ok());
    CHECK (normalizedWindowDispatch.request.viewport.startSeconds
           == Approx (0.0));
    CHECK (normalizedWindowDispatch.request.viewport.endSeconds
           == Approx (0.5));
    CHECK (normalizedWindowDispatch.request.viewport.lowestMidi
           == Approx (0.0f));
    CHECK (normalizedWindowDispatch.request.viewport.highestMidi
           == Approx (127.0f));
    CHECK (normalizedWindowDispatch.transition.stateChanged);
    CHECK (editorState.viewport().lowestMidi == Approx (0.0f));
    CHECK (editorState.viewport().highestMidi == Approx (127.0f));
    const auto restoredCanonicalWindow = editorRuntime.retargetWindow (
        0.0, 0.5, editorViewport, session);
    REQUIRE (restoredCanonicalWindow.ok());
    CHECK (editorState.frame().revision == beforeDisabledFrame.revision);

    auto halfWindowViewport = editorViewport;
    halfWindowViewport.endSeconds = 0.25;
    const auto beforeSourceWindowXml = clip.toXmlString();
    const auto beforeSourceWindowUndo = model.undo.getUndoDescription();
    const auto halfWindowDispatch = editorRuntime.retargetWindow (
        0.0, 0.25, halfWindowViewport, session);
    REQUIRE (halfWindowDispatch.ok());
    CHECK (halfWindowDispatch.request.frameRevision
           == editorFrame.revision);
    const auto& halfWindowState = halfWindowDispatch.transition;
    REQUIRE (halfWindowState.ok());
    REQUIRE (halfWindowState.accepted);
    CHECK (halfWindowState.stateChanged);
    CHECK (halfWindowState.frame.revision != editorFrame.revision);
    CHECK (editorState.sourceStartSeconds() == Approx (0.0));
    CHECK (editorState.sourceLengthSeconds() == Approx (0.25));
    CHECK (editorState.selectedNoteIds()
           == std::vector<int> { edit.noteId });
    CHECK (editorState.focusedNoteId() == edit.noteId);
    const auto firstHalfRevision = editorState.frame().revision;
    const auto secondHalfDispatch = editorRuntime.retargetWindow (
        0.25, 0.25, halfWindowViewport, session);
    REQUIRE (secondHalfDispatch.ok());
    CHECK (secondHalfDispatch.request.frameRevision
           == firstHalfRevision);
    const auto& secondHalfState = secondHalfDispatch.transition;
    REQUIRE (secondHalfState.ok());
    REQUIRE (secondHalfState.accepted);
    CHECK (secondHalfState.stateChanged);
    CHECK (secondHalfState.frame.revision != firstHalfRevision);
    CHECK (editorState.sourceStartSeconds() == Approx (0.25));
    CHECK (editorState.sourceLengthSeconds() == Approx (0.25));
    const auto halfWindowRevision = editorState.frame().revision;
    const auto replayedHalfWindow = editorRuntime.dispatchWindow (
        halfWindowDispatch.request, session);
    CHECK_FALSE (replayedHalfWindow.ok());
    CHECK_FALSE (replayedHalfWindow.transition.ok());
    const auto invalidHalfWindow = editorRuntime.retargetWindow (
        0.0, -0.25, halfWindowViewport, session);
    CHECK_FALSE (invalidHalfWindow.ok());
    CHECK (invalidHalfWindow.request.invalid);
    CHECK_FALSE (invalidHalfWindow.transition.ok());
    CHECK (editorState.frame().revision == halfWindowRevision);
    const auto restoredWindowDispatch = editorRuntime.retargetWindow (
        0.0, 0.5, editorViewport, session);
    REQUIRE (restoredWindowDispatch.ok());
    const auto& restoredWindowState = restoredWindowDispatch.transition;
    REQUIRE (restoredWindowState.ok());
    REQUIRE (restoredWindowState.accepted);
    CHECK (restoredWindowState.frame.revision == editorFrame.revision);
    CHECK (clip.toXmlString() == beforeSourceWindowXml);
    CHECK (model.undo.getUndoDescription() == beforeSourceWindowUndo);

    const auto beforeStructuralWorkflow = clip.toXmlString();
    model.undo.clearUndoHistory();
    const auto splitCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::splitNote,
        session, &model.undo);
    REQUIRE (splitCommand.ok());
    const auto& splitRequest = splitCommand.request;
    REQUIRE (splitRequest.enabled());
    const auto& splitResult = splitCommand.dispatch.workflow;
    REQUIRE (splitResult.ok());
    REQUIRE (splitResult.accepted);
    CHECK (splitResult.sourceFrameRevision == editorFrame.revision);
    CHECK (splitResult.changed);
    CHECK (splitResult.selectionProvided);
    REQUIRE (splitResult.selectedNoteIds.size() == 2);
    CHECK (splitResult.focusedNoteId == splitResult.command.createdNoteId);
    CHECK (std::binary_search (
        splitResult.selectedNoteIds.begin(), splitResult.selectedNoteIds.end(),
        edit.noteId));
    CHECK (std::binary_search (
        splitResult.selectedNoteIds.begin(), splitResult.selectedNoteIds.end(),
        splitResult.command.createdNoteId));
    CHECK_FALSE (editorRuntime.dispatch (
        [&]
        {
            auto request = splitRequest;
            ++request.frameRevision;
            return request;
        }(), session, &model.undo).ok());
    const auto& splitTransition = splitCommand.dispatch.transition;
    REQUIRE (splitTransition.ok());
    REQUIRE (splitTransition.accepted);
    CHECK (splitTransition.stateChanged);
    CHECK (editorState.selectedNoteIds() == splitResult.selectedNoteIds);
    CHECK (editorState.focusedNoteId() == splitResult.focusedNoteId);
    const auto splitFrame = splitTransition.frame;
    REQUIRE (splitFrame.ok());
    REQUIRE (splitFrame.actions.joinNotes.enabled);
    CHECK_FALSE (editorRuntime.dispatch (
        splitRequest, session, &model.undo).ok());

    const auto joinRequest = vocal_editor_keyboard::plan (
        splitFrame, vocal_editor_keyboard::Command::joinNotes);
    REQUIRE (joinRequest.enabled());
    model.undo.beginNewTransaction ("Join vocal notes from editor frame");
    const auto joinedDispatch = editorRuntime.dispatch (
        joinRequest, session, &model.undo);
    REQUIRE (joinedDispatch.ok());
    const auto& joinResult = joinedDispatch.workflow;
    REQUIRE (joinResult.ok());
    REQUIRE (joinResult.accepted);
    CHECK (joinResult.changed);
    CHECK (joinResult.selectionProvided);
    CHECK (joinResult.selectedNoteIds == std::vector<int> { edit.noteId });
    CHECK (joinResult.focusedNoteId == edit.noteId);
    const auto& joinTransition = joinedDispatch.transition;
    REQUIRE (joinTransition.ok());
    REQUIRE (joinTransition.accepted);
    CHECK (joinTransition.stateChanged);
    CHECK (editorState.selectedNoteIds() == std::vector<int> { edit.noteId });
    CHECK (editorState.focusedNoteId() == edit.noteId);
    const auto joinedFrame = joinTransition.frame;
    REQUIRE (joinedFrame.ok());
    CHECK_FALSE (editorRuntime.dispatch (
        joinRequest, session, &model.undo).ok());
    CHECK (editorState.frame().revision == joinedFrame.revision);
    REQUIRE (model.undo.undo());
    REQUIRE (editorRuntime.synchronize (session).ok());
    REQUIRE (session.editorFrame (
        0.0, 0.5, editorViewport, splitResult.selectedNoteIds,
        splitResult.focusedNoteId).ok());
    REQUIRE (model.undo.undo());
    REQUIRE (editorRuntime.synchronize (session).ok());
    CHECK (clip.toXmlString() == beforeStructuralWorkflow);
    REQUIRE (session.editorFrame (
        0.0, 0.5, editorViewport, { edit.noteId }, edit.noteId).ok());

    const auto externalSplitFrame = editorState.frame();
    REQUIRE (externalSplitFrame.revision == editorFrame.revision);
    model.undo.clearUndoHistory();
    const auto externalSplitCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::splitNote,
        session, &model.undo);
    REQUIRE (externalSplitCommand.ok());
    const auto& externalSplitResult =
        externalSplitCommand.dispatch.workflow;
    REQUIRE (externalSplitResult.accepted);
    const auto& externalSplitTransition =
        externalSplitCommand.dispatch.transition;
    REQUIRE (externalSplitTransition.ok());
    const auto externalJoinRequest = vocal_editor_keyboard::plan (
        externalSplitTransition.frame,
        vocal_editor_keyboard::Command::joinNotes);
    REQUIRE (externalJoinRequest.enabled());
    model.undo.beginNewTransaction ("Join vocal notes outside editor state");
    const auto externalJoin = session.applyEditorIntent (
        externalJoinRequest.intent, workflowOptions.commands, &model.undo);
    REQUIRE (externalJoin.accepted);
    REQUIRE (externalJoin.changed);
    const auto synchronizedJoin = editorRuntime.synchronize (session);
    REQUIRE (synchronizedJoin.ok());
    CHECK (synchronizedJoin.stateChanged);
    CHECK (editorState.selectedNoteIds()
           == std::vector<int> { edit.noteId });
    CHECK (editorState.focusedNoteId() == edit.noteId);
    REQUIRE (model.undo.undo());
    REQUIRE (editorRuntime.synchronize (session).ok());
    REQUIRE (model.undo.undo());
    REQUIRE (editorRuntime.synchronize (session).ok());
    CHECK (clip.toXmlString() == beforeStructuralWorkflow);

    auto stateEditLayer = clip.getChildWithName (ids::VocalPitchEdits);
    REQUIRE (stateEditLayer.isValid());
    const auto stateFingerprint =
        stateEditLayer.getProperty (ids::analysisFingerprint);
    const auto retainedRevision = editorState.frame().revision;
    stateEditLayer.setProperty (
        ids::analysisFingerprint, "foreign-editor-state", nullptr);
    const auto externallyChangedXml = clip.toXmlString();
    const auto beforeExternalCommandUndo = model.undo.getUndoDescription();
    const auto blockedExternalCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::pitchUp,
        session, &model.undo, 0.5, 0.01);
    CHECK_FALSE (blockedExternalCommand.ok());
    CHECK (blockedExternalCommand.request.enabled());
    CHECK_FALSE (blockedExternalCommand.dispatch.workflow.ok());
    CHECK (clip.toXmlString() == externallyChangedXml);
    CHECK (model.undo.getUndoDescription() == beforeExternalCommandUndo);
    CHECK (editorState.frame().revision == retainedRevision);
    const auto unavailableState = editorRuntime.synchronize (session);
    CHECK_FALSE (unavailableState.ok());
    CHECK (editorState.frame().revision == retainedRevision);
    CHECK (editorState.selectedNoteIds()
           == std::vector<int> { edit.noteId });
    CHECK (editorState.focusedNoteId() == edit.noteId);
    stateEditLayer.setProperty (
        ids::analysisFingerprint, stateFingerprint, nullptr);
    REQUIRE (session.revalidate().canEdit());
    REQUIRE (editorRuntime.synchronize (session).ok());

    const auto beforePitchZoomFrame = editorState.frame();
    const auto hidePitchInput = editorRuntime.zoomViewportPitch (
        0.0, 4.0, session);
    REQUIRE (hidePitchInput.ok());
    const auto& hideSelectionZoom = hidePitchInput.request;
    REQUIRE (hideSelectionZoom.enabled());
    CHECK (hideSelectionZoom.frameRevision
           == beforePitchZoomFrame.revision);
    const auto& hiddenViewport = hidePitchInput.dispatch.viewport;
    REQUIRE (hiddenViewport.ok());
    REQUIRE (hiddenViewport.changed);
    const auto& hiddenTransition = hidePitchInput.dispatch.transition;
    REQUIRE (hiddenTransition.ok());
    REQUIRE (hiddenTransition.accepted);
    CHECK (hiddenTransition.stateChanged);
    CHECK (editorState.selectedNoteIds()
           == std::vector<int> { edit.noteId });
    CHECK (editorState.focusedNoteId() == 0);
    CHECK (hiddenTransition.frame.snapshot.hiddenSelectedNotes == 1);
    CHECK_FALSE (editorRuntime.dispatchViewport (
        hideSelectionZoom, session).ok());

    const auto restorePitchInput = editorRuntime.zoomViewportPitch (
        0.0, 0.25, session);
    REQUIRE (restorePitchInput.ok());
    const auto& restoreSelectionZoom = restorePitchInput.request;
    REQUIRE (restoreSelectionZoom.enabled());
    const auto& restoredViewport = restorePitchInput.dispatch.viewport;
    REQUIRE (restoredViewport.ok());
    const auto& restoredTransition = restorePitchInput.dispatch.transition;
    REQUIRE (restoredTransition.ok());
    CHECK (restoredTransition.stateChanged);
    CHECK (editorState.focusedNoteId() == edit.noteId);
    CHECK (editorState.viewport().lowestMidi
           == Approx (editorViewport.lowestMidi));
    CHECK (editorState.viewport().highestMidi
           == Approx (editorViewport.highestMidi));
    const auto beforeTimeZoomFrame = editorState.frame();
    const auto beforeViewportXml = clip.toXmlString();
    const auto timeZoomInput = editorRuntime.zoomViewportTime (
        editorViewport.widthPixels * 0.5, 2.0, session);
    REQUIRE (timeZoomInput.ok());
    CHECK (timeZoomInput.request.frameRevision
           == beforeTimeZoomFrame.revision);
    CHECK (timeZoomInput.dispatch.viewport.changed);
    CHECK (timeZoomInput.dispatch.transition.stateChanged);
    CHECK (editorState.frame().revision != beforeTimeZoomFrame.revision);
    CHECK (clip.toXmlString() == beforeViewportXml);
    const auto restoreTimeInput = editorRuntime.zoomViewportTime (
        editorViewport.widthPixels * 0.5, 0.5, session);
    REQUIRE (restoreTimeInput.ok());
    CHECK (restoreTimeInput.dispatch.transition.stateChanged);
    CHECK (editorState.frame().revision == beforeTimeZoomFrame.revision);
    CHECK (clip.toXmlString() == beforeViewportXml);
    const auto invalidViewportInput = editorRuntime.zoomViewportTime (
        -1.0, 2.0, session);
    CHECK_FALSE (invalidViewportInput.ok());
    CHECK (invalidViewportInput.request.invalid);
    CHECK_FALSE (invalidViewportInput.dispatch.viewport.ok());
    CHECK_FALSE (invalidViewportInput.dispatch.transition.ok());
    CHECK (editorState.frame().revision == beforeTimeZoomFrame.revision);
    CHECK (clip.toXmlString() == beforeViewportXml);
    const auto panInput = editorRuntime.panViewport (
        0.0, 40.0, session);
    REQUIRE (panInput.ok());
    CHECK (panInput.request.frameRevision
           == beforeTimeZoomFrame.revision);
    CHECK (panInput.dispatch.viewport.changed);
    CHECK (panInput.dispatch.transition.stateChanged);
    CHECK (editorState.frame().revision != beforeTimeZoomFrame.revision);
    CHECK (clip.toXmlString() == beforeViewportXml);
    const auto restorePanInput = editorRuntime.panViewport (
        0.0, -40.0, session);
    REQUIRE (restorePanInput.ok());
    CHECK (restorePanInput.dispatch.transition.stateChanged);
    CHECK (editorState.frame().revision == beforeTimeZoomFrame.revision);
    CHECK (clip.toXmlString() == beforeViewportXml);
    const auto noPanFrame = editorState.frame();
    const auto noPanInput = editorRuntime.panViewport (
        0.0, 0.0, session);
    REQUIRE (noPanInput.ok());
    CHECK (noPanInput.request.frameRevision == noPanFrame.revision);
    const auto& noPanResult = noPanInput.dispatch.viewport;
    REQUIRE (noPanResult.ok());
    REQUIRE (noPanResult.accepted);
    CHECK_FALSE (noPanResult.changed);
    const auto& noPanTransition = noPanInput.dispatch.transition;
    REQUIRE (noPanTransition.ok());
    REQUIRE (noPanTransition.accepted);
    CHECK_FALSE (noPanTransition.stateChanged);
    CHECK (editorState.frame().revision == noPanFrame.revision);
    auto staleNoPanRequest = noPanInput.request;
    ++staleNoPanRequest.frameRevision;
    CHECK_FALSE (editorRuntime.dispatchViewport (
        staleNoPanRequest, session).ok());

    const auto liveNote = std::find_if (
        editorFrame.snapshot.layout.notes.begin(),
        editorFrame.snapshot.layout.notes.end(),
        [&edit] (const auto& note) { return note.noteId == edit.noteId; });
    REQUIRE (liveNote != editorFrame.snapshot.layout.notes.end());
    const double liveX = liveNote->bounds.x + liveNote->bounds.width * 0.5;
    const double liveY = liveNote->bounds.y + liveNote->bounds.height * 0.5;
    vocal_editor_pointer::Gesture livePointer;
    const auto liveBegin = livePointer.begin (editorFrame, liveX, liveY);
    REQUIRE (liveBegin.ok());
    REQUIRE (liveBegin.active);
    const auto leasedGesture = editorRuntime.dispatchPointerBegin (
        liveBegin, session);
    REQUIRE (leasedGesture.ok());
    REQUIRE (leasedGesture.workflow.accepted);
    REQUIRE (leasedGesture.transition.accepted);
    CHECK (leasedGesture.liveLeaseStarted);
    CHECK (editorState.liveGestureActive());
    model.undo.clearUndoHistory();
    const auto firstPointerUpdate = livePointer.update (
        editorFrame, liveX + 2.0, liveY - 10.0, 0.5, 0.01);
    REQUIRE (firstPointerUpdate.ok());
    REQUIRE (firstPointerUpdate.absoluteIntent.valid());
    const auto firstPointerDispatch = editorRuntime.dispatchPointerUpdate (
        firstPointerUpdate, session, &model.undo);
    REQUIRE (firstPointerDispatch.ok());
    const auto& firstPointerResult = firstPointerDispatch.workflow;
    REQUIRE (firstPointerResult.ok());
    REQUIRE (firstPointerResult.accepted);
    CHECK (firstPointerResult.changed);
    CHECK (firstPointerResult.frameNeedsRefresh);
    CHECK (firstPointerResult.continuousPointerDrag);
    const auto& deferredFirstUpdate = firstPointerDispatch.transition;
    REQUIRE (deferredFirstUpdate.ok());
    REQUIRE (deferredFirstUpdate.accepted);
    CHECK_FALSE (deferredFirstUpdate.stateChanged);
    CHECK (editorState.liveGestureRefreshPendingNow());
    CHECK (editorState.frame().revision == editorFrame.revision);
    CHECK_FALSE (editorRuntime.synchronize (session).ok());
    CHECK (editorRuntime.pointerUndoOwnerBound());
    CHECK (editorRuntime.pointerTransactionOwned());
    CHECK (model.undo.getCurrentTransactionName()
           == "Drag selected vocal notes in pitch");
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value
           == Approx (edit.targetMidi
               + (float) firstPointerUpdate.absoluteIntent.deltaSemitones));
    const auto secondPointerUpdate = livePointer.update (
        editorFrame, liveX + 2.0, liveY - 20.0, 0.5, 0.01);
    REQUIRE (secondPointerUpdate.ok());
    REQUIRE (secondPointerUpdate.absoluteIntent.valid());
    juce::UndoManager wrongPointerUndo;
    CHECK_FALSE (editorRuntime.dispatchPointerUpdate (
        secondPointerUpdate, session, &wrongPointerUndo).ok());
    CHECK (editorRuntime.pointerDragActive());
    CHECK (editorState.liveGestureActive());
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value
           == Approx (edit.targetMidi
               + (float) firstPointerUpdate.absoluteIntent.deltaSemitones));
    const auto secondPointerDispatch = editorRuntime.dispatchPointerUpdate (
        secondPointerUpdate, session, &model.undo);
    REQUIRE (secondPointerDispatch.ok());
    const auto& secondPointerResult = secondPointerDispatch.workflow;
    REQUIRE (secondPointerResult.ok());
    REQUIRE (secondPointerResult.accepted);
    CHECK (secondPointerResult.changed);
    REQUIRE (secondPointerDispatch.transition.accepted);
    const auto liveFinish = livePointer.finish (
        editorFrame, liveX + 2.0, liveY - 20.0);
    REQUIRE (liveFinish.intent.valid());
    CHECK_FALSE (editorRuntime.dispatchPointerFinish (
        liveFinish, session, &wrongPointerUndo).ok());
    CHECK (editorRuntime.pointerDragActive());
    CHECK (editorState.liveGestureActive());
    const auto finishPointerDispatch = editorRuntime.dispatchPointerFinish (
        liveFinish, session, &model.undo);
    REQUIRE (finishPointerDispatch.ok());
    CHECK_FALSE (finishPointerDispatch.transactionStarted);
    const auto& finishPointerResult = finishPointerDispatch.workflow;
    REQUIRE (finishPointerResult.ok());
    CHECK (finishPointerResult.accepted);
    CHECK_FALSE (finishPointerResult.changed);
    CHECK_FALSE (finishPointerResult.frameNeedsRefresh);
    CHECK_FALSE (editorRuntime.pointerDragActive());
    CHECK_FALSE (editorRuntime.pointerUndoOwnerBound());
    CHECK_FALSE (editorRuntime.pointerTransactionOwned());
    const auto& finishedGestureState = finishPointerDispatch.transition;
    REQUIRE (finishedGestureState.ok());
    REQUIRE (finishedGestureState.accepted);
    CHECK (finishedGestureState.stateChanged);
    CHECK_FALSE (editorState.liveGestureActive());
    CHECK (editorState.frame().revision != editorFrame.revision);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value
           == Approx (edit.targetMidi
               + (float) secondPointerUpdate.absoluteIntent.deltaSemitones));
    REQUIRE (model.undo.undo());
    REQUIRE (editorRuntime.synchronize (session).ok());
    CHECK (editorState.frame().revision == editorFrame.revision);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value == Approx (edit.targetMidi));
    const auto cancelledLease = editorRuntime.dispatchPointerBegin (
        liveBegin, session);
    REQUIRE (cancelledLease.ok());
    REQUIRE (cancelledLease.liveLeaseStarted);
    CHECK_FALSE (editorRuntime.dispatch (
        pitchCommand.request, session, &model.undo).ok());
    auto staleFirstPointerUpdate = firstPointerUpdate;
    ++staleFirstPointerUpdate.frameRevision;
    const auto beforeStaleFirstUpdateXml = clip.toXmlString();
    const auto beforeStaleFirstUpdateTransaction =
        model.undo.getCurrentTransactionName();
    const auto staleFirstUpdateDispatch =
        editorRuntime.dispatchPointerUpdate (
            staleFirstPointerUpdate, session, &model.undo);
    CHECK_FALSE (staleFirstUpdateDispatch.ok());
    CHECK_FALSE (editorRuntime.pointerUndoOwnerBound());
    CHECK_FALSE (editorRuntime.pointerTransactionOwned());
    CHECK_FALSE (editorRuntime.pointerDragActive());
    CHECK (editorState.liveGestureActive());
    CHECK (clip.toXmlString() == beforeStaleFirstUpdateXml);
    CHECK (model.undo.getCurrentTransactionName()
           == beforeStaleFirstUpdateTransaction);
    auto mismatchedFirstPointerUpdate = firstPointerUpdate;
    mismatchedFirstPointerUpdate.absoluteIntent.noteIds.push_back (999999);
    std::sort (mismatchedFirstPointerUpdate.absoluteIntent.noteIds.begin(),
               mismatchedFirstPointerUpdate.absoluteIntent.noteIds.end());
    REQUIRE (mismatchedFirstPointerUpdate.absoluteIntent.valid());
    CHECK_FALSE (editorRuntime.dispatchPointerUpdate (
        mismatchedFirstPointerUpdate, session, &model.undo).ok());
    CHECK (model.undo.getCurrentTransactionName()
           == beforeStaleFirstUpdateTransaction);
    const auto beforeExclusiveLeaseXml = clip.toXmlString();
    const auto beforeExclusiveLeaseUndo = model.undo.getUndoDescription();
    const auto beforeExclusiveLeaseRevision = editorState.frame().revision;
    const auto blockedLeaseCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::pitchUp,
        session, &model.undo, 0.5, 0.01);
    CHECK_FALSE (blockedLeaseCommand.ok());
    CHECK (blockedLeaseCommand.request.enabled());
    CHECK_FALSE (blockedLeaseCommand.dispatch.workflow.ok());
    vocal_project::NoteControlPatch blockedLeasePatch;
    blockedLeasePatch.drift = 0.75f;
    const auto blockedLeaseInspector =
        editorRuntime.executeInspectorControls (
            blockedLeasePatch, session, &model.undo);
    CHECK_FALSE (blockedLeaseInspector.ok());
    CHECK (blockedLeaseInspector.request.enabled());
    CHECK_FALSE (blockedLeaseInspector.dispatch.workflow.ok());
    const auto blockedLeaseAutomatic =
        editorRuntime.executeAutomaticApply (
            {}, session, &model.undo);
    CHECK_FALSE (blockedLeaseAutomatic.ok());
    CHECK (blockedLeaseAutomatic.request.enabled());
    CHECK_FALSE (blockedLeaseAutomatic.dispatch.workflow.ok());
    const auto blockedLeaseViewport = editorRuntime.panViewport (
        0.0, 40.0, session);
    CHECK_FALSE (blockedLeaseViewport.ok());
    CHECK (blockedLeaseViewport.request.enabled());
    CHECK_FALSE (blockedLeaseViewport.dispatch.viewport.ok());
    const auto blockedLeaseWindow = editorRuntime.retargetWindow (
        0.0, 0.25, halfWindowViewport, session);
    CHECK_FALSE (blockedLeaseWindow.ok());
    CHECK (blockedLeaseWindow.request.enabled());
    CHECK_FALSE (blockedLeaseWindow.transition.ok());
    const auto blockedLeaseAudition = editorRuntime.auditionAutomatic (
        audio, sampleRate, session);
    CHECK_FALSE (blockedLeaseAudition.ok());
    CHECK (blockedLeaseAudition.request.enabled());
    CHECK_FALSE (blockedLeaseAudition.audition.ok());
    CHECK_FALSE (editorRuntime.dispatchPointerBegin (
        liveBegin, session).ok());
    const auto blockedLeaseRedo = editorRuntime.redo (
        model.undo, session);
    CHECK_FALSE (blockedLeaseRedo.ok());
    CHECK_FALSE (blockedLeaseRedo.historyChanged);
    CHECK_FALSE (blockedLeaseRedo.transition.ok());
    CHECK (editorState.liveGestureActive());
    CHECK (editorState.frame().revision == beforeExclusiveLeaseRevision);
    CHECK (clip.toXmlString() == beforeExclusiveLeaseXml);
    CHECK (model.undo.getUndoDescription()
           == beforeExclusiveLeaseUndo);
    const auto cancelledGesture = editorRuntime.cancelPointer (session);
    REQUIRE (cancelledGesture.ok());
    REQUIRE (cancelledGesture.accepted);
    CHECK_FALSE (cancelledGesture.stateChanged);
    CHECK_FALSE (editorState.liveGestureActive());
    CHECK (editorState.frame().revision == editorFrame.revision);
    vocal_editor_keyboard::Request clearPointerSelection;
    clearPointerSelection.kind =
        vocal_editor_keyboard::RequestKind::setSelection;
    clearPointerSelection.frameRevision = editorState.frame().revision;
    clearPointerSelection.label = "Clear selection before pointer press";
    const auto clearedPointerSelection = editorRuntime.dispatch (
        clearPointerSelection, session, nullptr);
    REQUIRE (clearedPointerSelection.ok());
    CHECK (clearedPointerSelection.transition.stateChanged);
    CHECK (editorState.selectedNoteIds().empty());
    vocal_editor_pointer::Gesture reframePointer;
    const auto reframeBegin = reframePointer.begin (
        editorState.frame(), liveX, liveY);
    REQUIRE (reframeBegin.ok());
    REQUIRE (reframeBegin.active);
    CHECK (reframeBegin.selectedNoteIds
           == std::vector<int> { edit.noteId });
    const auto reframedPointer = editorRuntime.dispatchPointerBegin (
        reframeBegin, session);
    REQUIRE (reframedPointer.ok());
    CHECK (reframedPointer.workflow.changed);
    CHECK (reframedPointer.transition.stateChanged);
    CHECK (reframedPointer.liveLeaseStarted);
    CHECK (editorState.selectedNoteIds()
           == std::vector<int> { edit.noteId });
    CHECK (editorState.focusedNoteId() == edit.noteId);
    REQUIRE (editorRuntime.cancelPointer (session).ok());
    CHECK_FALSE (editorState.liveGestureActive());
    CHECK (editorState.frame().revision == editorFrame.revision);
    reframePointer.cancel();

    vocal_editor_pointer::Gesture abortedPointer;
    const auto abortBegin = abortedPointer.begin (
        editorState.frame(), liveX, liveY);
    REQUIRE (abortBegin.ok());
    REQUIRE (editorRuntime.dispatchPointerBegin (
        abortBegin, session).liveLeaseStarted);
    const auto abortUpdate = abortedPointer.update (
        editorState.frame(), liveX + 2.0, liveY - 10.0, 0.5, 0.01);
    REQUIRE (abortUpdate.ok());
    model.undo.clearUndoHistory();
    const auto abortDispatch = editorRuntime.dispatchPointerUpdate (
        abortUpdate, session, &model.undo);
    REQUIRE (abortDispatch.ok());
    REQUIRE (abortDispatch.workflow.changed);
    CHECK (editorRuntime.pointerTransactionOwned());
    CHECK_FALSE (editorRuntime.cancelPointer (session).ok());
    CHECK (editorState.liveGestureActive());
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value
           != Approx (edit.targetMidi));
    const auto abortedRuntimeGesture = editorRuntime.abortPointer (session);
    REQUIRE (abortedRuntimeGesture.ok());
    REQUIRE (abortedRuntimeGesture.rolledBack);
    REQUIRE (abortedRuntimeGesture.transition.accepted);
    CHECK_FALSE (abortedRuntimeGesture.transition.stateChanged);
    CHECK_FALSE (editorState.liveGestureActive());
    CHECK_FALSE (editorRuntime.pointerDragActive());
    CHECK_FALSE (editorRuntime.pointerUndoOwnerBound());
    CHECK_FALSE (editorRuntime.pointerTransactionOwned());
    CHECK (editorState.frame().revision == editorFrame.revision);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .effectiveTargetMidi.value == Approx (edit.targetMidi));
    abortedPointer.cancel();

    vocal_editor_pointer::Gesture resizePointer;
    const double resizeX = liveNote->bounds.x + liveNote->bounds.width;
    const auto resizeBegin = resizePointer.begin (
        editorState.frame(), resizeX, liveY);
    REQUIRE (resizeBegin.ok());
    REQUIRE (resizeBegin.active);
    CHECK (resizeBegin.overlay.hover.zone
           == vocal_editor_interaction::HitZone::rightEdge);
    const auto runtimeResizeBegin = editorRuntime.dispatchPointerBegin (
        resizeBegin, session);
    REQUIRE (runtimeResizeBegin.ok());
    CHECK_FALSE (runtimeResizeBegin.liveLeaseStarted);
    CHECK_FALSE (editorState.liveGestureActive());
    const auto beforeRuntimeResize = clip.toXmlString();
    const auto resizeUpdate = resizePointer.update (
        editorState.frame(), resizeX - 20.0, liveY, 0.5, 0.01);
    REQUIRE (resizeUpdate.ok());
    REQUIRE (resizeUpdate.absoluteIntent.valid());
    CHECK (resizeUpdate.absoluteIntent.kind
           == vocal_editor_interaction::IntentKind::resizeOutputEnd);
    const auto runtimeResizePreview = editorRuntime.dispatchPointerUpdate (
        resizeUpdate, session, &model.undo);
    REQUIRE (runtimeResizePreview.ok());
    CHECK_FALSE (runtimeResizePreview.workflow.accepted);
    CHECK_FALSE (runtimeResizePreview.transition.stateChanged);
    CHECK (clip.toXmlString() == beforeRuntimeResize);
    const auto resizeFinish = resizePointer.finish (
        editorState.frame(), resizeX - 20.0, liveY);
    REQUIRE (resizeFinish.intent.valid());
    model.undo.clearUndoHistory();
    auto staleResizeFinish = resizeFinish;
    ++staleResizeFinish.frameRevision;
    const auto beforeStaleResizeUndo = model.undo.getUndoDescription();
    const auto staleRuntimeResizeFinish =
        editorRuntime.dispatchPointerFinish (
            staleResizeFinish, session, &model.undo);
    CHECK_FALSE (staleRuntimeResizeFinish.ok());
    CHECK_FALSE (staleRuntimeResizeFinish.transactionStarted);
    CHECK (clip.toXmlString() == beforeRuntimeResize);
    CHECK (model.undo.getUndoDescription() == beforeStaleResizeUndo);
    const auto runtimeResizeFinish = editorRuntime.dispatchPointerFinish (
        resizeFinish, session, &model.undo);
    REQUIRE (runtimeResizeFinish.ok());
    CHECK (runtimeResizeFinish.transactionStarted);
    CHECK (model.undo.getUndoDescription()
           == juce::String ("Resize vocal note duration"));
    REQUIRE (runtimeResizeFinish.workflow.accepted);
    CHECK (runtimeResizeFinish.workflow.changed);
    CHECK (runtimeResizeFinish.transition.stateChanged);
    CHECK (clip.toXmlString() != beforeRuntimeResize);
    REQUIRE (model.undo.undo());
    REQUIRE (editorRuntime.synchronize (session).ok());
    CHECK (clip.toXmlString() == beforeRuntimeResize);
    CHECK (editorState.frame().revision == editorFrame.revision);

    vocal_editor_keyboard::Request clearBeforeLasso;
    clearBeforeLasso.kind =
        vocal_editor_keyboard::RequestKind::setSelection;
    clearBeforeLasso.frameRevision = editorState.frame().revision;
    clearBeforeLasso.label = "Clear selection before lasso";
    REQUIRE (editorRuntime.dispatch (
        clearBeforeLasso, session, nullptr).ok());
    REQUIRE (editorState.selectedNoteIds().empty());
    const auto beforeRuntimeLasso = clip.toXmlString();
    vocal_editor_pointer::Gesture lassoPointer;
    const auto lassoBegin = lassoPointer.begin (
        editorState.frame(), 5.0, 5.0);
    REQUIRE (lassoBegin.ok());
    REQUIRE (lassoBegin.active);
    REQUIRE (lassoBegin.lasso);
    const auto runtimeLassoBegin = editorRuntime.dispatchPointerBegin (
        lassoBegin, session);
    REQUIRE (runtimeLassoBegin.ok());
    CHECK_FALSE (runtimeLassoBegin.liveLeaseStarted);
    const auto lassoUpdate = lassoPointer.update (
        editorState.frame(), editorViewport.widthPixels - 5.0,
        editorViewport.heightPixels - 5.0, 0.5, 0.01);
    REQUIRE (lassoUpdate.ok());
    REQUIRE (lassoUpdate.overlay.lasso.has_value());
    const auto runtimeLassoPreview = editorRuntime.dispatchPointerUpdate (
        lassoUpdate, session, nullptr);
    REQUIRE (runtimeLassoPreview.ok());
    CHECK_FALSE (runtimeLassoPreview.workflow.accepted);
    CHECK (clip.toXmlString() == beforeRuntimeLasso);
    const auto lassoFinish = lassoPointer.finish (
        editorState.frame(), editorViewport.widthPixels - 5.0,
        editorViewport.heightPixels - 5.0);
    const auto runtimeLassoFinish = editorRuntime.dispatchPointerFinish (
        lassoFinish, session, nullptr);
    REQUIRE (runtimeLassoFinish.ok());
    CHECK_FALSE (runtimeLassoFinish.transactionStarted);
    REQUIRE (runtimeLassoFinish.workflow.accepted);
    CHECK (runtimeLassoFinish.transition.stateChanged);
    CHECK (editorState.selectedNoteIds()
           == std::vector<int> { edit.noteId });
    CHECK (editorState.focusedNoteId() == edit.noteId);
    CHECK (clip.toXmlString() == beforeRuntimeLasso);

    vocal_project::NoteControlPatch inspectorPatch;
    inspectorPatch.drift = 0.75f;
    model.undo.clearUndoHistory();
    const auto inspectorCommand = editorRuntime.executeInspectorControls (
        inspectorPatch, session, &model.undo);
    REQUIRE (inspectorCommand.ok());
    const auto& inspectorRequest = inspectorCommand.request;
    REQUIRE (inspectorRequest.enabled());
    CHECK (inspectorRequest.frameRevision == editorFrame.revision);
    CHECK (inspectorRequest.noteIds == std::vector<int> { edit.noteId });
    CHECK (model.undo.getUndoDescription()
           == juce::String (inspectorRequest.label));
    const auto& controlled = inspectorCommand.dispatch.workflow;
    REQUIRE (controlled.ok());
    REQUIRE (controlled.accepted);
    CHECK (controlled.changed);
    CHECK (controlled.command.changedNotes == 1);
    CHECK (controlled.frameNeedsRefresh);
    REQUIRE (inspectorCommand.dispatch.transition.ok());
    CHECK (inspectorCommand.dispatch.transition.stateChanged);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .drift.value == Approx (0.75f));
    const auto changedInspectorFrame = editorState.frame();
    REQUIRE (changedInspectorFrame.ok());
    REQUIRE (changedInspectorFrame.revision != editorFrame.revision);
    const auto replayedInspector =
        vocal_editor_workflow::dispatchInspectorControls (
            changedInspectorFrame, inspectorRequest, session, &model.undo);
    REQUIRE_FALSE (replayedInspector.ok());
    CHECK (replayedInspector.error.find ("another frame")
           != std::string::npos);
    REQUIRE (model.undo.undo());
    REQUIRE (editorRuntime.synchronize (session).ok());
    CHECK (editorState.frame().revision == editorFrame.revision);
    CHECK (session.editorInspector (0.0, 0.5, { edit.noteId })
               .drift.value == Approx (1.0f));
    const auto beforeNeutralInspector = clip.toXmlString();
    const auto neutralInspectorRequest =
        vocal_editor_workflow::requestForInspectorControls (
            editorFrame, {});
    REQUIRE (neutralInspectorRequest.enabled());
    const auto neutralInspectorDispatch = editorRuntime.dispatchInspector (
        neutralInspectorRequest, session, &model.undo);
    REQUIRE (neutralInspectorDispatch.ok());
    const auto& neutralInspector = neutralInspectorDispatch.workflow;
    REQUIRE (neutralInspector.ok());
    CHECK (neutralInspector.accepted);
    CHECK_FALSE (neutralInspector.changed);
    CHECK (neutralInspector.frameNeedsRefresh);
    CHECK (neutralInspectorDispatch.transition.accepted);
    CHECK_FALSE (neutralInspectorDispatch.transition.stateChanged);
    CHECK (clip.toXmlString() == beforeNeutralInspector);

    const auto beforeAutomaticApply = clip.toXmlString();
    vocal_project::AutomaticCorrectionOptions applyOptions;
    applyOptions.strength =
        vocal_project::AutomaticCorrectionStrength::conservative;
    model.undo.clearUndoHistory();
    const auto automaticCommand = editorRuntime.executeAutomaticApply (
        applyOptions, session, &model.undo);
    REQUIRE (automaticCommand.ok());
    const auto& automaticApplyRequest = automaticCommand.request;
    REQUIRE (automaticApplyRequest.enabled());
    CHECK (automaticApplyRequest.frameRevision == editorFrame.revision);
    CHECK (model.undo.getUndoDescription()
           == juce::String (automaticApplyRequest.label));
    const auto& automaticApplied = automaticCommand.dispatch.workflow;
    REQUIRE (automaticApplied.ok());
    REQUIRE (automaticApplied.accepted);
    CHECK (automaticApplied.sourceFrameRevision == editorFrame.revision);
    CHECK (automaticApplied.changed);
    CHECK (automaticApplied.correction.changedNotes > 0);
    CHECK (automaticApplied.frameNeedsRefresh);
    CHECK_FALSE (editorRuntime.dispatchAutomaticApply (
        [&]
        {
            auto request = automaticApplyRequest;
            ++request.frameRevision;
            return request;
        }(), session, &model.undo).ok());
    const auto& automaticTransition = automaticCommand.dispatch.transition;
    REQUIRE (automaticTransition.ok());
    REQUIRE (automaticTransition.accepted);
    CHECK (automaticTransition.stateChanged);
    const auto automaticFrame = automaticTransition.frame;
    REQUIRE (automaticFrame.ok());
    REQUIRE (automaticFrame.revision != editorFrame.revision);
    CHECK_FALSE (vocal_editor_workflow::dispatchAutomaticApply (
        automaticFrame, automaticApplyRequest, session, &model.undo).ok());
    const auto repeatedAutomaticRequest =
        vocal_editor_workflow::requestForAutomaticApply (
            automaticFrame, applyOptions);
    REQUIRE (repeatedAutomaticRequest.enabled());
    const auto repeatedAutomaticCommand =
        editorRuntime.executeAutomaticApply (
            applyOptions, session, &model.undo);
    REQUIRE (repeatedAutomaticCommand.ok());
    CHECK (repeatedAutomaticCommand.request.frameRevision
           == automaticFrame.revision);
    const auto& repeatedAutomatic =
        repeatedAutomaticCommand.dispatch.workflow;
    REQUIRE (repeatedAutomatic.ok());
    CHECK (repeatedAutomatic.accepted);
    CHECK_FALSE (repeatedAutomatic.changed);
    CHECK (repeatedAutomatic.correction.changedNotes == 0);
    const auto& repeatedAutomaticTransition =
        repeatedAutomaticCommand.dispatch.transition;
    REQUIRE (repeatedAutomaticTransition.ok());
    REQUIRE (repeatedAutomaticTransition.accepted);
    CHECK_FALSE (repeatedAutomaticTransition.stateChanged);
    REQUIRE (model.undo.undo());
    REQUIRE (editorRuntime.synchronize (session).ok());
    CHECK (editorState.frame().revision == editorFrame.revision);
    CHECK (clip.toXmlString() == beforeAutomaticApply);
    auto invalidApplyOptions = applyOptions;
    invalidApplyOptions.minimumConfidence = 2.0f;
    const auto beforeInvalidAutomaticFrame = editorState.frame();
    const auto beforeInvalidAutomaticUndo = model.undo.getUndoDescription();
    const auto invalidAutomaticCommand =
        editorRuntime.executeAutomaticApply (
            invalidApplyOptions, session, &model.undo);
    CHECK_FALSE (invalidAutomaticCommand.ok());
    CHECK_FALSE (invalidAutomaticCommand.request.enabled());
    CHECK (invalidAutomaticCommand.request.invalid);
    CHECK_FALSE (invalidAutomaticCommand.dispatch.workflow.ok());
    CHECK_FALSE (invalidAutomaticCommand.dispatch.transition.ok());
    CHECK (editorState.frame().revision
           == beforeInvalidAutomaticFrame.revision);
    CHECK (clip.toXmlString() == beforeAutomaticApply);
    CHECK (model.undo.getUndoDescription()
           == beforeInvalidAutomaticUndo);
    auto nudge = vocal_editor_interaction::planKeyCommand (
        vocal_editor_interaction::KeyCommand::pitchUp,
        edit.noteId, { edit.noteId }, 1.0, 0.01);
    model.undo.clearUndoHistory();
    model.undo.beginNewTransaction ("Drag vocal note pitch");
    vocal_editor_interaction::ContinuousDrag pitchDrag;
    auto dragResult = session.applyEditorDragUpdate (
        pitchDrag, nudge,
        { 0.5, vocal_project::PitchSnapMode::none, 0, 0 }, &model.undo);
    REQUIRE (dragResult.status
             == vocal_editor_interaction::DragUpdateStatus::change);
    REQUIRE (dragResult.command.accepted);
    nudge.deltaSemitones = 2.0;
    dragResult = session.applyEditorDragUpdate (
        pitchDrag, nudge,
        { 0.5, vocal_project::PitchSnapMode::none, 0, 0 }, &model.undo);
    REQUIRE (dragResult.command.accepted);
    CHECK (dragResult.command.changed);
    const auto repeatedDrag = session.applyEditorDragUpdate (
        pitchDrag, nudge,
        { 0.5, vocal_project::PitchSnapMode::none, 0, 0 }, &model.undo);
    CHECK (repeatedDrag.status
           == vocal_editor_interaction::DragUpdateStatus::noChange);
    auto nudgedEdits = vocal_project::clipEdits (clip, status.fingerprint);
    REQUIRE (nudgedEdits.edits.size() == 1);
    CHECK (nudgedEdits.edits.front().targetMidi
           == Approx (edit.targetMidi + 2.0f));
    REQUIRE (model.undo.undo());
    nudgedEdits = vocal_project::clipEdits (clip, status.fingerprint);
    REQUIRE (nudgedEdits.edits.size() == 1);
    CHECK (nudgedEdits.edits.front().targetMidi == Approx (edit.targetMidi));
    dsp::vocal::RenderPlanOptions manual;
    manual.automaticEditing = false;
    const auto rendered = session.renderWindow (audio, sampleRate, 0.0, manual);
    const auto repeated = session.renderWindow (audio, sampleRate, 0.0, manual);
    REQUIRE (rendered.rendered);
    REQUIRE (repeated.rendered);
    CHECK (rendered.audio.getNumChannels() == audio.getNumChannels());
    CHECK (rendered.audio.getNumSamples() == audio.getNumSamples());
    float editDifference = 0.0f, repeatDifference = 0.0f;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        {
            editDifference = std::max (editDifference, std::abs (
                rendered.audio.getSample (channel, sample)
                    - audio.getSample (channel, sample)));
            repeatDifference = std::max (repeatDifference, std::abs (
                rendered.audio.getSample (channel, sample)
                    - repeated.audio.getSample (channel, sample)));
        }
    CHECK (editDifference > 1.0e-4f);
    CHECK (repeatDifference < 1.0e-7f);
    const auto beforeAutomaticPreview = clip.createXml()->toString();
    const auto automaticPreview = session.previewAutomatic (
        audio, sampleRate, 0.0);
    REQUIRE (automaticPreview.ok());
    CHECK (clip.createXml()->toString() == beforeAutomaticPreview);
    const auto beforeRuntimeAuditionFrame = editorState.frame();
    const auto beforeRuntimeAuditionUndo = model.undo.getUndoDescription();
    const auto runtimeAudition = editorRuntime.auditionAutomatic (
        audio, sampleRate, session);
    const auto repeatedRuntimeAudition = editorRuntime.auditionAutomatic (
        audio, sampleRate, session);
    REQUIRE (runtimeAudition.ok());
    REQUIRE (repeatedRuntimeAudition.ok());
    const auto& auditionRequest = runtimeAudition.request;
    REQUIRE (auditionRequest.enabled());
    CHECK (auditionRequest.frameRevision
           == beforeRuntimeAuditionFrame.revision);
    const auto& workflowAudition = runtimeAudition.audition;
    const auto& repeatedWorkflowAudition =
        repeatedRuntimeAudition.audition;
    REQUIRE (workflowAudition.ok());
    REQUIRE (workflowAudition.accepted);
    REQUIRE (repeatedWorkflowAudition.accepted);
    CHECK (clip.createXml()->toString() == beforeAutomaticPreview);
    CHECK (editorState.frame().revision
           == beforeRuntimeAuditionFrame.revision);
    CHECK (model.undo.getUndoDescription()
           == beforeRuntimeAuditionUndo);
    REQUIRE (workflowAudition.preview.render.audio.getNumChannels()
             == repeatedWorkflowAudition.preview.render.audio.getNumChannels());
    REQUIRE (workflowAudition.preview.render.audio.getNumSamples()
             == repeatedWorkflowAudition.preview.render.audio.getNumSamples());
    float workflowAuditionDifference = 0.0f;
    for (int channel = 0;
         channel < workflowAudition.preview.render.audio.getNumChannels(); ++channel)
        for (int sample = 0;
             sample < workflowAudition.preview.render.audio.getNumSamples(); ++sample)
            workflowAuditionDifference = std::max (
                workflowAuditionDifference, std::abs (
                    workflowAudition.preview.render.audio.getSample (channel, sample)
                    - repeatedWorkflowAudition.preview.render.audio.getSample (
                        channel, sample)));
    CHECK (workflowAuditionDifference < 1.0e-7f);
    const auto nearRateRuntimeAudition = editorRuntime.auditionAutomatic (
        audio,
        std::nextafter (
            sampleRate, std::numeric_limits<double>::infinity()),
        session);
    CHECK_FALSE (nearRateRuntimeAudition.ok());
    CHECK (nearRateRuntimeAudition.request.enabled());
    CHECK (nearRateRuntimeAudition.audition.invalid);
    CHECK (nearRateRuntimeAudition.audition.error
           == "Automatic vocal audition audio does not match its editor window.");
    CHECK (std::equal (
        nearRateRuntimeAudition.audition.preview.render.audio
            .getReadPointer (0),
        nearRateRuntimeAudition.audition.preview.render.audio
            .getReadPointer (0) + audio.getNumSamples(),
        audio.getReadPointer (0)));
    CHECK (editorState.frame().revision
           == beforeRuntimeAuditionFrame.revision);
    CHECK (clip.createXml()->toString() == beforeAutomaticPreview);
    juce::AudioBuffer<float> shortAuditionAudio (
        audio.getNumChannels(), audio.getNumSamples() / 2);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        shortAuditionAudio.copyFrom (
            channel, 0, audio, channel, 0,
            shortAuditionAudio.getNumSamples());
    const auto mismatchedRuntimeAudition = editorRuntime.auditionAutomatic (
        shortAuditionAudio, sampleRate, session);
    CHECK_FALSE (mismatchedRuntimeAudition.ok());
    CHECK (mismatchedRuntimeAudition.request.enabled());
    CHECK_FALSE (mismatchedRuntimeAudition.audition.ok());
    CHECK (mismatchedRuntimeAudition.audition.preview.correction.blocked);
    CHECK (mismatchedRuntimeAudition.audition.preview.render.audio
               .getNumSamples() == shortAuditionAudio.getNumSamples());
    CHECK (editorState.frame().revision
           == beforeRuntimeAuditionFrame.revision);
    CHECK (clip.createXml()->toString() == beforeAutomaticPreview);
    juce::AudioBuffer<float> wrongRateAuditionAudio (
        audio.getNumChannels(), 22050);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        wrongRateAuditionAudio.copyFrom (
            channel, 0, audio, channel, 0,
            wrongRateAuditionAudio.getNumSamples());
    const auto wrongRateRuntimeAudition = editorRuntime.auditionAutomatic (
        wrongRateAuditionAudio, 44100.0, session);
    CHECK_FALSE (wrongRateRuntimeAudition.ok());
    CHECK (wrongRateRuntimeAudition.request.enabled());
    CHECK (wrongRateRuntimeAudition.audition.preview.correction.blocked);
    CHECK (wrongRateRuntimeAudition.audition.preview.render.audio
               .getNumSamples() == wrongRateAuditionAudio.getNumSamples());
    const auto invalidRuntimeAudition = editorRuntime.auditionAutomatic (
        audio, 0.0, session);
    CHECK_FALSE (invalidRuntimeAudition.ok());
    CHECK_FALSE (invalidRuntimeAudition.audition.ok());
    CHECK (invalidRuntimeAudition.audition.preview.correction.blocked);
    CHECK (invalidRuntimeAudition.audition.preview.render.audio.getNumChannels()
           == audio.getNumChannels());
    CHECK (invalidRuntimeAudition.audition.preview.render.audio.getNumSamples()
           == audio.getNumSamples());
    float invalidAuditionDifference = 0.0f;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        for (int sample = 0; sample < audio.getNumSamples(); ++sample)
            invalidAuditionDifference = std::max (
                invalidAuditionDifference, std::abs (
                    invalidRuntimeAudition.audition.preview.render.audio
                        .getSample (channel, sample)
                    - audio.getSample (channel, sample)));
    CHECK (invalidAuditionDifference < 1.0e-7f);
    CHECK (clip.createXml()->toString() == beforeAutomaticPreview);
    CHECK (editorState.frame().revision
           == beforeRuntimeAuditionFrame.revision);
    CHECK (model.undo.getUndoDescription()
           == beforeRuntimeAuditionUndo);

    source.removeChild (cachedTree, nullptr);
    VocalEditorSession coordinatorCached (coordinator);
    const auto memoryHit = coordinatorCached.begin (source, clip, audio, sampleRate);
    REQUIRE (memoryHit.state == VocalEditorSession::State::ready);
    CHECK (memoryHit.fromCoordinatorCache);
    CHECK_FALSE (memoryHit.fromProjectCache);
    REQUIRE (source.getChildWithName (ids::VocalAnalysis).isValid());

    VocalEditorSession projectCached (coordinator);
    const auto projectHit = projectCached.begin (source, clip, audio, sampleRate);
    REQUIRE (projectHit.state == VocalEditorSession::State::ready);
    CHECK (projectHit.fromProjectCache);
    CHECK_FALSE (projectHit.ticket.isValid());
    CHECK (projectHit.canEdit());
    const auto beforeCurrentDiscard = clip.createXml()->toString();
    CHECK_FALSE (vocal_project::discardStaleClipVocalEditing (
        clip, projectHit.fingerprint, nullptr));
    CHECK (clip.createXml()->toString() == beforeCurrentDiscard);

    juce::AudioBuffer<float> changedAudio;
    changedAudio.makeCopyOf (audio);
    changedAudio.setSample (0, 100, changedAudio.getSample (0, 100) + 0.001f);
    VocalEditorSession changedSession (coordinator);
    auto changed = changedSession.begin (source, clip, changedAudio, sampleRate);
    REQUIRE (changed.ticket.isValid());
    if (changed.state != VocalEditorSession::State::ready)
    {
        REQUIRE (coordinator.waitUntilFinished (changed.ticket, 5000));
        changed = changedSession.poll();
    }
    REQUIRE (changed.state == VocalEditorSession::State::ready);
    CHECK (changed.fingerprint != projectHit.fingerprint);
    CHECK (changed.clipStateStale);
    CHECK_FALSE (changed.canEdit());
    const auto copiedWrongClipEdits =
        clip.getChildWithName (ids::VocalPitchEdits).createCopy();
    REQUIRE (copiedWrongClipEdits.isValid());
    sameAudioClip.addChild (copiedWrongClipEdits, -1, nullptr);
    VocalEditorSession wrongClipRecoverySession (coordinator);
    auto wrongClipRecoveryStatus = wrongClipRecoverySession.begin (
        source, sameAudioClip, changedAudio, sampleRate);
    if (wrongClipRecoveryStatus.state != VocalEditorSession::State::ready)
    {
        REQUIRE (wrongClipRecoveryStatus.ticket.isValid());
        REQUIRE (coordinator.waitUntilFinished (
            wrongClipRecoveryStatus.ticket, 5000));
        wrongClipRecoveryStatus = wrongClipRecoverySession.poll();
    }
    REQUIRE (wrongClipRecoveryStatus.state
             == VocalEditorSession::State::ready);
    CHECK (wrongClipRecoveryStatus.clipStateStale);
    const auto wrongClipRecoveryRequest =
        vocal_editor_workflow::requestForStaleRecovery (
            wrongClipRecoverySession);
    REQUIRE (wrongClipRecoveryRequest.enabled());
    const auto beforeWrongClipRecoveryXml = sameAudioClip.toXmlString();
    const auto beforeWrongClipRecoveryUndo = model.undo.getUndoDescription();
    const auto wrongClipRecovery = editorRuntime.executeStaleRecovery (
        wrongClipRecoverySession, &model.undo);
    CHECK_FALSE (wrongClipRecovery.ok());
    CHECK (wrongClipRecovery.request.enabled());
    CHECK_FALSE (wrongClipRecovery.workflow.ok());
    CHECK (sameAudioClip.toXmlString() == beforeWrongClipRecoveryXml);
    CHECK (model.undo.getUndoDescription()
           == beforeWrongClipRecoveryUndo);
    CHECK (editorState.fingerprint() == status.fingerprint);

    vocal_editor_runtime::Runtime coldRecoveryRuntime (
        0.0, 0.5, editorViewport, { edit.noteId }, edit.noteId,
        workflowOptions);
    const auto coldRecoveryInitialization =
        coldRecoveryRuntime.initialize (wrongClipRecoverySession);
    CHECK_FALSE (coldRecoveryInitialization.ok());
    CHECK (coldRecoveryRuntime.state().frame().revision == 0);
    CHECK (wrongClipRecoverySession.snapshot().clipStateStale);
    juce::UndoManager coldRecoveryUndo;
    const auto beforePreparedRecoveryXml = sameAudioClip.toXmlString();
    CHECK_FALSE (coldRecoveryRuntime.initialize (sameAudioSession).ok());
    CHECK (coldRecoveryRuntime.state().frame().revision == 0);
    CHECK_FALSE (coldRecoveryRuntime.executeStaleRecovery (
        sameAudioSession, &coldRecoveryUndo).ok());
    CHECK (sameAudioClip.toXmlString() == beforePreparedRecoveryXml);
    CHECK (coldRecoveryUndo.getUndoDescription().isEmpty());
    const auto coldRecovery = coldRecoveryRuntime.executeStaleRecovery (
        wrongClipRecoverySession, &coldRecoveryUndo);
    REQUIRE (coldRecovery.ok());
    REQUIRE (coldRecovery.workflow.accepted);
    REQUIRE (coldRecovery.transition.ok());
    REQUIRE (coldRecovery.transition.accepted);
    CHECK (coldRecovery.transition.stateChanged);
    CHECK (coldRecoveryRuntime.state().frame().revision != 0);
    CHECK (coldRecoveryRuntime.state().selectedNoteIds().empty());
    CHECK (coldRecoveryRuntime.state().focusedNoteId() == 0);
    CHECK (wrongClipRecoverySession.snapshot().canEdit());
    CHECK_FALSE (
        sameAudioClip.getChildWithName (ids::VocalPitchEdits).isValid());
    CHECK_FALSE (coldRecoveryUndo.getUndoDescription().isEmpty());
    CHECK (model.undo.getUndoDescription()
           == beforeWrongClipRecoveryUndo);
    const auto coldRecoveryUndoResult = coldRecoveryRuntime.undo (
        coldRecoveryUndo, wrongClipRecoverySession);
    REQUIRE (coldRecoveryUndoResult.ok());
    CHECK (coldRecoveryUndoResult.historyChanged);
    CHECK (coldRecoveryUndoResult.refreshDeferred);
    CHECK (wrongClipRecoverySession.revalidate().clipStateStale);
    const auto coldRecoveryRedoResult = coldRecoveryRuntime.redo (
        coldRecoveryUndo, wrongClipRecoverySession);
    REQUIRE (coldRecoveryRedoResult.ok());
    CHECK (coldRecoveryRedoResult.historyChanged);
    CHECK_FALSE (coldRecoveryRedoResult.refreshDeferred);
    CHECK (coldRecoveryRedoResult.transition.ok());
    CHECK (wrongClipRecoverySession.revalidate().canEdit());
    CHECK (coldRecoveryRuntime.state().selectedNoteIds().empty());

    const auto oldEditorStateRevision = editorState.frame().revision;
    const auto oldEditorStateFingerprint = editorState.fingerprint();
    CHECK (oldEditorStateFingerprint == status.fingerprint);
    CHECK_FALSE (editorRuntime.synchronize (changedSession).ok());
    CHECK (editorState.frame().revision == oldEditorStateRevision);
    CHECK (editorState.fingerprint() == oldEditorStateFingerprint);
    CHECK (editorState.selectedNoteIds()
           == std::vector<int> { edit.noteId });
    CHECK (changedSession.resolveWindow (0.0, 0.5).stale);
    CHECK_FALSE (changedSession.editorLayout (
        0.0, 0.5, editorViewport).ok());
    CHECK_FALSE (changedSession.editorInspector (
        0.0, 0.5, { edit.noteId }).ok());
    CHECK_FALSE (changedSession.editorSnapshot (
        0.0, 0.5, editorViewport, { edit.noteId }).ok());
    CHECK_FALSE (changedSession.editorFrame (
        0.0, 0.5, editorViewport, { edit.noteId }, edit.noteId).ok());
    CHECK_FALSE (changedSession.applyEditorControls (
        { edit.noteId }, inspectorPatch, nullptr).accepted);
    CHECK_FALSE (changedSession.resetEditorSelection (
        { edit.noteId }, nullptr).accepted);
    CHECK_FALSE (changedSession.setEditorBypassed (true, nullptr).accepted);
    CHECK (changedSession.applyAutomatic ({}, nullptr).blocked);
    const auto beforeStaleIntent = clip.createXml()->toString();
    vocal_editor_interaction::ContinuousDrag staleDrag;
    const auto staleDragResult = changedSession.applyEditorDragUpdate (
        staleDrag, nudge,
        { 0.5, vocal_project::PitchSnapMode::none, 0, 0 }, nullptr);
    CHECK (staleDragResult.status
           == vocal_editor_interaction::DragUpdateStatus::change);
    CHECK_FALSE (staleDragResult.command.accepted);
    CHECK_FALSE (staleDrag.active());
    CHECK (clip.createXml()->toString() == beforeStaleIntent);
    const auto staleRender = changedSession.renderWindow (
        changedAudio, sampleRate, 0.0, manual);
    CHECK_FALSE (staleRender.rendered);
    CHECK (staleRender.plan.invalidAnalysis);
    const auto stalePreview = changedSession.previewAutomatic (
        changedAudio, sampleRate, 0.0);
    CHECK_FALSE (stalePreview.ok());
    CHECK (stalePreview.correction.blocked);
    const auto staleWorkflowAudition =
        vocal_editor_workflow::renderAutomaticAudition (
            editorFrame, auditionRequest, changedSession,
            changedAudio, sampleRate, 0.0);
    REQUIRE (staleWorkflowAudition.ok());
    CHECK_FALSE (staleWorkflowAudition.accepted);
    CHECK (staleWorkflowAudition.preview.correction.blocked);
    CHECK (staleWorkflowAudition.preview.render.audio.getNumSamples()
           == changedAudio.getNumSamples());

    const auto recoveryRequest =
        vocal_editor_workflow::requestForStaleRecovery (changedSession);
    REQUIRE (recoveryRequest.enabled());
    CHECK (recoveryRequest.recoveryRevision
           == changedSession.recoveryRevision());
    CHECK (recoveryRequest.label.find ("replaced vocal audio")
           != std::string::npos);
    auto forgedRecovery = recoveryRequest;
    ++forgedRecovery.recoveryRevision;
    CHECK_FALSE (vocal_editor_workflow::dispatchStaleRecovery (
        forgedRecovery, changedSession, nullptr).ok());
    auto staleEditSet = clip.getChildWithName (ids::VocalPitchEdits);
    REQUIRE (staleEditSet.isValid());
    REQUIRE (staleEditSet.getNumChildren() > 0);
    auto staleNoteEdit = staleEditSet.getChild (0);
    const auto priorStaleTarget = staleNoteEdit.getProperty (ids::targetMidi);
    staleNoteEdit.setProperty (
        ids::targetMidi, (double) priorStaleTarget + 0.125, nullptr);
    const auto changedPayloadRecovery =
        vocal_editor_workflow::dispatchStaleRecovery (
            recoveryRequest, changedSession, nullptr);
    REQUIRE_FALSE (changedPayloadRecovery.ok());
    CHECK (changedPayloadRecovery.error.find ("another clip state")
           != std::string::npos);
    staleNoteEdit.setProperty (ids::targetMidi, priorStaleTarget, nullptr);
    CHECK (changedSession.recoveryRevision()
           == recoveryRequest.recoveryRevision);

    vocal_editor_pointer::Gesture recoveryGuardPointer;
    const auto recoveryGuardBegin = recoveryGuardPointer.begin (
        editorState.frame(), liveX, liveY);
    REQUIRE (recoveryGuardBegin.ok());
    const auto recoveryGuardDispatch = editorRuntime.dispatchPointerBegin (
        recoveryGuardBegin, session);
    REQUIRE (recoveryGuardDispatch.ok());
    REQUIRE (recoveryGuardDispatch.liveLeaseStarted);
    const auto beforeGuardedRecovery = clip.createXml()->toString();
    const auto beforeGuardedRecoveryUndo = model.undo.getUndoDescription();
    const auto guardedRecovery = editorRuntime.executeStaleRecovery (
        changedSession, &model.undo);
    CHECK_FALSE (guardedRecovery.ok());
    CHECK (guardedRecovery.request.enabled());
    CHECK_FALSE (guardedRecovery.workflow.ok());
    CHECK (editorState.liveGestureActive());
    CHECK (clip.createXml()->toString() == beforeGuardedRecovery);
    CHECK (model.undo.getUndoDescription()
           == beforeGuardedRecoveryUndo);
    REQUIRE (editorRuntime.cancelPointer (session).ok());
    CHECK_FALSE (editorState.liveGestureActive());
    recoveryGuardPointer.cancel();

    model.undo.clearUndoHistory();
    const auto runtimeRecovery = editorRuntime.executeStaleRecovery (
        changedSession, &model.undo);
    REQUIRE (runtimeRecovery.ok());
    CHECK (runtimeRecovery.request.recoveryRevision
           == recoveryRequest.recoveryRevision);
    CHECK (model.undo.getUndoDescription()
           == juce::String (runtimeRecovery.request.label));
    const auto& recovered = runtimeRecovery.workflow;
    REQUIRE (recovered.ok());
    REQUIRE (recovered.accepted);
    CHECK (recovered.changed);
    CHECK (recovered.frameNeedsRefresh);
    CHECK (changedSession.snapshot().canEdit());
    CHECK_FALSE (clip.getChildWithName (ids::VocalPitchEdits).isValid());
    REQUIRE (changedSession.resolveWindow (0.0, 0.5).ok());
    const auto& adoptedSource = runtimeRecovery.transition;
    REQUIRE (adoptedSource.ok());
    REQUIRE (adoptedSource.accepted);
    CHECK (adoptedSource.stateChanged);
    CHECK (editorState.fingerprint() == changed.fingerprint);
    CHECK (editorState.fingerprint() != oldEditorStateFingerprint);
    CHECK (editorState.selectedNoteIds().empty());
    CHECK (editorState.focusedNoteId() == 0);
    CHECK_FALSE (editorRuntime.dispatchRecovery (
        recoveryRequest, changedSession, &model.undo).ok());
    const auto disabledRecovery =
        vocal_editor_workflow::requestForStaleRecovery (changedSession);
    CHECK_FALSE (disabledRecovery.enabled());
    CHECK_FALSE (disabledRecovery.disabledReason.empty());
    const auto beforeDisabledRecoveryUndo =
        model.undo.getUndoDescription();
    const auto disabledRuntimeRecovery =
        editorRuntime.executeStaleRecovery (
            changedSession, &model.undo);
    CHECK_FALSE (disabledRuntimeRecovery.ok());
    CHECK_FALSE (disabledRuntimeRecovery.request.enabled());
    CHECK_FALSE (disabledRuntimeRecovery.workflow.ok());
    CHECK_FALSE (disabledRuntimeRecovery.transition.ok());
    CHECK (model.undo.getUndoDescription()
           == beforeDisabledRecoveryUndo);
    const auto recoveryUndo = editorRuntime.undo (
        model.undo, changedSession);
    REQUIRE (recoveryUndo.ok());
    CHECK (recoveryUndo.historyChanged);
    CHECK (recoveryUndo.refreshDeferred);
    CHECK_FALSE (recoveryUndo.transition.ok());
    changed = changedSession.revalidate();
    CHECK (changed.clipStateStale);
    CHECK_FALSE (changed.canEdit());
    const auto adoptedRevision = editorState.frame().revision;
    CHECK_FALSE (editorRuntime.synchronize (changedSession).ok());
    CHECK (editorState.frame().revision == adoptedRevision);
    CHECK (editorState.fingerprint() == changed.fingerprint);
    const auto recoveryRedo = editorRuntime.redo (
        model.undo, changedSession);
    REQUIRE (recoveryRedo.ok());
    CHECK (recoveryRedo.historyChanged);
    CHECK (recoveryRedo.redo);
    CHECK_FALSE (recoveryRedo.refreshDeferred);
    REQUIRE (recoveryRedo.transition.ok());
    CHECK (changedSession.revalidate().canEdit());
    CHECK (editorState.selectedNoteIds().empty());
    const auto selectRecoveredNote = editorRuntime.execute (
        vocal_editor_keyboard::Command::navigateNext,
        changedSession, nullptr);
    REQUIRE (selectRecoveredNote.ok());
    REQUIRE_FALSE (editorState.selectedNoteIds().empty());
    const auto beforeWrongSessionFrame = editorState.frame();
    const auto beforeWrongSessionXml = clip.toXmlString();
    const auto beforeWrongSessionUndo = model.undo.getUndoDescription();
    const auto wrongSessionCommand = editorRuntime.execute (
        vocal_editor_keyboard::Command::pitchUp,
        session, &model.undo, 0.5, 0.01);
    CHECK_FALSE (wrongSessionCommand.ok());
    CHECK (wrongSessionCommand.request.enabled());
    CHECK_FALSE (wrongSessionCommand.dispatch.workflow.ok());
    const auto wrongSessionViewport = editorRuntime.panViewport (
        0.0, 40.0, session);
    CHECK_FALSE (wrongSessionViewport.ok());
    CHECK (wrongSessionViewport.request.enabled());
    CHECK_FALSE (wrongSessionViewport.dispatch.viewport.ok());
    const auto wrongSessionAudition = editorRuntime.auditionAutomatic (
        changedAudio, sampleRate, session);
    CHECK_FALSE (wrongSessionAudition.ok());
    CHECK_FALSE (wrongSessionAudition.audition.ok());
    const auto wrongSessionUndo = editorRuntime.undo (
        model.undo, session);
    CHECK_FALSE (wrongSessionUndo.ok());
    CHECK_FALSE (wrongSessionUndo.historyChanged);
    CHECK (editorState.frame().revision
           == beforeWrongSessionFrame.revision);
    CHECK (clip.toXmlString() == beforeWrongSessionXml);
    CHECK (model.undo.getUndoDescription()
           == beforeWrongSessionUndo);
    const auto wrongSessionSynchronize =
        editorRuntime.synchronize (session);
    CHECK_FALSE (wrongSessionSynchronize.ok());
    const auto wrongSessionInitialize = editorRuntime.initialize (session);
    CHECK_FALSE (wrongSessionInitialize.ok());
    CHECK (editorState.frame().revision
           == beforeWrongSessionFrame.revision);
    CHECK (editorState.fingerprint() == changed.fingerprint);
    CHECK (clip.toXmlString() == beforeWrongSessionXml);
}

TEST_CASE ("Vocal editor lifecycle owns analysis, cold recovery and teardown",
           "[model][vocal-pitch][background]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-lifecycle.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (
        track, sourceId, 0.0, 0.5, "Lifecycle vocal");
    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> audio (2, 24000);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
    {
        const float value = 0.18f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0
                * sample / sampleRate);
        audio.setSample (0, sample, value);
        audio.setSample (1, sample, value * 0.8f);
    }

    VocalAnalysisCoordinator coordinator (2);
    vocal_editor_lifecycle::Configuration configuration;
    configuration.sourceLengthSeconds = 0.5;
    configuration.viewport = {
        0.0, 0.5, 48.0f, 84.0f, 800.0, 360.0
    };
    configuration.workflowOptions.commands = {
        0.5, vocal_project::PitchSnapMode::none, 0, 0
    };
    configuration.workflowOptions.viewport = {
        0.0, 0.5, 0.0f, 127.0f, 0.05, 6.0f
    };

    static_assert (vocal_editor_lifecycle::productionRegistrationEnabled);
    vocal_editor_lifecycle::Lifecycle lifecycle (
        coordinator, configuration);
    static_assert (std::is_same_v<
        decltype (lifecycle.runtime()),
        const vocal_editor_runtime::Runtime*>);
    static_assert (std::is_same_v<
        decltype (lifecycle.session()),
        const VocalEditorSession&>);
    const auto initiallyClosed = lifecycle.snapshot();
    CHECK (initiallyClosed.state
           == vocal_editor_lifecycle::State::closed);
    CHECK (initiallyClosed.session.state == VocalEditorSession::State::idle);
    CHECK_FALSE (initiallyClosed.canDispatch());
    CHECK_FALSE (initiallyClosed.canRecover());
    CHECK_FALSE (initiallyClosed.canRedoRecovery());
    CHECK (lifecycle.runtime() == nullptr);

    auto invalidConfiguration = configuration;
    invalidConfiguration.workflowOptions.fitTimePaddingSeconds = -1.0;
    vocal_editor_lifecycle::Lifecycle invalidLifecycle (
        coordinator, invalidConfiguration);
    const auto beforeInvalidConfigurationSource = source.toXmlString();
    const auto beforeInvalidConfigurationClip = clip.toXmlString();
    const auto invalidConfigurationOpen = invalidLifecycle.open (
        source, clip, audio, sampleRate);
    CHECK (invalidConfigurationOpen.state
           == vocal_editor_lifecycle::State::failed);
    CHECK (invalidConfigurationOpen.session.state
           == VocalEditorSession::State::idle);
    CHECK_FALSE (invalidConfigurationOpen.session.ticket.isValid());
    CHECK_FALSE (invalidConfigurationOpen.error.empty());
    CHECK_FALSE (invalidConfigurationOpen.canDispatch());
    CHECK (invalidLifecycle.runtime() == nullptr);
    CHECK (source.toXmlString() == beforeInvalidConfigurationSource);
    CHECK (clip.toXmlString() == beforeInvalidConfigurationClip);
    CHECK_FALSE (
        source.getChildWithName (ids::VocalAnalysis).isValid());
    CHECK (invalidLifecycle.poll().state
           == vocal_editor_lifecycle::State::failed);
    REQUIRE (invalidLifecycle.close());
    CHECK (invalidLifecycle.session().snapshot().state
           == VocalEditorSession::State::idle);

    const std::vector<std::pair<std::vector<int>, int>>
        malformedInitialSelections {
            { { 2, 1 }, 1 },
            { { 1, 1 }, 1 },
            { { 0 }, 0 },
            { { 1 }, 0 },
            { {}, 1 }
        };
    for (const auto& [selectedNoteIds, focusedNoteId]
         : malformedInitialSelections)
    {
        auto malformedConfiguration = configuration;
        malformedConfiguration.selectedNoteIds = selectedNoteIds;
        malformedConfiguration.focusedNoteId = focusedNoteId;
        vocal_editor_lifecycle::Lifecycle malformedLifecycle (
            coordinator, malformedConfiguration);
        const auto malformedOpen = malformedLifecycle.open (
            source, clip, audio, sampleRate);
        CHECK (malformedOpen.state
               == vocal_editor_lifecycle::State::failed);
        CHECK (malformedOpen.session.state
               == VocalEditorSession::State::idle);
        CHECK_FALSE (malformedOpen.session.ticket.isValid());
        CHECK_FALSE (malformedOpen.canDispatch());
        CHECK (malformedLifecycle.runtime() == nullptr);
        CHECK (coordinator.cachedEntryCount() == 0);
        CHECK_FALSE (
            source.getChildWithName (ids::VocalAnalysis).isValid());
        REQUIRE (malformedLifecycle.close());
    }

    auto overflowingWindowConfiguration = configuration;
    overflowingWindowConfiguration.sourceStartSeconds = 0.4;
    overflowingWindowConfiguration.sourceLengthSeconds = 0.2;
    vocal_editor_lifecycle::Lifecycle overflowingWindowLifecycle (
        coordinator, overflowingWindowConfiguration);
    const auto overflowingWindowOpen = overflowingWindowLifecycle.open (
        source, clip, audio, sampleRate);
    CHECK (overflowingWindowOpen.state
           == vocal_editor_lifecycle::State::failed);
    CHECK (overflowingWindowOpen.session.state
           == VocalEditorSession::State::idle);
    CHECK_FALSE (overflowingWindowOpen.session.ticket.isValid());
    CHECK_FALSE (overflowingWindowOpen.error.empty());
    CHECK (overflowingWindowLifecycle.runtime() == nullptr);
    CHECK (coordinator.cachedEntryCount() == 0);
    CHECK_FALSE (source.getChildWithName (ids::VocalAnalysis).isValid());
    REQUIRE (overflowingWindowLifecycle.close());

    const auto failed = lifecycle.open ({}, clip, audio, sampleRate);
    CHECK (failed.state == vocal_editor_lifecycle::State::failed);
    CHECK (failed.session.state == VocalEditorSession::State::failed);
    CHECK_FALSE (failed.error.empty());
    CHECK_FALSE (failed.canDispatch());
    CHECK (lifecycle.runtime() == nullptr);
    CHECK (lifecycle.revalidate().state
           == vocal_editor_lifecycle::State::failed);
    CHECK_FALSE (lifecycle.recover (nullptr).ok());

    auto opening = lifecycle.open (source, clip, audio, sampleRate);
    REQUIRE ((opening.state == vocal_editor_lifecycle::State::analysing
              || opening.state == vocal_editor_lifecycle::State::ready));
    if (opening.state != vocal_editor_lifecycle::State::ready)
    {
        REQUIRE (opening.session.ticket.isValid());
        REQUIRE (coordinator.waitUntilFinished (
            opening.session.ticket, 5000));
        opening = lifecycle.poll();
    }
    REQUIRE (opening.state == vocal_editor_lifecycle::State::ready);
    REQUIRE (opening.session.analysis != nullptr);
    REQUIRE_FALSE (opening.session.analysis->notes.empty());
    CHECK (opening.canDispatch());
    CHECK_FALSE (opening.canRecover());
    REQUIRE (lifecycle.runtime() != nullptr);
    CHECK (opening.frameRevision
           == lifecycle.runtime()->state().frame().revision);
    CHECK (opening.frameRevision != 0);
    CHECK (lifecycle.poll().frameRevision == opening.frameRevision);
    const auto originalFingerprint = opening.session.fingerprint;
    const int noteId = opening.session.analysis->notes.front().id;

    auto obsoleteSelectionConfiguration = configuration;
    obsoleteSelectionConfiguration.selectedNoteIds = { 999999 };
    obsoleteSelectionConfiguration.focusedNoteId = 999999;
    vocal_editor_lifecycle::Lifecycle obsoleteSelectionLifecycle (
        coordinator, obsoleteSelectionConfiguration);
    const auto obsoleteSelectionOpen = obsoleteSelectionLifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (obsoleteSelectionOpen.state
             == vocal_editor_lifecycle::State::ready);
    CHECK (obsoleteSelectionOpen.session.fromProjectCache);
    CHECK (obsoleteSelectionOpen.canDispatch());
    REQUIRE (obsoleteSelectionLifecycle.runtime() != nullptr);
    CHECK (obsoleteSelectionLifecycle.runtime()->state().selectedNoteIds().empty());
    CHECK (obsoleteSelectionLifecycle.runtime()->state().focusedNoteId() == 0);
    REQUIRE (obsoleteSelectionLifecycle.close());
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);

    auto partialWindowConfiguration = configuration;
    partialWindowConfiguration.sourceStartSeconds = 0.25;
    partialWindowConfiguration.sourceLengthSeconds = 0.25;
    partialWindowConfiguration.viewport.endSeconds = 0.25;
    partialWindowConfiguration.workflowOptions.commands.clipDurationSeconds =
        0.25;
    partialWindowConfiguration.workflowOptions.viewport.endSeconds = 0.25;
    vocal_editor_lifecycle::Lifecycle partialWindowLifecycle (
        coordinator, partialWindowConfiguration);
    const auto partialWindowOpen = partialWindowLifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (partialWindowOpen.state
             == vocal_editor_lifecycle::State::ready);
    CHECK (partialWindowOpen.session.fromProjectCache);
    CHECK (partialWindowOpen.canDispatch());
    REQUIRE (partialWindowLifecycle.runtime() != nullptr);
    CHECK (partialWindowLifecycle.runtime()->state().sourceStartSeconds()
           == Approx (0.25));
    CHECK (partialWindowLifecycle.runtime()->state().sourceLengthSeconds()
           == Approx (0.25));
    REQUIRE (partialWindowLifecycle.close());
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);

    auto outsideViewportConfiguration = configuration;
    outsideViewportConfiguration.viewport.startSeconds = 10.0;
    outsideViewportConfiguration.viewport.endSeconds = 11.0;
    outsideViewportConfiguration.viewport.lowestMidi = -12.0f;
    outsideViewportConfiguration.viewport.highestMidi = 140.0f;
    vocal_editor_lifecycle::Lifecycle normalizedViewportLifecycle (
        coordinator, outsideViewportConfiguration);
    const auto normalizedViewportOpen = normalizedViewportLifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (normalizedViewportOpen.state
             == vocal_editor_lifecycle::State::ready);
    REQUIRE (normalizedViewportLifecycle.runtime() != nullptr);
    const auto& lifecycleViewport =
        normalizedViewportLifecycle.runtime()->state().viewport();
    CHECK (lifecycleViewport.startSeconds == Approx (0.0));
    CHECK (lifecycleViewport.endSeconds == Approx (0.5));
    CHECK (lifecycleViewport.lowestMidi == Approx (0.0f));
    CHECK (lifecycleViewport.highestMidi == Approx (127.0f));
    CHECK (normalizedViewportOpen.canDispatch());
    REQUIRE (normalizedViewportLifecycle.close());
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);

    const auto navigation = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::navigateNext, nullptr);
    REQUIRE (navigation.ok());
    REQUIRE (navigation.request.enabled());
    CHECK (navigation.dispatch.workflow.accepted);
    CHECK (navigation.dispatch.transition.stateChanged);
    REQUIRE (lifecycle.runtime() != nullptr);
    CHECK (lifecycle.runtime()->state().selectedNoteIds()
           == std::vector<int> { noteId });
    CHECK (lifecycle.runtime()->state().focusedNoteId() == noteId);
    const auto selectedFrameRevision =
        lifecycle.snapshot().frameRevision;
    CHECK (selectedFrameRevision != opening.frameRevision);

    vocal_project::NoteControlPatch inspectorPatch;
    inspectorPatch.drift = 0.75f;
    juce::UndoManager inspectorUndo;
    const auto inspectorControls = lifecycle.executeInspectorControls (
        inspectorPatch, &inspectorUndo);
    REQUIRE (inspectorControls.ok());
    REQUIRE (inspectorControls.request.enabled());
    CHECK (inspectorControls.request.noteIds
           == std::vector<int> { noteId });
    CHECK (inspectorControls.dispatch.workflow.accepted);
    CHECK (inspectorControls.dispatch.workflow.changed);
    CHECK (inspectorControls.dispatch.transition.stateChanged);
    CHECK_FALSE (inspectorUndo.getUndoDescription().isEmpty());
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    CHECK (lifecycle.session().editorInspector (
        0.0, 0.5, { noteId }).drift.value == Approx (0.75f));
    const auto inspectorUndone = lifecycle.undo (inspectorUndo);
    REQUIRE (inspectorUndone.ok());
    CHECK_FALSE (inspectorUndone.refreshDeferred);
    CHECK (lifecycle.session().editorInspector (
        0.0, 0.5, { noteId }).drift.value == Approx (1.0f));

    juce::UndoManager commandUndo;
    const auto pitchCommand = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::pitchUp, &commandUndo, 0.5, 0.01);
    REQUIRE (pitchCommand.ok());
    CHECK (pitchCommand.dispatch.workflow.accepted);
    CHECK (pitchCommand.dispatch.workflow.changed);
    CHECK (pitchCommand.dispatch.transition.stateChanged);
    CHECK_FALSE (commandUndo.getUndoDescription().isEmpty());
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    CHECK (lifecycle.snapshot().frameRevision != selectedFrameRevision);
    REQUIRE (vocal_project::clipEdits (
        clip, originalFingerprint).edits.size() == 1);
    const auto commandUndone = lifecycle.undo (commandUndo);
    REQUIRE (commandUndone.ok());
    CHECK (commandUndone.historyChanged);
    CHECK_FALSE (commandUndone.refreshDeferred);
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    CHECK (vocal_project::clipEdits (
        clip, originalFingerprint).edits.empty());

    vocal_project::NoteEdit externalEdit;
    externalEdit.noteId = noteId;
    externalEdit.useTarget = true;
    externalEdit.targetMidi =
        opening.session.analysis->notes.front().centerMidi + 1.0f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, originalFingerprint, externalEdit, nullptr));
    const auto beforeExternalCommandRevision =
        lifecycle.snapshot().frameRevision;
    juce::UndoManager externalCommandUndo;
    const auto externalCommand = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::pitchUp,
        &externalCommandUndo, 0.5, 0.01);
    REQUIRE (externalCommand.ok());
    CHECK (externalCommand.request.frameRevision
           != beforeExternalCommandRevision);
    CHECK (externalCommand.dispatch.workflow.changed);
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    auto externallyBasedEdits = vocal_project::clipEdits (
        clip, originalFingerprint);
    REQUIRE (externallyBasedEdits.edits.size() == 1);
    CHECK (externallyBasedEdits.edits.front().targetMidi
           == Approx (externalEdit.targetMidi + 0.5f));
    REQUIRE (lifecycle.undo (externalCommandUndo).ok());
    externallyBasedEdits = vocal_project::clipEdits (
        clip, originalFingerprint);
    REQUIRE (externallyBasedEdits.edits.size() == 1);
    CHECK (externallyBasedEdits.edits.front().targetMidi
           == Approx (externalEdit.targetMidi));
    REQUIRE (vocal_project::removeClipNoteEdit (
        clip, originalFingerprint, noteId, nullptr));
    CHECK (lifecycle.revalidate().state
           == vocal_editor_lifecycle::State::ready);
    CHECK (vocal_project::clipEdits (
        clip, originalFingerprint).edits.empty());

    vocal_project::AutomaticCorrectionOptions automaticOptions;
    automaticOptions.strength =
        vocal_project::AutomaticCorrectionStrength::conservative;
    const auto beforeLifecycleAuditionXml = clip.toXmlString();
    const auto beforeLifecycleAuditionRevision =
        lifecycle.snapshot().frameRevision;
    const auto lifecycleAudition = lifecycle.auditionAutomatic (
        audio, sampleRate, automaticOptions);
    REQUIRE (lifecycleAudition.ok());
    REQUIRE (lifecycleAudition.request.enabled());
    REQUIRE (lifecycleAudition.audition.accepted);
    CHECK (lifecycleAudition.audition.preview.render.audio.getNumChannels()
           == audio.getNumChannels());
    CHECK (lifecycleAudition.audition.preview.render.audio.getNumSamples()
           == audio.getNumSamples());
    CHECK (clip.toXmlString() == beforeLifecycleAuditionXml);
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleAuditionRevision);
    const auto nearRateLifecycleAudition = lifecycle.auditionAutomatic (
        audio,
        std::nextafter (
            sampleRate, std::numeric_limits<double>::infinity()),
        automaticOptions);
    CHECK_FALSE (nearRateLifecycleAudition.ok());
    CHECK (nearRateLifecycleAudition.request.enabled());
    CHECK (nearRateLifecycleAudition.audition.preview.correction.blocked);
    CHECK (std::equal (
        nearRateLifecycleAudition.audition.preview.render.audio
            .getReadPointer (0),
        nearRateLifecycleAudition.audition.preview.render.audio
            .getReadPointer (0) + audio.getNumSamples(),
        audio.getReadPointer (0)));
    CHECK (clip.toXmlString() == beforeLifecycleAuditionXml);
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleAuditionRevision);
    juce::AudioBuffer<float> wrongContentLifecycleAudition;
    wrongContentLifecycleAudition.makeCopyOf (audio);
    wrongContentLifecycleAudition.setSample (
        0, 100, wrongContentLifecycleAudition.getSample (0, 100) + 0.001f);
    const auto wrongContentAudition = lifecycle.auditionAutomatic (
        wrongContentLifecycleAudition, sampleRate, automaticOptions);
    CHECK_FALSE (wrongContentAudition.ok());
    CHECK (wrongContentAudition.request.enabled());
    CHECK (wrongContentAudition.audition.preview.correction.blocked);
    CHECK (wrongContentAudition.audition.preview.render.audio.getSample (0, 100)
           == Approx (wrongContentLifecycleAudition.getSample (0, 100)));
    CHECK (clip.toXmlString() == beforeLifecycleAuditionXml);
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleAuditionRevision);
    juce::AudioBuffer<float> shortLifecycleAudition (
        audio.getNumChannels(), audio.getNumSamples() / 2);
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        shortLifecycleAudition.copyFrom (
            channel, 0, audio, channel, 0,
            shortLifecycleAudition.getNumSamples());
    const auto mismatchedLifecycleAudition = lifecycle.auditionAutomatic (
        shortLifecycleAudition, sampleRate, automaticOptions);
    CHECK_FALSE (mismatchedLifecycleAudition.ok());
    CHECK (mismatchedLifecycleAudition.request.enabled());
    CHECK (mismatchedLifecycleAudition.audition.preview.correction.blocked);
    CHECK (mismatchedLifecycleAudition.audition.preview.render.audio
               .getNumSamples() == shortLifecycleAudition.getNumSamples());
    CHECK (clip.toXmlString() == beforeLifecycleAuditionXml);
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleAuditionRevision);
    const auto invalidLifecycleAudition = lifecycle.auditionAutomatic (
        audio, 0.0, automaticOptions);
    CHECK_FALSE (invalidLifecycleAudition.ok());
    CHECK (invalidLifecycleAudition.audition.preview.correction.blocked);
    CHECK (invalidLifecycleAudition.audition.preview.render.audio
               .getNumSamples() == audio.getNumSamples());
    CHECK (clip.toXmlString() == beforeLifecycleAuditionXml);

    juce::UndoManager automaticUndo;
    const auto automaticApplied = lifecycle.executeAutomaticApply (
        automaticOptions, &automaticUndo);
    REQUIRE (automaticApplied.ok());
    REQUIRE (automaticApplied.request.enabled());
    CHECK (automaticApplied.dispatch.workflow.accepted);
    CHECK (automaticApplied.dispatch.workflow.changed);
    CHECK (automaticApplied.dispatch.transition.stateChanged);
    CHECK_FALSE (automaticUndo.getUndoDescription().isEmpty());
    CHECK (clip.toXmlString() != beforeLifecycleAuditionXml);
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    const auto automaticUndone = lifecycle.undo (automaticUndo);
    REQUIRE (automaticUndone.ok());
    CHECK_FALSE (automaticUndone.refreshDeferred);
    CHECK (clip.toXmlString() == beforeLifecycleAuditionXml);

    const auto beforeLifecycleViewportXml = clip.toXmlString();
    const auto beforeLifecycleViewportRevision =
        lifecycle.snapshot().frameRevision;
    const auto lifecycleTimeZoom = lifecycle.zoomViewportTime (400.0, 2.0);
    REQUIRE (lifecycleTimeZoom.ok());
    CHECK (lifecycleTimeZoom.dispatch.viewport.changed);
    CHECK (lifecycleTimeZoom.dispatch.transition.stateChanged);
    CHECK (lifecycle.snapshot().frameRevision
           != beforeLifecycleViewportRevision);
    REQUIRE (lifecycle.zoomViewportTime (400.0, 0.5).ok());
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleViewportRevision);
    const auto lifecyclePitchZoom = lifecycle.zoomViewportPitch (
        180.0, 2.0);
    REQUIRE (lifecyclePitchZoom.ok());
    CHECK (lifecyclePitchZoom.dispatch.viewport.changed);
    REQUIRE (lifecycle.zoomViewportPitch (180.0, 0.5).ok());
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleViewportRevision);
    const auto lifecyclePan = lifecycle.panViewport (0.0, 40.0);
    REQUIRE (lifecyclePan.ok());
    CHECK (lifecyclePan.dispatch.viewport.changed);
    REQUIRE (lifecycle.panViewport (0.0, -40.0).ok());
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleViewportRevision);
    const auto invalidLifecycleZoom = lifecycle.zoomViewportTime (-1.0, 2.0);
    CHECK_FALSE (invalidLifecycleZoom.ok());
    CHECK (invalidLifecycleZoom.request.invalid);
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleViewportRevision);

    auto halfLifecycleViewport = configuration.viewport;
    halfLifecycleViewport.endSeconds = 0.25;
    const auto halfLifecycleWindow = lifecycle.retargetWindow (
        0.0, 0.25, halfLifecycleViewport);
    REQUIRE (halfLifecycleWindow.ok());
    CHECK (halfLifecycleWindow.transition.stateChanged);
    REQUIRE (lifecycle.runtime() != nullptr);
    CHECK (lifecycle.runtime()->state().sourceLengthSeconds()
           == Approx (0.25));
    CHECK (lifecycle.runtime()->state().selectedNoteIds()
           == std::vector<int> { noteId });
    const auto halfLifecycleAudition = lifecycle.auditionAutomatic (
        audio, sampleRate, automaticOptions);
    REQUIRE (halfLifecycleAudition.ok());
    CHECK (halfLifecycleAudition.audition.preview.render.audio.getNumChannels()
           == audio.getNumChannels());
    CHECK (halfLifecycleAudition.audition.preview.render.audio.getNumSamples()
           == (int) std::llround (0.25 * sampleRate));
    const auto invalidLifecycleWindow = lifecycle.retargetWindow (
        0.0, -0.25, halfLifecycleViewport);
    CHECK_FALSE (invalidLifecycleWindow.ok());
    CHECK (invalidLifecycleWindow.request.invalid);
    const auto beforeOverflowingRetarget =
        lifecycle.snapshot().frameRevision;
    const auto overflowingLifecycleWindow = lifecycle.retargetWindow (
        0.4, 0.2, halfLifecycleViewport);
    CHECK_FALSE (overflowingLifecycleWindow.ok());
    CHECK (overflowingLifecycleWindow.request.invalid);
    CHECK (overflowingLifecycleWindow.request.error
           == "Vocal editor source-window retarget exceeds decoded audio.");
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    CHECK (lifecycle.snapshot().frameRevision
           == beforeOverflowingRetarget);
    CHECK (lifecycle.runtime()->state().sourceLengthSeconds()
           == Approx (0.25));
    const auto restoredLifecycleWindow = lifecycle.retargetWindow (
        0.0, 0.5, configuration.viewport);
    REQUIRE (restoredLifecycleWindow.ok());
    CHECK (lifecycle.snapshot().frameRevision
           == beforeLifecycleViewportRevision);
    CHECK (clip.toXmlString() == beforeLifecycleViewportXml);

    REQUIRE (lifecycle.runtime() != nullptr);
    const auto lifecyclePointerFrame =
        lifecycle.runtime()->state().frame();
    const auto lifecyclePointerNote = std::find_if (
        lifecyclePointerFrame.snapshot.layout.notes.begin(),
        lifecyclePointerFrame.snapshot.layout.notes.end(),
        [noteId] (const auto& note) { return note.noteId == noteId; });
    REQUIRE (lifecyclePointerNote
             != lifecyclePointerFrame.snapshot.layout.notes.end());
    const double lifecyclePointerX = lifecyclePointerNote->bounds.x
        + lifecyclePointerNote->bounds.width * 0.5;
    const double lifecyclePointerY = lifecyclePointerNote->bounds.y
        + lifecyclePointerNote->bounds.height * 0.5;
    const auto beforeLifecyclePointerXml = clip.toXmlString();
    vocal_editor_pointer::Gesture lifecyclePointer;
    const auto lifecyclePointerBegin = lifecyclePointer.begin (
        lifecyclePointerFrame, lifecyclePointerX, lifecyclePointerY);
    REQUIRE (lifecyclePointerBegin.ok());
    const auto lifecycleBeginDispatch =
        lifecycle.dispatchPointerBegin (lifecyclePointerBegin);
    REQUIRE (lifecycleBeginDispatch.ok());
    CHECK (lifecycleBeginDispatch.liveLeaseStarted);
    CHECK (lifecycle.runtime()->state().liveGestureActive());
    const auto compatibleLivePoll = lifecycle.revalidate();
    CHECK (compatibleLivePoll.state
           == vocal_editor_lifecycle::State::ready);
    CHECK (compatibleLivePoll.liveGestureActive);
    CHECK_FALSE (compatibleLivePoll.canDispatch());
    CHECK (compatibleLivePoll.frameRevision
           == lifecyclePointerFrame.revision);
    CHECK (compatibleLivePoll.error.empty());
    CHECK_FALSE (lifecycle.executeCommand (
        vocal_editor_keyboard::Command::pitchUp, nullptr).ok());
    juce::UndoManager lifecyclePointerUndo;
    const auto lifecyclePointerUpdate = lifecyclePointer.update (
        lifecyclePointerFrame,
        lifecyclePointerX + 2.0, lifecyclePointerY - 16.0,
        0.5, 0.01);
    REQUIRE (lifecyclePointerUpdate.ok());
    REQUIRE (lifecyclePointerUpdate.absoluteIntent.valid());
    const auto beforeNullPointerUndoXml = clip.toXmlString();
    const auto nullOwnerUpdate = lifecycle.dispatchPointerUpdate (
        lifecyclePointerUpdate, nullptr);
    CHECK_FALSE (nullOwnerUpdate.ok());
    CHECK (clip.toXmlString() == beforeNullPointerUndoXml);
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    CHECK (lifecycle.snapshot().liveGestureActive);
    CHECK_FALSE (lifecycle.runtime()->state()
        .liveGestureRefreshPendingNow());
    const auto lifecycleUpdateDispatch =
        lifecycle.dispatchPointerUpdate (
            lifecyclePointerUpdate, &lifecyclePointerUndo);
    REQUIRE (lifecycleUpdateDispatch.ok());
    CHECK (lifecycleUpdateDispatch.workflow.changed);
    CHECK_FALSE (lifecycleUpdateDispatch.transition.stateChanged);
    CHECK (lifecycle.runtime()->state().liveGestureRefreshPendingNow());
    const auto lifecyclePointerFinish = lifecyclePointer.finish (
        lifecyclePointerFrame,
        lifecyclePointerX + 2.0, lifecyclePointerY - 16.0);
    REQUIRE (lifecyclePointerFinish.intent.valid());
    const auto lifecycleFinishDispatch =
        lifecycle.dispatchPointerFinish (
            lifecyclePointerFinish, &lifecyclePointerUndo);
    REQUIRE (lifecycleFinishDispatch.ok());
    CHECK (lifecycleFinishDispatch.transition.stateChanged);
    CHECK_FALSE (lifecycleFinishDispatch.liveLeaseStarted);
    CHECK_FALSE (lifecycle.runtime()->state().liveGestureActive());
    CHECK_FALSE (lifecycle.snapshot().liveGestureActive);
    CHECK (lifecycle.snapshot().canDispatch());
    CHECK (clip.toXmlString() != beforeLifecyclePointerXml);
    CHECK_FALSE (lifecyclePointerUndo.getUndoDescription().isEmpty());
    REQUIRE (lifecycle.undo (lifecyclePointerUndo).ok());
    CHECK (clip.toXmlString() == beforeLifecyclePointerXml);

    const auto cancelPointerFrame = lifecycle.runtime()->state().frame();
    vocal_editor_pointer::Gesture cancelledLifecyclePointer;
    const auto cancelPointerBegin = cancelledLifecyclePointer.begin (
        cancelPointerFrame, lifecyclePointerX, lifecyclePointerY);
    REQUIRE (lifecycle.dispatchPointerBegin (
        cancelPointerBegin).liveLeaseStarted);
    const auto cancelledLifecycleTransition = lifecycle.cancelPointer();
    REQUIRE (cancelledLifecycleTransition.ok());
    CHECK (cancelledLifecycleTransition.accepted);
    CHECK_FALSE (lifecycle.runtime()->state().liveGestureActive());
    CHECK (clip.toXmlString() == beforeLifecyclePointerXml);
    cancelledLifecyclePointer.cancel();

    const auto abortPointerFrame = lifecycle.runtime()->state().frame();
    vocal_editor_pointer::Gesture abortedLifecyclePointer;
    const auto abortPointerBegin = abortedLifecyclePointer.begin (
        abortPointerFrame, lifecyclePointerX, lifecyclePointerY);
    REQUIRE (lifecycle.dispatchPointerBegin (
        abortPointerBegin).liveLeaseStarted);
    const auto abortPointerUpdate = abortedLifecyclePointer.update (
        abortPointerFrame,
        lifecyclePointerX + 2.0, lifecyclePointerY - 16.0,
        0.5, 0.01);
    juce::UndoManager lifecycleAbortUndo;
    REQUIRE (lifecycle.dispatchPointerUpdate (
        abortPointerUpdate, &lifecycleAbortUndo).ok());
    CHECK (clip.toXmlString() != beforeLifecyclePointerXml);
    const auto lifecyclePointerAbort = lifecycle.abortPointer();
    REQUIRE (lifecyclePointerAbort.ok());
    CHECK (lifecyclePointerAbort.rolledBack);
    CHECK_FALSE (lifecycle.runtime()->state().liveGestureActive());
    CHECK (clip.toXmlString() == beforeLifecyclePointerXml);
    abortedLifecyclePointer.cancel();

    const auto closePointerFrame = lifecycle.runtime()->state().frame();
    vocal_editor_pointer::Gesture closedLifecyclePointer;
    const auto closePointerBegin = closedLifecyclePointer.begin (
        closePointerFrame, lifecyclePointerX, lifecyclePointerY);
    REQUIRE (lifecycle.dispatchPointerBegin (
        closePointerBegin).liveLeaseStarted);
    const auto closePointerUpdate = closedLifecyclePointer.update (
        closePointerFrame,
        lifecyclePointerX + 2.0, lifecyclePointerY - 16.0,
        0.5, 0.01);
    juce::UndoManager lifecycleCloseUndo;
    REQUIRE (lifecycle.dispatchPointerUpdate (
        closePointerUpdate, &lifecycleCloseUndo).ok());
    CHECK (clip.toXmlString() != beforeLifecyclePointerXml);
    REQUIRE (lifecycle.close());
    CHECK (clip.toXmlString() == beforeLifecyclePointerXml);
    closedLifecyclePointer.cancel();
    const auto closed = lifecycle.snapshot();
    CHECK (closed.state == vocal_editor_lifecycle::State::closed);
    CHECK (closed.session.state == VocalEditorSession::State::idle);
    CHECK (closed.frameRevision == 0);
    CHECK (closed.error.empty());
    CHECK (lifecycle.runtime() == nullptr);
    CHECK (lifecycle.session().snapshot().state
           == VocalEditorSession::State::idle);
    const auto beforeClosedCommandXml = clip.toXmlString();
    const auto beforeClosedCommandUndo = commandUndo.getUndoDescription();
    const auto closedCommand = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::pitchUp, &commandUndo);
    CHECK_FALSE (closedCommand.ok());
    CHECK (closedCommand.request.invalid);
    CHECK (clip.toXmlString() == beforeClosedCommandXml);
    CHECK (commandUndo.getUndoDescription() == beforeClosedCommandUndo);
    const auto closedInspector = lifecycle.executeInspectorControls (
        inspectorPatch, &commandUndo);
    CHECK_FALSE (closedInspector.ok());
    CHECK (closedInspector.request.invalid);
    CHECK (clip.toXmlString() == beforeClosedCommandXml);
    CHECK (commandUndo.getUndoDescription() == beforeClosedCommandUndo);
    const auto closedAutomatic = lifecycle.executeAutomaticApply (
        automaticOptions, &commandUndo);
    CHECK_FALSE (closedAutomatic.ok());
    CHECK (closedAutomatic.request.invalid);
    const auto closedAudition = lifecycle.auditionAutomatic (
        audio, sampleRate, automaticOptions);
    CHECK_FALSE (closedAudition.ok());
    CHECK (closedAudition.request.invalid);
    CHECK (closedAudition.audition.preview.correction.blocked);
    CHECK (clip.toXmlString() == beforeClosedCommandXml);
    CHECK (commandUndo.getUndoDescription() == beforeClosedCommandUndo);
    const auto closedViewport = lifecycle.panViewport (0.0, 40.0);
    CHECK_FALSE (closedViewport.ok());
    CHECK (closedViewport.request.invalid);
    const auto closedWindow = lifecycle.retargetWindow (
        0.0, 0.25, halfLifecycleViewport);
    CHECK_FALSE (closedWindow.ok());
    CHECK (closedWindow.request.invalid);
    CHECK (clip.toXmlString() == beforeClosedCommandXml);
    CHECK_FALSE (lifecycle.dispatchPointerBegin (
        lifecyclePointerBegin).ok());
    CHECK_FALSE (lifecycle.dispatchPointerUpdate (
        lifecyclePointerUpdate, &commandUndo).ok());
    CHECK_FALSE (lifecycle.dispatchPointerFinish (
        lifecyclePointerFinish, &commandUndo).ok());
    CHECK_FALSE (lifecycle.cancelPointer().ok());
    CHECK_FALSE (lifecycle.abortPointer().ok());
    CHECK (clip.toXmlString() == beforeClosedCommandXml);

    const auto cached = lifecycle.open (source, clip, audio, sampleRate);
    REQUIRE (cached.state == vocal_editor_lifecycle::State::ready);
    CHECK (cached.session.fromProjectCache);
    CHECK (cached.canDispatch());
    REQUIRE (lifecycle.executeCommand (
        vocal_editor_keyboard::Command::navigateNext, nullptr).ok());
    REQUIRE (lifecycle.runtime() != nullptr);
    const auto reopenPointerFrame = lifecycle.runtime()->state().frame();
    vocal_editor_pointer::Gesture reopenedLifecyclePointer;
    const auto reopenPointerBegin = reopenedLifecyclePointer.begin (
        reopenPointerFrame, lifecyclePointerX, lifecyclePointerY);
    REQUIRE (lifecycle.dispatchPointerBegin (
        reopenPointerBegin).liveLeaseStarted);
    const auto reopenPointerUpdate = reopenedLifecyclePointer.update (
        reopenPointerFrame,
        lifecyclePointerX + 2.0, lifecyclePointerY - 16.0,
        0.5, 0.01);
    juce::UndoManager lifecycleReopenUndo;
    REQUIRE (lifecycle.dispatchPointerUpdate (
        reopenPointerUpdate, &lifecycleReopenUndo).ok());
    CHECK (clip.toXmlString() != beforeLifecyclePointerXml);
    const auto reopenedDuringPointer = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (reopenedDuringPointer.state
             == vocal_editor_lifecycle::State::ready);
    CHECK (reopenedDuringPointer.canDispatch());
    CHECK (clip.toXmlString() == beforeLifecyclePointerXml);
    REQUIRE (lifecycle.runtime() != nullptr);
    CHECK_FALSE (lifecycle.runtime()->state().liveGestureActive());
    reopenedLifecyclePointer.cancel();
    REQUIRE (lifecycle.close());

    vocal_project::NoteEdit edit;
    edit.noteId = noteId;
    edit.useTarget = true;
    edit.targetMidi = opening.session.analysis->notes.front().centerMidi + 2.0f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, originalFingerprint, edit, nullptr));

    juce::AudioBuffer<float> changedAudio;
    changedAudio.makeCopyOf (audio);
    changedAudio.setSample (
        0, 100, changedAudio.getSample (0, 100) + 0.001f);
    auto recoveryConfiguration = configuration;
    recoveryConfiguration.selectedNoteIds = { noteId };
    recoveryConfiguration.focusedNoteId = noteId;
    vocal_editor_lifecycle::Lifecycle staleLifecycle (
        coordinator, recoveryConfiguration);
    auto stale = staleLifecycle.open (
        source, clip, changedAudio, sampleRate);
    if (stale.state == vocal_editor_lifecycle::State::analysing)
    {
        REQUIRE (stale.session.ticket.isValid());
        REQUIRE (coordinator.waitUntilFinished (stale.session.ticket, 5000));
        stale = staleLifecycle.poll();
    }
    REQUIRE (stale.state
             == vocal_editor_lifecycle::State::recoveryRequired);
    CHECK (stale.session.clipStateStale);
    CHECK (stale.session.fingerprint != originalFingerprint);
    CHECK_FALSE (stale.canDispatch());
    CHECK (stale.canRecover());
    CHECK_FALSE (stale.canRedoRecovery());
    CHECK (stale.frameRevision == 0);
    REQUIRE (staleLifecycle.runtime() != nullptr);
    CHECK (staleLifecycle.runtime()->state().selectedNoteIds()
           == std::vector<int> { noteId });

    juce::UndoManager unrelatedUndo;
    juce::ValueTree unrelatedState ("UnrelatedState");
    unrelatedState.setProperty ("value", 1, &unrelatedUndo);
    const auto beforeStaleCommandXml = clip.toXmlString();
    const auto beforeStaleCommandUndo = unrelatedUndo.getUndoDescription();
    const auto staleCommand = staleLifecycle.executeCommand (
        vocal_editor_keyboard::Command::pitchUp, &unrelatedUndo);
    CHECK_FALSE (staleCommand.ok());
    CHECK (staleCommand.request.invalid);
    CHECK (clip.toXmlString() == beforeStaleCommandXml);
    CHECK (unrelatedUndo.getUndoDescription() == beforeStaleCommandUndo);
    const auto staleInspector = staleLifecycle.executeInspectorControls (
        inspectorPatch, &unrelatedUndo);
    CHECK_FALSE (staleInspector.ok());
    CHECK (staleInspector.request.invalid);
    CHECK (clip.toXmlString() == beforeStaleCommandXml);
    CHECK (unrelatedUndo.getUndoDescription() == beforeStaleCommandUndo);
    const auto staleAutomatic = staleLifecycle.executeAutomaticApply (
        automaticOptions, &unrelatedUndo);
    CHECK_FALSE (staleAutomatic.ok());
    CHECK (staleAutomatic.request.invalid);
    const auto staleAudition = staleLifecycle.auditionAutomatic (
        changedAudio, sampleRate, automaticOptions);
    CHECK_FALSE (staleAudition.ok());
    CHECK (staleAudition.request.invalid);
    CHECK (staleAudition.audition.preview.correction.blocked);
    CHECK (staleAudition.audition.preview.render.audio.getNumSamples()
           == changedAudio.getNumSamples());
    CHECK (clip.toXmlString() == beforeStaleCommandXml);
    CHECK (unrelatedUndo.getUndoDescription() == beforeStaleCommandUndo);
    const auto staleViewport = staleLifecycle.panViewport (0.0, 40.0);
    CHECK_FALSE (staleViewport.ok());
    CHECK (staleViewport.request.invalid);
    const auto staleWindow = staleLifecycle.retargetWindow (
        0.0, 0.25, halfLifecycleViewport);
    CHECK_FALSE (staleWindow.ok());
    CHECK (staleWindow.request.invalid);
    CHECK (clip.toXmlString() == beforeStaleCommandXml);
    CHECK_FALSE (staleLifecycle.dispatchPointerBegin (
        lifecyclePointerBegin).ok());
    CHECK_FALSE (staleLifecycle.dispatchPointerUpdate (
        lifecyclePointerUpdate, &unrelatedUndo).ok());
    CHECK_FALSE (staleLifecycle.dispatchPointerFinish (
        lifecyclePointerFinish, &unrelatedUndo).ok());
    CHECK_FALSE (staleLifecycle.cancelPointer().ok());
    CHECK_FALSE (staleLifecycle.abortPointer().ok());
    CHECK (clip.toXmlString() == beforeStaleCommandXml);
    CHECK_FALSE (staleLifecycle.undo (unrelatedUndo).ok());
    CHECK ((int) unrelatedState.getProperty ("value") == 1);
    CHECK_FALSE (staleLifecycle.redo (unrelatedUndo).ok());
    CHECK (staleLifecycle.snapshot().state
           == vocal_editor_lifecycle::State::recoveryRequired);

    juce::UndoManager recoveryUndo;
    const auto recovered = staleLifecycle.recover (&recoveryUndo);
    REQUIRE (recovered.ok());
    REQUIRE (recovered.workflow.accepted);
    REQUIRE (recovered.transition.accepted);
    const auto recoveredState = staleLifecycle.snapshot();
    CHECK (recoveredState.state == vocal_editor_lifecycle::State::ready);
    CHECK (recoveredState.session.canEdit());
    CHECK (recoveredState.canDispatch());
    CHECK_FALSE (recoveredState.canRecover());
    CHECK_FALSE (recoveredState.canRedoRecovery());
    CHECK (recoveredState.frameRevision != 0);
    CHECK_FALSE (
        clip.getChildWithName (ids::VocalPitchEdits).isValid());
    CHECK_FALSE (recoveryUndo.getUndoDescription().isEmpty());
    CHECK (staleLifecycle.runtime()->state().selectedNoteIds().empty());
    CHECK (staleLifecycle.runtime()->state().focusedNoteId() == 0);
    CHECK (staleLifecycle.revalidate().state
           == vocal_editor_lifecycle::State::ready);

    const auto recoveredFrameRevision =
        staleLifecycle.snapshot().frameRevision;
    const auto recoveryUndone = staleLifecycle.undo (recoveryUndo);
    REQUIRE (recoveryUndone.ok());
    CHECK (recoveryUndone.historyChanged);
    CHECK_FALSE (recoveryUndone.redo);
    CHECK (recoveryUndone.refreshDeferred);
    const auto recoveryRequiredAgain = staleLifecycle.snapshot();
    CHECK (recoveryRequiredAgain.state
           == vocal_editor_lifecycle::State::recoveryRequired);
    CHECK (recoveryRequiredAgain.session.clipStateStale);
    CHECK_FALSE (recoveryRequiredAgain.canDispatch());
    CHECK (recoveryRequiredAgain.canRecover());
    CHECK (recoveryRequiredAgain.canRedoRecovery());
    CHECK (recoveryRequiredAgain.historyRefreshDeferred);
    CHECK (recoveryRequiredAgain.frameRevision == recoveredFrameRevision);
    CHECK (clip.getChildWithName (ids::VocalPitchEdits).isValid());

    const auto recoveryRedone = staleLifecycle.redo (recoveryUndo);
    REQUIRE (recoveryRedone.ok());
    CHECK (recoveryRedone.historyChanged);
    CHECK (recoveryRedone.redo);
    CHECK_FALSE (recoveryRedone.refreshDeferred);
    const auto readyAgain = staleLifecycle.snapshot();
    CHECK (readyAgain.state == vocal_editor_lifecycle::State::ready);
    CHECK (readyAgain.session.canEdit());
    CHECK (readyAgain.canDispatch());
    CHECK_FALSE (readyAgain.canRecover());
    CHECK_FALSE (readyAgain.canRedoRecovery());
    CHECK_FALSE (readyAgain.historyRefreshDeferred);
    CHECK_FALSE (
        clip.getChildWithName (ids::VocalPitchEdits).isValid());

    juce::UndoManager emptyHistory;
    CHECK_FALSE (staleLifecycle.undo (emptyHistory).ok());
    CHECK (staleLifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);

    staleLifecycle.close();
    CHECK (staleLifecycle.snapshot().state
           == vocal_editor_lifecycle::State::closed);
    CHECK (staleLifecycle.runtime() == nullptr);
    CHECK_FALSE (staleLifecycle.recover (&recoveryUndo).ok());
    CHECK_FALSE (staleLifecycle.undo (recoveryUndo).ok());
    CHECK_FALSE (staleLifecycle.redo (recoveryUndo).ok());
}

TEST_CASE ("Vocal editor lifecycle rejects superseded analysis and reopens",
           "[model][vocal-pitch][background]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-lifecycle-superseded.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (
        track, sourceId, 0.0, 2.0, "Superseded lifecycle vocal");
    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> audio (1, 96000);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        audio.setSample (0, sample, 0.18f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 196.0
                * sample / sampleRate));

    VocalAnalysisCoordinator coordinator;
    vocal_editor_lifecycle::Configuration configuration;
    configuration.sourceLengthSeconds = 2.0;
    configuration.viewport = {
        0.0, 2.0, 36.0f, 84.0f, 800.0, 360.0
    };
    configuration.workflowOptions.commands.clipDurationSeconds = 2.0;
    vocal_editor_lifecycle::Lifecycle lifecycle (
        coordinator, configuration);

    const auto analysing = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (analysing.state
             == vocal_editor_lifecycle::State::analysing);
    REQUIRE (analysing.session.ticket.isValid());
    CHECK (lifecycle.runtime() == nullptr);

    auto replacementAudio = std::make_shared<std::vector<float>> (
        24000, 0.0f);
    const auto replacement = coordinator.request ({
        "lifecycle-replacement", replacementAudio, sampleRate, {}
    });
    REQUIRE (replacement.isValid());
    CHECK (replacement.generation
           != analysing.session.ticket.generation);
    const auto cancelled = lifecycle.poll();
    CHECK (cancelled.state == vocal_editor_lifecycle::State::cancelled);
    CHECK (cancelled.session.state == VocalEditorSession::State::cancelled);
    CHECK (cancelled.session.analysis == nullptr);
    CHECK_FALSE (cancelled.error.empty());
    CHECK_FALSE (cancelled.canDispatch());
    CHECK_FALSE (cancelled.canRecover());
    CHECK (cancelled.frameRevision == 0);
    CHECK (lifecycle.runtime() == nullptr);
    CHECK (lifecycle.revalidate().state
           == vocal_editor_lifecycle::State::cancelled);

    auto reopened = lifecycle.open (source, clip, audio, sampleRate);
    REQUIRE (reopened.session.ticket.isValid());
    if (reopened.state != vocal_editor_lifecycle::State::ready)
    {
        REQUIRE (coordinator.waitUntilFinished (
            reopened.session.ticket, 5000));
        reopened = lifecycle.poll();
    }
    REQUIRE (reopened.state == vocal_editor_lifecycle::State::ready);
    CHECK (reopened.session.canEdit());
    CHECK (reopened.canDispatch());
    CHECK (reopened.frameRevision != 0);
    REQUIRE (lifecycle.runtime() != nullptr);
    CHECK (lifecycle.runtime()->state().frame().revision
           == reopened.frameRevision);

    lifecycle.close();
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::closed);
    CHECK (lifecycle.runtime() == nullptr);
}

TEST_CASE ("Vocal editor lifecycle closes pending and unpolled analysis",
           "[model][vocal-pitch][background]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-lifecycle-close-analysis.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (
        track, sourceId, 0.0, 2.0, "Closing analysis vocal");
    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> audio (1, 96000);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        audio.setSample (0, sample, 0.18f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 196.0
                * sample / sampleRate));

    VocalAnalysisCoordinator coordinator;
    vocal_editor_lifecycle::Configuration configuration;
    configuration.sourceLengthSeconds = 2.0;
    configuration.viewport = {
        0.0, 2.0, 36.0f, 84.0f, 800.0, 360.0
    };
    configuration.workflowOptions.commands.clipDurationSeconds = 2.0;
    vocal_editor_lifecycle::Lifecycle lifecycle (
        coordinator, configuration);

    const auto pending = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (pending.state
             == vocal_editor_lifecycle::State::analysing);
    REQUIRE (pending.session.ticket.isValid());
    REQUIRE (lifecycle.close());
    REQUIRE (coordinator.waitUntilFinished (
        pending.session.ticket, 5000));
    const auto cancelledWorker = coordinator.snapshot();
    CHECK (cancelledWorker.ticket.generation
           == pending.session.ticket.generation);
    CHECK (cancelledWorker.state
           == VocalAnalysisCoordinator::State::cancelled);
    CHECK (cancelledWorker.analysis == nullptr);
    CHECK_FALSE (coordinator.isCurrent (pending.session.ticket));
    CHECK (lifecycle.poll().state
           == vocal_editor_lifecycle::State::closed);
    CHECK (lifecycle.session().snapshot().state
           == VocalEditorSession::State::idle);
    CHECK (lifecycle.runtime() == nullptr);
    CHECK_FALSE (
        source.getChildWithName (ids::VocalAnalysis).isValid());

    const auto unpolled = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (unpolled.state
             == vocal_editor_lifecycle::State::analysing);
    REQUIRE (unpolled.session.ticket.isValid());
    REQUIRE (coordinator.waitUntilFinished (
        unpolled.session.ticket, 5000));
    const auto completedWorker = coordinator.snapshot();
    REQUIRE (completedWorker.state
             == VocalAnalysisCoordinator::State::complete);
    REQUIRE (completedWorker.analysis != nullptr);
    CHECK_FALSE (
        source.getChildWithName (ids::VocalAnalysis).isValid());
    REQUIRE (lifecycle.close());
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::closed);
    CHECK (lifecycle.runtime() == nullptr);
    CHECK_FALSE (
        source.getChildWithName (ids::VocalAnalysis).isValid());
    CHECK (coordinator.cachedEntryCount() == 1);

    const auto reopened = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (reopened.state == vocal_editor_lifecycle::State::ready);
    CHECK (reopened.session.fromCoordinatorCache);
    CHECK_FALSE (reopened.session.fromProjectCache);
    CHECK (reopened.canDispatch());
    CHECK (reopened.frameRevision != 0);
    CHECK (source.getChildWithName (ids::VocalAnalysis).isValid());
    REQUIRE (lifecycle.close());
}

TEST_CASE ("Vocal editor lifecycle pins identity while analysis is running",
           "[model][vocal-pitch][background]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-lifecycle-analysis-identity.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (
        track, sourceId, 0.0, 2.0, "Analysis identity vocal");
    const auto originalClipId = clip.getProperty (ids::id).toString();
    const auto originalSourceFile = source.getProperty (ids::file).toString();
    REQUIRE (originalClipId.isNotEmpty());
    REQUIRE (originalSourceFile.isNotEmpty());

    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> audio (1, 96000);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        audio.setSample (0, sample, 0.18f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 196.0
                * sample / sampleRate));

    VocalAnalysisCoordinator coordinator;
    vocal_editor_lifecycle::Configuration configuration;
    configuration.sourceLengthSeconds = 2.0;
    configuration.viewport = {
        0.0, 2.0, 36.0f, 84.0f, 800.0, 360.0
    };
    configuration.workflowOptions.commands.clipDurationSeconds = 2.0;
    vocal_editor_lifecycle::Lifecycle lifecycle (
        coordinator, configuration);

    const auto analysing = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (analysing.state
             == vocal_editor_lifecycle::State::analysing);
    REQUIRE (analysing.session.ticket.isValid());
    CHECK (lifecycle.session().identity().sourceId == sourceId);
    CHECK (lifecycle.session().identity().clipId == originalClipId);

    source.setProperty (
        ids::file, originalSourceFile + ".replacement", nullptr);
    REQUIRE (coordinator.waitUntilFinished (
        analysing.session.ticket, 5000));
    const auto rejected = lifecycle.poll();
    CHECK (rejected.state == vocal_editor_lifecycle::State::failed);
    CHECK (rejected.session.state == VocalEditorSession::State::failed);
    CHECK (rejected.session.analysis == nullptr);
    CHECK_FALSE (rejected.canDispatch());
    CHECK (rejected.frameRevision == 0);
    CHECK_FALSE (rejected.error.empty());
    CHECK (lifecycle.runtime() == nullptr);
    CHECK_FALSE (lifecycle.session().identity().valid());
    CHECK (lifecycle.session().clipRevision() == 0);
    CHECK (lifecycle.session().recoveryRevision() == 0);
    CHECK_FALSE (source.getChildWithName (ids::VocalAnalysis).isValid());

    source.setProperty (ids::file, originalSourceFile, nullptr);
    const auto reopened = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (reopened.state == vocal_editor_lifecycle::State::ready);
    CHECK (reopened.session.fromCoordinatorCache);
    CHECK (reopened.canDispatch());
    CHECK (reopened.frameRevision != 0);
    CHECK (source.getChildWithName (ids::VocalAnalysis).isValid());

    source.setProperty (ids::name, "Renamed vocal source", nullptr);
    const auto renamedSourceCommand = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::navigateNext, nullptr);
    REQUIRE (renamedSourceCommand.ok());
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    CHECK (lifecycle.session().identity().valid());

    clip.setProperty (ids::id, "externally-rewritten-clip-id", nullptr);
    const auto rewrittenCommand = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::navigateNext, nullptr);
    CHECK_FALSE (rewrittenCommand.ok());
    CHECK (rewrittenCommand.request.invalid);
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::failed);
    CHECK (lifecycle.runtime() == nullptr);
    CHECK_FALSE (lifecycle.session().identity().valid());
    CHECK (lifecycle.session().clipRevision() == 0);
    CHECK (lifecycle.session().recoveryRevision() == 0);

    clip.setProperty (ids::id, originalClipId, nullptr);
    const auto reopenedAfterIdRestore = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (reopenedAfterIdRestore.state
             == vocal_editor_lifecycle::State::ready);
    CHECK (reopenedAfterIdRestore.session.fromProjectCache);
    CHECK (reopenedAfterIdRestore.canDispatch());
    REQUIRE (lifecycle.close());
}

TEST_CASE ("Vocal editor lifecycle retires detached project identity",
           "[model][vocal-pitch][background]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto secondTrack = model.addAudioTrack ("Vocal comp");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-lifecycle-detached.wav"));
    const auto alternateSourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-lifecycle-alternate.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (
        track, sourceId, 0.0, 0.5, "Detached lifecycle vocal");
    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> audio (1, 24000);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        audio.setSample (0, sample, 0.18f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0
                * sample / sampleRate));

    VocalAnalysisCoordinator coordinator;
    vocal_editor_lifecycle::Configuration configuration;
    configuration.sourceLengthSeconds = 0.5;
    configuration.viewport = {
        0.0, 0.5, 48.0f, 84.0f, 800.0, 360.0
    };
    configuration.workflowOptions.commands.clipDurationSeconds = 0.5;
    vocal_editor_lifecycle::Lifecycle lifecycle (
        coordinator, configuration);

    const auto detached = lifecycle.open (
        source.createCopy(), clip.createCopy(), audio, sampleRate);
    CHECK (detached.state == vocal_editor_lifecycle::State::failed);
    CHECK (detached.session.state == VocalEditorSession::State::failed);
    CHECK_FALSE (detached.session.ticket.isValid());
    CHECK (lifecycle.runtime() == nullptr);

    juce::ValueTree wrongSchemaRoot (ids::Project);
    wrongSchemaRoot.appendChild (source.createCopy(), nullptr);
    wrongSchemaRoot.appendChild (clip.createCopy(), nullptr);
    const auto wrongSchema = lifecycle.open (
        wrongSchemaRoot.getChild (0), wrongSchemaRoot.getChild (1),
        audio, sampleRate);
    CHECK (wrongSchema.state == vocal_editor_lifecycle::State::failed);
    CHECK_FALSE (wrongSchema.session.ticket.isValid());
    CHECK (lifecycle.runtime() == nullptr);

    auto opened = lifecycle.open (source, clip, audio, sampleRate);
    if (opened.state != vocal_editor_lifecycle::State::ready)
    {
        REQUIRE (opened.session.ticket.isValid());
        REQUIRE (coordinator.waitUntilFinished (
            opened.session.ticket, 5000));
        opened = lifecycle.poll();
    }
    REQUIRE (opened.state == vocal_editor_lifecycle::State::ready);
    REQUIRE (opened.session.analysis != nullptr);
    CHECK (opened.canDispatch());
    REQUIRE (lifecycle.runtime() != nullptr);
    const auto retainedFrameRevision = opened.frameRevision;

    REQUIRE (model.moveClipToTrack (clip, secondTrack));
    CHECK (clip.getParent()
           == secondTrack.getChildWithName (ids::Clips));
    const auto movedCommand = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::navigateNext, nullptr);
    REQUIRE (movedCommand.ok());
    CHECK (lifecycle.snapshot().state
           == vocal_editor_lifecycle::State::ready);
    CHECK (lifecycle.session().identity().valid());

    const auto liveIdentityFrame = lifecycle.runtime()->state().frame();
    REQUIRE_FALSE (liveIdentityFrame.snapshot.layout.notes.empty());
    const auto& liveIdentityNote = liveIdentityFrame.snapshot.layout.notes.front();
    vocal_editor_pointer::Gesture liveIdentityPointer;
    const auto liveIdentityBegin = liveIdentityPointer.begin (
        liveIdentityFrame,
        liveIdentityNote.bounds.x + liveIdentityNote.bounds.width * 0.5,
        liveIdentityNote.bounds.y + liveIdentityNote.bounds.height * 0.5);
    REQUIRE (liveIdentityBegin.ok());
    REQUIRE (lifecycle.dispatchPointerBegin (
        liveIdentityBegin).liveLeaseStarted);
    CHECK (lifecycle.snapshot().liveGestureActive);
    CHECK_FALSE (lifecycle.snapshot().canDispatch());

    model.undo.clearUndoHistory();
    model.undo.beginNewTransaction ("Remove active vocal clip");
    model.removeClip (clip);
    CHECK_FALSE (clip.getParent().isValid());
    CHECK_FALSE (source.getParent().isValid());
    const auto detachedClipXml = clip.toXmlString();
    const auto removalUndo = model.undo.getUndoDescription();
    const auto detachedCancellation = lifecycle.cancelPointer();
    CHECK_FALSE (detachedCancellation.ok());
    const auto retired = lifecycle.snapshot();
    const auto detachedCommand = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::navigateNext, &model.undo);
    CHECK_FALSE (detachedCommand.ok());
    CHECK (detachedCommand.request.invalid);
    CHECK (retired.state == vocal_editor_lifecycle::State::failed);
    CHECK_FALSE (retired.canDispatch());
    CHECK_FALSE (retired.canRecover());
    CHECK (retired.frameRevision == liveIdentityFrame.revision);
    CHECK (retired.liveGestureActive);
    CHECK_FALSE (retired.error.empty());
    REQUIRE (lifecycle.runtime() != nullptr);
    CHECK (lifecycle.runtime()->state().liveGestureActive());
    CHECK_FALSE (lifecycle.session().identity().valid());
    CHECK (lifecycle.session().clipRevision() == 0);
    CHECK (lifecycle.session().recoveryRevision() == 0);
    CHECK (clip.toXmlString() == detachedClipXml);
    CHECK (model.undo.getUndoDescription() == removalUndo);
    CHECK (retainedFrameRevision != 0);

    REQUIRE (model.undo.undo());
    CHECK (clip.getParent().isValid());
    CHECK (source.getParent().isValid());
    CHECK (lifecycle.revalidate().state
           == vocal_editor_lifecycle::State::failed);
    const auto reopened = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (reopened.state == vocal_editor_lifecycle::State::ready);
    CHECK (reopened.session.fromProjectCache);
    CHECK (reopened.canDispatch());
    CHECK (reopened.frameRevision != 0);
    CHECK_FALSE (reopened.liveGestureActive);
    liveIdentityPointer.cancel();

    model.undo.clearUndoHistory();
    model.undo.beginNewTransaction ("Rebind active vocal clip source");
    clip.setProperty (ids::contentRef, alternateSourceId, &model.undo);
    const auto reboundClipXml = clip.toXmlString();
    const auto rebindUndo = model.undo.getUndoDescription();
    const auto reboundHistory = lifecycle.undo (model.undo);
    CHECK_FALSE (reboundHistory.ok());
    CHECK_FALSE (reboundHistory.historyChanged);
    CHECK_FALSE (reboundHistory.transition.ok());
    CHECK (model.undo.getUndoDescription() == rebindUndo);
    const auto reboundCommand = lifecycle.executeCommand (
        vocal_editor_keyboard::Command::navigateNext, &model.undo);
    CHECK_FALSE (reboundCommand.ok());
    CHECK (reboundCommand.request.invalid);
    const auto rebound = lifecycle.snapshot();
    CHECK (rebound.state == vocal_editor_lifecycle::State::failed);
    CHECK_FALSE (rebound.canDispatch());
    CHECK (rebound.frameRevision == 0);
    CHECK (lifecycle.runtime() == nullptr);
    CHECK_FALSE (lifecycle.session().identity().valid());
    CHECK (lifecycle.session().clipRevision() == 0);
    CHECK (lifecycle.session().recoveryRevision() == 0);
    CHECK (clip.toXmlString() == reboundClipXml);
    CHECK (model.undo.getUndoDescription() == rebindUndo);
    REQUIRE (model.undo.undo());
    CHECK (clip.getProperty (ids::contentRef).toString() == sourceId);
    const auto reopenedAfterRebind = lifecycle.open (
        source, clip, audio, sampleRate);
    REQUIRE (reopenedAfterRebind.state
             == vocal_editor_lifecycle::State::ready);
    CHECK (reopenedAfterRebind.session.fromProjectCache);
    CHECK (reopenedAfterRebind.canDispatch());
    REQUIRE (lifecycle.close());
}

TEST_CASE ("Vocal editor session rejects mismatches and observes supersession",
           "[model][vocal-pitch][background]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-session-race.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (track, sourceId, 0.0, 2.0, "Session race");
    juce::AudioBuffer<float> audio (1, 96000);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        audio.setSample (0, sample, 0.18f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 196.0 * sample / 48000.0));

    VocalAnalysisCoordinator coordinator;
    VocalEditorSession session (coordinator);
    juce::AudioBuffer<float> nonFiniteAudio;
    nonFiniteAudio.makeCopyOf (audio);
    nonFiniteAudio.setSample (
        0, 100, std::numeric_limits<float>::quiet_NaN());
    const auto nonFinite = session.begin (
        source, clip, nonFiniteAudio, 48000.0);
    CHECK (nonFinite.state == VocalEditorSession::State::failed);
    CHECK_FALSE (nonFinite.ticket.isValid());
    CHECK (nonFinite.fingerprint.isEmpty());
    CHECK_FALSE (source.getChildWithName (ids::VocalAnalysis).isValid());

    juce::AudioBuffer<float> tooManyChannels (
        vocal_project::maximumDecodedChannels + 1, 1);
    tooManyChannels.clear();
    const auto excessiveChannels = session.begin (
        source, clip, tooManyChannels, 48000.0);
    CHECK (excessiveChannels.state == VocalEditorSession::State::failed);
    CHECK_FALSE (excessiveChannels.ticket.isValid());
    CHECK (excessiveChannels.fingerprint.isEmpty());

    auto wrongClip = model.addClip (track, model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("different-source.wav")), 3.0, 2.0, "Wrong source");
    auto failed = session.begin (source, wrongClip, audio, 48000.0);
    CHECK (failed.state == VocalEditorSession::State::failed);
    CHECK (failed.error.isNotEmpty());
    const auto premature = session.renderWindow (audio, 48000.0, 0.0);
    CHECK_FALSE (premature.rendered);
    CHECK (premature.plan.invalidAnalysis);

    auto running = session.begin (source, clip, audio, 48000.0);
    REQUIRE (running.ticket.isValid());
    auto replacementAudio = std::make_shared<std::vector<float>> (24000, 0.0f);
    const auto replacement = coordinator.request ({
        "replacement-analysis", replacementAudio, 48000.0, {} });
    CHECK (replacement.generation != running.ticket.generation);
    const auto superseded = session.poll();
    CHECK (superseded.state == VocalEditorSession::State::cancelled);
    CHECK (superseded.error.isNotEmpty());
    CHECK (superseded.analysis == nullptr);
}

TEST_CASE ("Vocal editor session recomputes incompatible derived analysis caches",
           "[model][vocal-pitch][background]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-editor-cache-compatibility.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (
        track, sourceId, 0.0, 0.5, "Cache compatibility vocal");
    constexpr double sampleRate = 48000.0;
    juce::AudioBuffer<float> audio (1, 24000);
    for (int sample = 0; sample < audio.getNumSamples(); ++sample)
        audio.setSample (0, sample, 0.18f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0
                * sample / sampleRate));
    const auto fingerprint = vocal_project::fingerprintDecodedAudio (
        audio, sampleRate);

    dsp::vocal::Analysis incompatibleRate;
    incompatibleRate.sampleRate = 44100.0;
    REQUIRE (vocal_project::storeAnalysis (
        source, incompatibleRate, fingerprint));

    VocalAnalysisCoordinator coordinator;
    VocalEditorSession session (coordinator);
    auto status = session.begin (source, clip, audio, sampleRate);
    REQUIRE (status.ticket.isValid());
    CHECK_FALSE (status.fromProjectCache);
    if (status.state != VocalEditorSession::State::ready)
    {
        REQUIRE (coordinator.waitUntilFinished (status.ticket, 5000));
        status = session.poll();
    }
    REQUIRE (status.state == VocalEditorSession::State::ready);
    REQUIRE (status.analysis != nullptr);
    CHECK (status.analysis->sampleRate == Approx (sampleRate));
    CHECK (status.canEdit());

    auto repairedCache = source.getChildWithName (ids::VocalAnalysis);
    REQUIRE (repairedCache.isValid());
    CHECK ((double) repairedCache.getProperty (ids::analysisSampleRate)
           == Approx (sampleRate));

    repairedCache.setProperty (
        ids::analysisSampleRate,
        std::nextafter (sampleRate, std::numeric_limits<double>::infinity()),
        nullptr);
    VocalAnalysisCoordinator nearRateCoordinator;
    VocalEditorSession nearRateSession (nearRateCoordinator);
    const auto nearRateStatus = nearRateSession.begin (
        source, clip, audio, sampleRate);
    CHECK_FALSE (nearRateStatus.fromProjectCache);
    CHECK (nearRateStatus.ticket.isValid());
    nearRateSession.cancel();
    repairedCache.setProperty (
        ids::analysisSampleRate, sampleRate, nullptr);

    auto cachedNote = repairedCache.getChildWithName (
        ids::VocalNoteAnalysis);
    REQUIRE (cachedNote.isValid());
    cachedNote.setProperty (ids::length, 10.0, nullptr);

    VocalAnalysisCoordinator extentCoordinator;
    VocalEditorSession extentSession (extentCoordinator);
    auto extentStatus = extentSession.begin (
        source, clip, audio, sampleRate);
    REQUIRE (extentStatus.ticket.isValid());
    CHECK_FALSE (extentStatus.fromProjectCache);
    if (extentStatus.state != VocalEditorSession::State::ready)
    {
        REQUIRE (extentCoordinator.waitUntilFinished (
            extentStatus.ticket, 5000));
        extentStatus = extentSession.poll();
    }
    REQUIRE (extentStatus.state == VocalEditorSession::State::ready);
    REQUIRE (extentStatus.analysis != nullptr);
    CHECK (extentStatus.canEdit());
    for (const auto& note : extentStatus.analysis->notes)
        CHECK (note.endSeconds <= 0.5 + 1.0 / sampleRate);
}

TEST_CASE ("Vocal analysis cache is compact, fingerprinted and project persistent",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-persistence.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (track, sourceId, 0.0, 2.0, "Lead vocal");

    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.octaveCorrectedFrames = 3;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::review;
    analysis.suitability.issues = dsp::vocal::frequentOctaveRepair;
    analysis.suitability.confidence = 0.82f;
    analysis.suitability.voicedActiveRatio = 0.91f;
    analysis.suitability.octaveCorrectionRate = 0.03f;
    analysis.suitability.robustPitchRangeSemitones = 8.5f;
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.1;
    first.endSeconds = 0.8;
    first.centerMidi = 60.12f;
    first.confidence = 0.93f;
    first.curve = { { 0.10, 59.98f, 0.90f }, { 0.25, 60.20f, 0.95f },
                    { 0.55, 60.03f, 0.92f }, { 0.79, 60.18f, 0.91f } };
    analysis.notes.push_back (first);
    analysis.unpitched.push_back ({ 0.8, 0.94, dsp::vocal::FrameKind::sibilant });
    const juce::String fingerprint = "0011223344556677";
    REQUIRE (vocal_project::storeAnalysis (source, analysis, fingerprint));

    const auto cached = source.getChildWithName (ids::VocalAnalysis);
    REQUIRE (cached.isValid());
    CHECK (cached.getProperty (ids::analysisFingerprint).toString() == fingerprint);
    const auto curveText = cached.getChild (0).getProperty (ids::pitchCurve).toString();
    CHECK (curveText.isNotEmpty());
    CHECK_FALSE (curveText.contains (","));

    const auto decoded = vocal_project::decodeAnalysis (cached, fingerprint);
    REQUIRE (decoded.ok());
    REQUIRE (decoded.analysis.notes.size() == 1);
    REQUIRE (decoded.analysis.notes[0].curve.size() == first.curve.size());
    CHECK (decoded.analysis.notes[0].centerMidi == Approx (60.12).margin (0.001));
    CHECK (decoded.analysis.notes[0].curve[1].seconds == Approx (0.25).margin (0.001));
    CHECK (decoded.analysis.notes[0].curve[1].midi == Approx (60.20).margin (0.011));
    CHECK (decoded.analysis.suitability.level == dsp::vocal::SuitabilityLevel::review);
    CHECK ((decoded.analysis.suitability.issues & dsp::vocal::frequentOctaveRepair) != 0u);
    CHECK (decoded.analysis.suitability.confidence == Approx (0.82).margin (0.001));
    CHECK (decoded.analysis.suitability.voicedActiveRatio == Approx (0.91).margin (0.001));
    CHECK (decoded.analysis.suitability.octaveCorrectionRate == Approx (0.03).margin (0.001));
    CHECK (decoded.analysis.suitability.robustPitchRangeSemitones == Approx (8.5).margin (0.001));
    CHECK (decoded.analysis.octaveCorrectedFrames == 3);
    REQUIRE (decoded.analysis.unpitched.size() == 1);
    CHECK (decoded.analysis.unpitched[0].kind == dsp::vocal::FrameKind::sibilant);

    const auto stale = vocal_project::decodeAnalysis (cached, "changed-audio");
    CHECK (stale.stale);
    CHECK_FALSE (stale.ok());
    CHECK (stale.analysis.notes.empty());

    auto xml = model.state.createXml();
    REQUIRE (xml != nullptr);
    CHECK (xml->toString().contains ("VocalAnalysis"));
    CHECK (xml->toString().contains (fingerprint));
    const auto restored = juce::ValueTree::fromXml (*xml);
    const auto restoredSource = restored.getChildWithName (ids::ClipSources).getChild (0);
    const auto roundTrip = vocal_project::decodeAnalysis (
        restoredSource.getChildWithName (ids::VocalAnalysis), fingerprint);
    REQUIRE (roundTrip.ok());
    CHECK (roundTrip.analysis.notes[0].curve[2].midi == Approx (60.03).margin (0.011));

    model.undo.clearUndoHistory();
    model.undo.beginNewTransaction ("Correct vocal note");
    vocal_project::NoteEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    edit.pitchCenter = 0.8f;
    edit.drift = 0.35f;
    edit.modulation = 0.7f;
    edit.formantSemitones = -1.5f;
    edit.gainDb = 2.0f;
    edit.timingOffsetSeconds = 0.03;
    edit.timingScale = 1.05f;
    edit.transition = 0.65f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, &model.undo));
    const auto edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE_FALSE (edits.stale);
    REQUIRE (edits.edits.size() == 1);
    CHECK (edits.edits[0].targetMidi == Approx (62.0));
    CHECK (edits.edits[0].formantSemitones == Approx (-1.5));
    CHECK (edits.edits[0].timingOffsetSeconds == Approx (0.03));
    const auto renderEdits = vocal_project::renderEdits (edits.edits);
    REQUIRE (renderEdits.size() == 1);
    CHECK (renderEdits[0].noteId == 1);
    CHECK (renderEdits[0].targetMidi == Approx (62.0));
    CHECK (renderEdits[0].gainDb == Approx (2.0));
    CHECK (renderEdits[0].timingScale == Approx (1.05));
    CHECK (renderEdits[0].transition == Approx (0.65));
    CHECK (vocal_project::clipEdits (clip, "other-analysis").stale);
    REQUIRE (model.undo.undo());
    CHECK (vocal_project::clipEdits (clip, fingerprint).edits.empty());
}

TEST_CASE ("Vocal automatic suggestions are safety-gated and preserve uncertain fragments",
           "[model][vocal-pitch]")
{
    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    const auto makeNote = [] (int id, double start, double end,
                              float centre, float confidence)
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = centre;
        note.confidence = confidence;
        note.curve = { { start, centre - 0.1f, confidence },
                       { end, centre + 0.1f, confidence } };
        return note;
    };
    analysis.notes = {
        makeNote (1, 0.10, 0.50, 60.4f, 0.90f),
        makeNote (2, 0.55, 0.60, 63.2f, 0.90f),
        makeNote (3, 0.70, 1.00, 65.1f, 0.40f),
        makeNote (4, 1.10, 1.40, 61.6f, 0.80f)
    };

    vocal_project::AutomaticCorrectionOptions conservative;
    const auto suggested = vocal_project::suggestAutomaticCorrections (
        analysis, conservative);
    CHECK_FALSE (suggested.blocked);
    CHECK_FALSE (suggested.applied);
    CHECK (suggested.consideredNotes == 4);
    CHECK (suggested.skippedShortNotes == 1);
    CHECK (suggested.skippedLowConfidenceNotes == 1);
    REQUIRE (suggested.suggestions.size() == 2);
    CHECK (suggested.suggestions[0].noteId == 1);
    CHECK (suggested.suggestions[0].targetMidi == Approx (60.0f));
    CHECK (suggested.suggestions[0].pitchCenter == Approx (0.35f));
    CHECK (suggested.suggestions[0].drift == Approx (0.90f));
    CHECK (suggested.suggestions[0].modulation == Approx (1.0f));
    CHECK (suggested.suggestions[1].noteId == 4);
    CHECK (suggested.suggestions[1].targetMidi == Approx (62.0f));

    auto strongOptions = conservative;
    strongOptions.strength = vocal_project::AutomaticCorrectionStrength::strong;
    strongOptions.snap = vocal_project::PitchSnapMode::projectScale;
    strongOptions.scaleRoot = 0;
    strongOptions.scaleMode = 1;
    const auto strong = vocal_project::suggestAutomaticCorrections (
        analysis, strongOptions);
    REQUIRE (strong.suggestions.size() == 2);
    CHECK (strong.suggestions[0].pitchCenter == Approx (1.0f));
    CHECK (strong.suggestions[0].drift == Approx (0.65f));
    CHECK (strong.suggestions[0].modulation == Approx (0.85f));
    CHECK (strong.suggestions[0].transition == Approx (1.0f));
    CHECK (strong.suggestions[1].targetMidi == Approx (62.0f));

    auto vibratoAnalysis = analysis;
    auto& vibratoNote = vibratoAnalysis.notes.front();
    vibratoNote.curve.clear();
    for (int index = 0; index <= 40; ++index)
    {
        const double seconds = 0.10 + index * 0.01;
        vibratoNote.curve.push_back ({ seconds,
            vibratoNote.centerMidi + 0.85f * (float) std::sin (
                2.0 * M_PI * 5.0 * (seconds - 0.10)), 0.95f });
    }
    const auto vibratoStrong = vocal_project::suggestAutomaticCorrections (
        vibratoAnalysis, strongOptions);
    REQUIRE (vibratoStrong.suggestions.size() == 2);
    CHECK (vibratoStrong.suggestions[0].drift == Approx (0.45f));
    CHECK (vibratoStrong.suggestions[0].modulation == Approx (1.0f));

    ProjectModel strongModel;
    const auto strongTrack = strongModel.addAudioTrack ("Strong vocals");
    const auto strongSource = strongModel.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-strong-transition.wav"));
    auto strongClip = strongModel.addClip (
        strongTrack, strongSource, 0.0, 1.5, "Strong automatic correction");
    const juce::String strongFingerprint = "vocal-strong-transition-fingerprint";
    REQUIRE (vocal_project::applyAutomaticClipCorrections (
        strongClip, strongFingerprint, analysis, strongOptions, nullptr).applied);
    const auto strongEdits = vocal_project::clipEdits (
        strongClip, strongFingerprint);
    REQUIRE (strongEdits.edits.size() == 2);
    CHECK (strongEdits.edits[0].transition == Approx (1.0f));
    CHECK (strongEdits.edits[1].transition == Approx (1.0f));

    auto review = analysis;
    review.suitability.level = dsp::vocal::SuitabilityLevel::review;
    const auto blocked = vocal_project::suggestAutomaticCorrections (
        review, conservative);
    CHECK (blocked.blocked);
    CHECK (blocked.error.isNotEmpty());
    CHECK (blocked.suggestions.empty());
    auto malformed = analysis;
    malformed.notes[1].id = 1;
    CHECK (vocal_project::suggestAutomaticCorrections (
        malformed, conservative).blocked);
    auto invalidOptions = conservative;
    invalidOptions.minimumConfidence = std::numeric_limits<float>::quiet_NaN();
    CHECK (vocal_project::suggestAutomaticCorrections (
        analysis, invalidOptions).blocked);

    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-auto-correction.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Automatic correction");
    const juce::String fingerprint = "vocal-auto-correction-fingerprint";
    vocal_project::NoteEdit existing;
    existing.noteId = 1;
    existing.useTarget = true;
    existing.targetMidi = 67.0f;
    existing.pitchCenter = 0.8f;
    existing.formantSemitones = 2.0f;
    existing.gainDb = 3.0f;
    existing.timingOffsetSeconds = 0.02;
    existing.timingScale = 1.05f;
    existing.transition = 0.7f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, existing, nullptr));
    auto uncertain = existing;
    uncertain.noteId = 2;
    uncertain.targetMidi = 65.0f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, uncertain, nullptr));
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    model.undo.clearUndoHistory();
    model.undo.beginNewTransaction ("Apply conservative vocal correction");
    const auto applied = vocal_project::applyAutomaticClipCorrections (
        clip, fingerprint, analysis, conservative, &model.undo);
    REQUIRE (applied.applied);
    CHECK_FALSE (applied.blocked);
    CHECK (applied.changedNotes == 2);
    auto edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.ok());
    REQUIRE (edits.edits.size() == 3);
    CHECK_FALSE (edits.enabled);
    CHECK (edits.edits[0].noteId == 1);
    CHECK (edits.edits[0].targetMidi == Approx (60.0f));
    CHECK (edits.edits[0].pitchCenter == Approx (0.35f));
    CHECK (edits.edits[0].formantSemitones == Approx (2.0f));
    CHECK (edits.edits[0].gainDb == Approx (3.0f));
    CHECK (edits.edits[0].timingOffsetSeconds == Approx (0.02));
    CHECK (edits.edits[0].timingScale == Approx (1.05f));
    CHECK (edits.edits[0].transition == Approx (0.7f));
    CHECK (edits.edits[1].noteId == 2);
    CHECK (edits.edits[1].targetMidi == Approx (65.0f));
    CHECK (edits.edits[2].noteId == 4);
    REQUIRE (model.undo.undo());
    edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 2);
    CHECK (edits.edits[0].targetMidi == Approx (67.0f));
    CHECK_FALSE (edits.enabled);
    REQUIRE (model.undo.redo());
    const auto beforeNoOp = clip.createXml()->toString();
    const auto noOp = vocal_project::applyAutomaticClipCorrections (
        clip, fingerprint, analysis, conservative, &model.undo);
    REQUIRE (noOp.applied);
    CHECK (noOp.changedNotes == 0);
    CHECK (clip.createXml()->toString() == beforeNoOp);

    auto blockedClip = model.addClip (track, sourceId, 2.0, 1.5, "Blocked correction");
    const auto blockedBefore = blockedClip.createXml()->toString();
    const auto rejected = vocal_project::applyAutomaticClipCorrections (
        blockedClip, fingerprint, review, conservative, nullptr);
    CHECK (rejected.blocked);
    CHECK_FALSE (rejected.applied);
    CHECK (blockedClip.createXml()->toString() == blockedBefore);

    auto previewClip = model.addClip (
        track, sourceId, 4.0, 1.5, "Automatic correction preview");
    juce::AudioBuffer<float> previewAudio (1, 72000);
    for (int sample = 0; sample < previewAudio.getNumSamples(); ++sample)
        previewAudio.setSample (0, sample, 0.16f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0 * sample / 48000.0));
    const auto previewBefore = previewClip.createXml()->toString();
    const auto preview = vocal_project::previewAutomaticClipCorrections (
        previewAudio, 48000.0, previewClip, fingerprint, analysis, 0.0,
        conservative);
    const auto repeatedPreview = vocal_project::previewAutomaticClipCorrections (
        previewAudio, 48000.0, previewClip, fingerprint, analysis, 0.0,
        conservative);
    REQUIRE (preview.ok());
    REQUIRE (repeatedPreview.ok());
    CHECK (preview.correction.changedNotes == 2);
    CHECK (preview.render.audio.getNumSamples() == previewAudio.getNumSamples());
    CHECK (previewClip.createXml()->toString() == previewBefore);

    REQUIRE (vocal_project::applyAutomaticClipCorrections (
        previewClip, fingerprint, analysis, conservative, nullptr).applied);
    dsp::vocal::RenderPlanOptions automaticPlan;
    automaticPlan.automaticEditing = true;
    const auto accepted = vocal_project::renderClipWindowNoteEdits (
        previewAudio, 48000.0, previewClip, fingerprint, analysis, 0.0,
        automaticPlan);
    REQUIRE (accepted.rendered);
    float repeatDifference = 0.0f, acceptedDifference = 0.0f;
    for (int sample = 0; sample < previewAudio.getNumSamples(); ++sample)
    {
        repeatDifference = std::max (repeatDifference, std::abs (
            preview.render.audio.getSample (0, sample)
                - repeatedPreview.render.audio.getSample (0, sample)));
        acceptedDifference = std::max (acceptedDifference, std::abs (
            preview.render.audio.getSample (0, sample)
                - accepted.audio.getSample (0, sample)));
    }
    CHECK (repeatDifference < 1.0e-7f);
    CHECK (acceptedDifference < 1.0e-7f);

    const auto blockedPreviewBefore = blockedClip.createXml()->toString();
    const auto blockedPreview = vocal_project::previewAutomaticClipCorrections (
        previewAudio, 48000.0, blockedClip, fingerprint, review, 0.0,
        conservative);
    CHECK_FALSE (blockedPreview.ok());
    CHECK (blockedPreview.correction.blocked);
    CHECK (blockedPreview.render.plan.invalidAnalysis);
    CHECK (blockedClip.createXml()->toString() == blockedPreviewBefore);
    CHECK (std::equal (blockedPreview.render.audio.getReadPointer (0),
                       blockedPreview.render.audio.getReadPointer (0)
                           + previewAudio.getNumSamples(),
                       previewAudio.getReadPointer (0)));
}

TEST_CASE ("Vocal note structure splits and joins as stable clip-local project data",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-structure.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 2.0, "Lead vocal");

    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.10;
    first.endSeconds = 0.70;
    first.centerMidi = 60.0f;
    first.confidence = 0.9f;
    first.curve = { { 0.10, 59.8f, 0.9f }, { 0.40, 60.2f, 0.9f },
                    { 0.70, 60.0f, 0.9f } };
    dsp::vocal::Note second;
    second.id = 2;
    second.startSeconds = 0.80;
    second.endSeconds = 1.20;
    second.centerMidi = 64.0f;
    second.confidence = 0.8f;
    second.curve = { { 0.80, 64.0f, 0.8f }, { 1.20, 64.1f, 0.8f } };
    analysis.notes = { first, second };
    analysis.unpitched.push_back ({ 0.70, 0.80, dsp::vocal::FrameKind::sibilant });
    const juce::String fingerprint = "vocal-structure-fingerprint";

    vocal_project::NoteEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    edit.formantSemitones = 0.5f;
    edit.timingOffsetSeconds = 0.03;
    edit.timingScale = 1.20f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
    model.undo.clearUndoHistory();

    CHECK (vocal_project::splitClipNote (
        clip, fingerprint, analysis, 1, 0.105, nullptr) == 0);
    CHECK_FALSE (clip.getChildWithName (ids::VocalNoteStructure).isValid());
    CHECK_FALSE (vocal_project::joinClipNotes (
        clip, fingerprint, analysis, 1, 999, nullptr));
    CHECK_FALSE (clip.getChildWithName (ids::VocalNoteStructure).isValid());

    model.undo.beginNewTransaction ("Split vocal note");
    const int rightId = vocal_project::splitClipNote (
        clip, fingerprint, analysis, 1, 0.40, &model.undo);
    REQUIRE (rightId == 3);
    auto split = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (split.ok());
    REQUIRE (split.notes.size() == 3);
    CHECK (split.notes[0].id == 1);
    CHECK (split.notes[1].id == 3);
    CHECK (split.notes[2].id == 2);
    CHECK (split.notes[0].startSeconds == Approx (0.10));
    CHECK (split.notes[0].endSeconds == Approx (0.40));
    CHECK (split.notes[1].startSeconds == Approx (0.40));
    CHECK (split.notes[1].endSeconds == Approx (0.70));
    CHECK (split.notes[0].centerMidi == Approx (first.centerMidi));
    CHECK (split.notes[1].centerMidi == Approx (first.centerMidi));
    REQUIRE_FALSE (split.notes[0].curve.empty());
    REQUIRE_FALSE (split.notes[1].curve.empty());
    CHECK (split.notes[0].curve.back().seconds == Approx (0.40));
    CHECK (split.notes[1].curve.front().seconds == Approx (0.40));
    CHECK (split.notes[0].curve.back().midi
           == Approx (split.notes[1].curve.front().midi));

    auto edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 2);
    CHECK (edits.edits[0].noteId == 1);
    CHECK (edits.edits[1].noteId == 3);
    CHECK (edits.edits[1].targetMidi == Approx (62.0));
    CHECK (edits.edits[1].timingScale == Approx (1.20));
    CHECK (edits.edits[1].timingOffsetSeconds == Approx (0.09).margin (1.0e-7));

    auto xml = clip.createXml();
    REQUIRE (xml != nullptr);
    const auto restoredClip = juce::ValueTree::fromXml (*xml);
    const auto restored = vocal_project::structuredNotes (
        restoredClip, fingerprint, analysis);
    REQUIRE (restored.ok());
    REQUIRE (restored.notes.size() == 3);
    CHECK (restored.notes[1].id == rightId);
    CHECK (restored.notes[1].startSeconds == Approx (0.40));

    REQUIRE (model.undo.undo());
    auto original = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (original.ok());
    REQUIRE (original.notes.size() == 2);
    CHECK (original.notes[0].id == 1);
    REQUIRE (vocal_project::clipEdits (clip, fingerprint).edits.size() == 1);
    REQUIRE (model.undo.redo());
    split = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (split.ok());
    REQUIRE (split.notes.size() == 3);
    CHECK (split.notes[1].id == rightId);

    const auto beforeInvalidResize = clip.createXml()->toString();
    CHECK_FALSE (vocal_project::resizeClipNoteBoundary (
        clip, fingerprint, analysis, 1, rightId, 0.115, nullptr));
    CHECK_FALSE (vocal_project::resizeClipNoteBoundary (
        clip, fingerprint, analysis, 1, 2, 0.50, nullptr));
    CHECK (clip.createXml()->toString() == beforeInvalidResize);

    model.undo.beginNewTransaction ("Resize vocal note boundary");
    REQUIRE (vocal_project::resizeClipNoteBoundary (
        clip, fingerprint, analysis, 1, rightId, 0.45, &model.undo));
    auto resized = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (resized.ok());
    REQUIRE (resized.notes.size() == 3);
    CHECK (resized.notes[0].id == 1);
    CHECK (resized.notes[1].id == rightId);
    CHECK (resized.notes[0].endSeconds == Approx (0.45));
    CHECK (resized.notes[1].startSeconds == Approx (0.45));
    CHECK (resized.notes[0].curve.back().midi
           == Approx (resized.notes[1].curve.front().midi));
    edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 2);
    CHECK (edits.edits[1].timingOffsetSeconds == Approx (0.10).margin (1.0e-7));
    REQUIRE (model.undo.undo());
    resized = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (resized.ok());
    CHECK (resized.notes[0].endSeconds == Approx (0.40));
    CHECK (resized.notes[1].startSeconds == Approx (0.40));
    edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 2);
    CHECK (edits.edits[1].timingOffsetSeconds == Approx (0.09).margin (1.0e-7));
    REQUIRE (model.undo.redo());
    resized = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (resized.ok());
    CHECK (resized.notes[0].endSeconds == Approx (0.45));
    CHECK (resized.notes[1].startSeconds == Approx (0.45));

    model.undo.beginNewTransaction ("Join vocal notes");
    REQUIRE (vocal_project::joinClipNotes (
        clip, fingerprint, analysis, 1, rightId, &model.undo));
    const auto joined = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (joined.ok());
    REQUIRE (joined.notes.size() == 2);
    CHECK (joined.notes[0].id == 1);
    CHECK (joined.notes[0].startSeconds == Approx (0.10));
    CHECK (joined.notes[0].endSeconds == Approx (0.70));
    edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 1);
    CHECK (edits.edits[0].noteId == 1);
    CHECK (edits.edits[0].timingOffsetSeconds == Approx (0.03));

    REQUIRE (model.undo.undo());
    split = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (split.ok());
    REQUIRE (split.notes.size() == 3);
    auto conflicting = vocal_project::readEdit (
        vocal_project::findNoteEdit (clip, fingerprint, rightId));
    conflicting.targetMidi = 67.0f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, conflicting, nullptr));
    CHECK_FALSE (vocal_project::joinClipNotes (
        clip, fingerprint, analysis, 1, rightId, nullptr));
    REQUIRE (vocal_project::structuredNotes (clip, fingerprint, analysis).notes.size() == 3);

    auto rightOnlyClip = model.addClip (
        track, sourceId, 2.0, 2.0, "Right-edited vocal");
    auto rightOnlyEdit = edit;
    rightOnlyEdit.noteId = 2;
    rightOnlyEdit.timingOffsetSeconds = 0.08;
    REQUIRE (vocal_project::setClipNoteEdit (
        rightOnlyClip, fingerprint, rightOnlyEdit, nullptr));
    REQUIRE (vocal_project::joinClipNotes (
        rightOnlyClip, fingerprint, analysis, 1, 2, nullptr));
    const auto retargeted = vocal_project::clipEdits (rightOnlyClip, fingerprint);
    REQUIRE (retargeted.edits.size() == 1);
    CHECK (retargeted.edits[0].noteId == 1);
    CHECK (retargeted.edits[0].timingOffsetSeconds
           == Approx (-0.06).margin (1.0e-7));

    auto gapClip = model.addClip (track, sourceId, 4.0, 2.0, "Boundary vocal");
    REQUIRE (vocal_project::resizeClipNoteBoundary (
        gapClip, fingerprint, analysis, 1, 2, 0.75, nullptr));
    const auto throughGap = vocal_project::structuredNotes (
        gapClip, fingerprint, analysis);
    REQUIRE (throughGap.ok());
    REQUIRE (throughGap.notes.size() == 2);
    CHECK (throughGap.notes[0].endSeconds == Approx (0.75));
    CHECK (throughGap.notes[1].startSeconds == Approx (0.75));
    const auto structuredAnalysis = vocal_project::applyStructure (analysis, throughGap);
    REQUIRE (structuredAnalysis.unpitched.size() == 1);
    CHECK (structuredAnalysis.unpitched[0].startSeconds == Approx (0.70));
    CHECK (structuredAnalysis.unpitched[0].endSeconds == Approx (0.80));
    CHECK (structuredAnalysis.unpitched[0].kind == dsp::vocal::FrameKind::sibilant);

    const auto stale = vocal_project::structuredNotes (clip, "changed-audio", analysis);
    CHECK (stale.stale);
    CHECK_FALSE (stale.ok());
    auto malformedClip = clip.createCopy();
    auto malformedStructure = malformedClip.getChildWithName (ids::VocalNoteStructure);
    malformedStructure.getChild (0).setProperty (ids::length, 0.10, nullptr);
    const auto malformed = vocal_project::structuredNotes (
        malformedClip, fingerprint, analysis);
    CHECK_FALSE (malformed.ok());
    CHECK (malformed.error.isNotEmpty());
}

TEST_CASE ("Vocal pitch movement snaps musically and preserves the complete note edit",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-pitch-move.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.0, "Pitch move");

    dsp::vocal::Analysis analysis;
    dsp::vocal::Note note;
    note.id = 7;
    note.startSeconds = 0.10;
    note.endSeconds = 0.80;
    note.centerMidi = 60.0f;
    note.curve = { { 0.10, 60.0f, 0.9f }, { 0.80, 60.2f, 0.9f } };
    analysis.notes.push_back (note);
    const juce::String fingerprint = "vocal-pitch-move-fingerprint";

    CHECK (vocal_project::snappedTargetMidi (
        61.4f, vocal_project::PitchSnapMode::projectScale, 0, 1) == Approx (62.0f));
    CHECK (vocal_project::snappedTargetMidi (
        61.0f, vocal_project::PitchSnapMode::projectScale, 0, 1) == Approx (60.0f));
    CHECK (vocal_project::snappedTargetMidi (
        63.6f, vocal_project::PitchSnapMode::chromatic) == Approx (64.0f));
    CHECK (vocal_project::snappedTargetMidi (
        63.25f, vocal_project::PitchSnapMode::none) == Approx (63.25f));
    CHECK (vocal_project::snappedTargetMidi (
        -20.0f, vocal_project::PitchSnapMode::none) == Approx (0.0f));
    CHECK (vocal_project::snappedTargetMidi (
        200.0f, vocal_project::PitchSnapMode::chromatic) == Approx (127.0f));

    vocal_project::NoteEdit original;
    original.noteId = 7;
    original.useTarget = false;
    original.targetMidi = 61.0f;
    original.pitchCenter = 0.75f;
    original.drift = 0.6f;
    original.modulation = 1.2f;
    original.formantSemitones = -2.0f;
    original.gainDb = 1.5f;
    original.timingOffsetSeconds = 0.04;
    original.timingScale = 1.10f;
    original.transition = 0.8f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, original, nullptr));
    model.undo.clearUndoHistory();

    const auto beforeInvalid = clip.createXml()->toString();
    CHECK_FALSE (vocal_project::moveClipNotePitch (
        clip, fingerprint, analysis, 999, 62.0f,
        vocal_project::PitchSnapMode::chromatic, 0, 0, nullptr).applied);
    CHECK_FALSE (vocal_project::moveClipNotePitch (
        clip, fingerprint, analysis, 7,
        std::numeric_limits<float>::quiet_NaN(),
        vocal_project::PitchSnapMode::none, 0, 0, nullptr).applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    model.undo.beginNewTransaction ("Move vocal note pitch");
    const auto moved = vocal_project::moveClipNotePitch (
        clip, fingerprint, analysis, 7, 61.4f,
        vocal_project::PitchSnapMode::projectScale, 0, 1, &model.undo);
    REQUIRE (moved.applied);
    CHECK (moved.changed);
    CHECK (moved.targetMidi == Approx (62.0f));
    auto edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 1);
    CHECK (edits.edits[0].useTarget);
    CHECK (edits.edits[0].targetMidi == Approx (62.0f));
    CHECK (edits.edits[0].pitchCenter == Approx (0.75f));
    CHECK (edits.edits[0].drift == Approx (0.6f));
    CHECK (edits.edits[0].modulation == Approx (1.2f));
    CHECK (edits.edits[0].formantSemitones == Approx (-2.0f));
    CHECK (edits.edits[0].gainDb == Approx (1.5f));
    CHECK (edits.edits[0].timingOffsetSeconds == Approx (0.04));
    CHECK (edits.edits[0].timingScale == Approx (1.10f));
    CHECK (edits.edits[0].transition == Approx (0.8f));

    REQUIRE (model.undo.undo());
    edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 1);
    CHECK_FALSE (edits.edits[0].useTarget);
    CHECK (edits.edits[0].targetMidi == Approx (61.0f));
    CHECK (edits.edits[0].formantSemitones == Approx (-2.0f));
    REQUIRE (model.undo.redo());
    CHECK (vocal_project::clipEdits (clip, fingerprint).edits[0].targetMidi
           == Approx (62.0f));

    const auto beforeNoOp = clip.createXml()->toString();
    const auto unchanged = vocal_project::moveClipNotePitch (
        clip, fingerprint, analysis, 7, 62.0f,
        vocal_project::PitchSnapMode::chromatic, 0, 0, &model.undo);
    REQUIRE (unchanged.applied);
    CHECK_FALSE (unchanged.changed);
    CHECK (clip.createXml()->toString() == beforeNoOp);
}

TEST_CASE ("Vocal horizontal movement snaps and rejects unsafe timing maps",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-time-move.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Time move");

    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.20;
    first.endSeconds = 0.50;
    first.centerMidi = 60.0f;
    first.curve = { { 0.20, 60.0f, 0.9f }, { 0.50, 60.1f, 0.9f } };
    dsp::vocal::Note second;
    second.id = 2;
    second.startSeconds = 0.70;
    second.endSeconds = 1.00;
    second.centerMidi = 64.0f;
    second.curve = { { 0.70, 64.0f, 0.9f }, { 1.00, 64.0f, 0.9f } };
    analysis.notes = { first, second };
    const juce::String fingerprint = "vocal-time-move-fingerprint";

    vocal_project::NoteEdit firstEdit;
    firstEdit.noteId = 1;
    firstEdit.useTarget = true;
    firstEdit.targetMidi = 62.0f;
    firstEdit.formantSemitones = 1.25f;
    firstEdit.gainDb = -1.0f;
    firstEdit.timingScale = 1.10f;
    firstEdit.transition = 0.7f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, firstEdit, nullptr));
    vocal_project::NoteEdit secondEdit;
    secondEdit.noteId = 2;
    secondEdit.timingScale = 1.05f; // pins the following note for collision checks
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, secondEdit, nullptr));
    model.undo.clearUndoHistory();

    const auto beforeInvalid = clip.createXml()->toString();
    CHECK_FALSE (vocal_project::moveClipNoteTiming (
        clip, fingerprint, analysis, 999, 0.25, 1.5, 0.05, nullptr).applied);
    CHECK_FALSE (vocal_project::moveClipNoteTiming (
        clip, fingerprint, analysis, 1,
        std::numeric_limits<double>::quiet_NaN(), 1.5, 0.05, nullptr).applied);
    CHECK_FALSE (vocal_project::moveClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.25, 1.5, -0.05, nullptr).applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    model.undo.beginNewTransaction ("Move vocal note in time");
    const auto moved = vocal_project::moveClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.263, 1.5, 0.05, &model.undo);
    REQUIRE (moved.applied);
    CHECK (moved.changed);
    CHECK_FALSE (moved.renderPlanRejected);
    CHECK (moved.outputStartSeconds == Approx (0.25));
    CHECK (moved.timingOffsetSeconds == Approx (0.05));
    auto edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 2);
    CHECK (edits.edits[0].targetMidi == Approx (62.0f));
    CHECK (edits.edits[0].formantSemitones == Approx (1.25f));
    CHECK (edits.edits[0].gainDb == Approx (-1.0f));
    CHECK (edits.edits[0].timingOffsetSeconds == Approx (0.05));
    CHECK (edits.edits[0].timingScale == Approx (1.10f));
    CHECK (edits.edits[0].transition == Approx (0.7f));

    const auto beforeCollision = clip.createXml()->toString();
    const auto collision = vocal_project::moveClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.60, 1.5, 0.0, nullptr);
    CHECK_FALSE (collision.applied);
    CHECK (collision.renderPlanRejected);
    CHECK (clip.createXml()->toString() == beforeCollision);

    REQUIRE (model.undo.undo());
    edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 2);
    CHECK (edits.edits[0].timingOffsetSeconds == Approx (0.0));
    CHECK (edits.edits[0].timingScale == Approx (1.10f));
    REQUIRE (model.undo.redo());
    CHECK (vocal_project::clipEdits (clip, fingerprint).edits[0].timingOffsetSeconds
           == Approx (0.05));

    const auto beforeNoOp = clip.createXml()->toString();
    const auto unchanged = vocal_project::moveClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.251, 1.5, 0.05, &model.undo);
    REQUIRE (unchanged.applied);
    CHECK_FALSE (unchanged.changed);
    CHECK (clip.createXml()->toString() == beforeNoOp);

    auto neutralClip = model.addClip (track, sourceId, 2.0, 1.5, "Neutral time move");
    const auto neutral = vocal_project::moveClipNoteTiming (
        neutralClip, fingerprint, analysis, 1, 0.20, 1.5, 0.0, nullptr);
    REQUIRE (neutral.applied);
    CHECK_FALSE (neutral.changed);
    CHECK_FALSE (neutralClip.getChildWithName (ids::VocalPitchEdits).isValid());
}

TEST_CASE ("Vocal duration resizing snaps and preflights the complete timing map",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-time-resize.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Time resize");

    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.20;
    first.endSeconds = 0.50;
    first.centerMidi = 60.0f;
    first.curve = { { 0.20, 60.0f, 0.9f }, { 0.50, 60.1f, 0.9f } };
    dsp::vocal::Note second;
    second.id = 2;
    second.startSeconds = 0.80;
    second.endSeconds = 1.10;
    second.centerMidi = 64.0f;
    second.curve = { { 0.80, 64.0f, 0.9f }, { 1.10, 64.0f, 0.9f } };
    analysis.notes = { first, second };
    const juce::String fingerprint = "vocal-time-resize-fingerprint";

    vocal_project::NoteEdit firstEdit;
    firstEdit.noteId = 1;
    firstEdit.useTarget = true;
    firstEdit.targetMidi = 62.0f;
    firstEdit.pitchCenter = 0.8f;
    firstEdit.formantSemitones = 1.25f;
    firstEdit.gainDb = -1.0f;
    firstEdit.timingOffsetSeconds = 0.05;
    firstEdit.transition = 0.7f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, firstEdit, nullptr));
    vocal_project::NoteEdit secondEdit;
    secondEdit.noteId = 2;
    secondEdit.timingScale = 1.05f; // pin the following region
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, secondEdit, nullptr));
    model.undo.clearUndoHistory();

    const auto beforeInvalid = clip.createXml()->toString();
    CHECK_FALSE (vocal_project::resizeClipNoteTiming (
        clip, fingerprint, analysis, 999, 0.60, 1.5, 0.05, nullptr).applied);
    CHECK_FALSE (vocal_project::resizeClipNoteTiming (
        clip, fingerprint, analysis, 1,
        std::numeric_limits<double>::quiet_NaN(), 1.5, 0.05, nullptr).applied);
    CHECK_FALSE (vocal_project::resizeClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.60, 1.5, -0.05, nullptr).applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    model.undo.beginNewTransaction ("Resize vocal note duration");
    const auto resized = vocal_project::resizeClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.613, 1.5, 0.05, &model.undo);
    REQUIRE (resized.applied);
    CHECK (resized.changed);
    CHECK_FALSE (resized.renderPlanRejected);
    CHECK (resized.outputEndSeconds == Approx (0.60));
    CHECK (resized.timingScale == Approx (1.1666667f).margin (1.0e-6));
    auto edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 2);
    CHECK (edits.edits[0].targetMidi == Approx (62.0f));
    CHECK (edits.edits[0].pitchCenter == Approx (0.8f));
    CHECK (edits.edits[0].formantSemitones == Approx (1.25f));
    CHECK (edits.edits[0].gainDb == Approx (-1.0f));
    CHECK (edits.edits[0].timingOffsetSeconds == Approx (0.05));
    CHECK (edits.edits[0].timingScale == Approx (1.1666667f).margin (1.0e-6));
    CHECK (edits.edits[0].transition == Approx (0.7f));

    const auto beforeCollision = clip.createXml()->toString();
    const auto collision = vocal_project::resizeClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.90, 1.5, 0.0, nullptr);
    CHECK_FALSE (collision.applied);
    CHECK (collision.renderPlanRejected);
    CHECK (clip.createXml()->toString() == beforeCollision);
    const auto tooShort = vocal_project::resizeClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.30, 1.5, 0.0, nullptr);
    CHECK_FALSE (tooShort.applied);
    CHECK (tooShort.renderPlanRejected);
    CHECK (clip.createXml()->toString() == beforeCollision);

    REQUIRE (model.undo.undo());
    edits = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (edits.edits.size() == 2);
    CHECK (edits.edits[0].timingOffsetSeconds == Approx (0.05));
    CHECK (edits.edits[0].timingScale == Approx (1.0f));
    REQUIRE (model.undo.redo());
    CHECK (vocal_project::clipEdits (clip, fingerprint).edits[0].timingScale
           == Approx (1.1666667f).margin (1.0e-6));

    const auto beforeNoOp = clip.createXml()->toString();
    const auto unchanged = vocal_project::resizeClipNoteTiming (
        clip, fingerprint, analysis, 1, 0.599, 1.5, 0.05, &model.undo);
    REQUIRE (unchanged.applied);
    CHECK_FALSE (unchanged.changed);
    CHECK (clip.createXml()->toString() == beforeNoOp);

    auto neutralClip = model.addClip (track, sourceId, 2.0, 1.5, "Neutral time resize");
    const auto neutral = vocal_project::resizeClipNoteTiming (
        neutralClip, fingerprint, analysis, 1, 0.50, 1.5, 0.0, nullptr);
    REQUIRE (neutral.applied);
    CHECK_FALSE (neutral.changed);
    CHECK_FALSE (neutralClip.getChildWithName (ids::VocalPitchEdits).isValid());
}

TEST_CASE ("Vocal before-after bypass preserves edits and controls rendering",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-audition-bypass.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.0, "Audition bypass");
    const juce::String fingerprint = "vocal-audition-fingerprint";

    vocal_project::NoteEdit edit;
    edit.noteId = 4;
    edit.useTarget = true;
    edit.targetMidi = 65.0f;
    edit.pitchCenter = 0.8f;
    edit.formantSemitones = -1.5f;
    edit.gainDb = 2.0f;
    edit.timingOffsetSeconds = 0.03;
    edit.timingScale = 1.1f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
    model.undo.clearUndoHistory();

    auto state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE_FALSE (state.stale);
    CHECK (state.enabled);
    REQUIRE (state.edits.size() == 1);
    REQUIRE (vocal_project::renderEdits (state).size() == 1);
    const auto noteXml = clip.getChildWithName (ids::VocalPitchEdits)
        .getChild (0).createXml()->toString();

    model.undo.beginNewTransaction ("Bypass vocal edits");
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, &model.undo));
    state = vocal_project::clipEdits (clip, fingerprint);
    CHECK_FALSE (state.enabled);
    REQUIRE (state.edits.size() == 1);
    CHECK (vocal_project::renderEdits (state).empty());
    CHECK (state.edits[0].targetMidi == Approx (65.0f));
    CHECK (state.edits[0].formantSemitones == Approx (-1.5f));
    CHECK (state.edits[0].timingOffsetSeconds == Approx (0.03));
    CHECK (clip.getChildWithName (ids::VocalPitchEdits)
        .getChild (0).createXml()->toString() == noteXml);

    auto xml = clip.createXml();
    REQUIRE (xml != nullptr);
    const auto restoredClip = juce::ValueTree::fromXml (*xml);
    const auto restored = vocal_project::clipEdits (restoredClip, fingerprint);
    CHECK_FALSE (restored.enabled);
    REQUIRE (restored.edits.size() == 1);
    CHECK (vocal_project::renderEdits (restored).empty());

    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    CHECK (state.enabled);
    CHECK (vocal_project::renderEdits (state).size() == 1);
    REQUIRE (model.undo.redo());
    CHECK_FALSE (vocal_project::clipEdits (clip, fingerprint).enabled);

    const auto beforeStale = clip.createXml()->toString();
    CHECK_FALSE (vocal_project::setClipVocalEditsEnabled (
        clip, "changed-audio", true, nullptr));
    CHECK (clip.createXml()->toString() == beforeStale);
    CHECK (vocal_project::renderEdits (
        vocal_project::clipEdits (clip, "changed-audio")).empty());

    model.undo.beginNewTransaction ("Enable vocal edits");
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, true, &model.undo));
    state = vocal_project::clipEdits (clip, fingerprint);
    CHECK (state.enabled);
    CHECK (vocal_project::renderEdits (state).size() == 1);
    CHECK_FALSE (clip.getChildWithName (ids::VocalPitchEdits)
        .hasProperty (ids::enabled));
    CHECK (clip.getChildWithName (ids::VocalPitchEdits)
        .getChild (0).createXml()->toString() == noteXml);

    auto emptyClip = model.addClip (track, sourceId, 2.0, 1.0, "No vocal edits");
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        emptyClip, fingerprint, false, nullptr));
    CHECK_FALSE (emptyClip.getChildWithName (ids::VocalPitchEdits).isValid());
}

TEST_CASE ("Vocal preview and bounce share one deterministic clip resolver",
           "[model][vocal-pitch]")
{
    constexpr double sampleRate = 48000.0;
    constexpr int sampleCount = 12000;
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-shared-render.wav"));
    auto clip = model.addClip (track, sourceId, 0.0,
                               sampleCount / sampleRate, "Shared render");
    const juce::String fingerprint = "vocal-shared-render-fingerprint";

    dsp::vocal::Analysis analysis;
    analysis.sampleRate = sampleRate;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.03;
    note.endSeconds = 0.20;
    note.centerMidi = 57.0f;
    note.confidence = 0.95f;
    note.curve = { { 0.03, 57.0f, 0.95f }, { 0.11, 57.0f, 0.95f },
                   { 0.20, 57.0f, 0.95f } };
    analysis.notes.push_back (note);

    vocal_project::NoteEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 59.0f;
    edit.transition = 0.6f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
    REQUIRE (vocal_project::splitClipNote (
        clip, fingerprint, analysis, 1, 0.11, nullptr) == 2);

    const auto resolved = vocal_project::resolveClipRenderState (
        clip, fingerprint, analysis);
    REQUIRE (resolved.ok());
    CHECK_FALSE (resolved.bypassed);
    REQUIRE (resolved.analysis.notes.size() == 2);
    REQUIRE (resolved.edits.size() == 2);
    CHECK (resolved.analysis.notes[0].id == 1);
    CHECK (resolved.analysis.notes[1].id == 2);
    CHECK (resolved.edits[0].noteId == 1);
    CHECK (resolved.edits[1].noteId == 2);

    juce::AudioBuffer<float> input (1, sampleCount);
    for (int sample = 0; sample < sampleCount; ++sample)
        input.setSample (0, sample, 0.2f * (float) std::sin (
            2.0 * M_PI * 220.0 * sample / sampleRate));
    const auto preview = vocal_project::renderClipNoteEdits (
        input, sampleRate, clip, fingerprint, analysis);
    const auto bounce = vocal_project::renderClipNoteEdits (
        input, sampleRate, clip, fingerprint, analysis);
    REQUIRE (preview.rendered);
    REQUIRE (bounce.rendered);
    REQUIRE (preview.audio.getNumSamples() == sampleCount);
    REQUIRE (bounce.audio.getNumSamples() == sampleCount);
    float editDifference = 0.0f;
    float repeatDifference = 0.0f;
    for (int sample = 0; sample < sampleCount; ++sample)
    {
        editDifference = std::max (editDifference,
            std::abs (preview.audio.getSample (0, sample) - input.getSample (0, sample)));
        repeatDifference = std::max (repeatDifference,
            std::abs (preview.audio.getSample (0, sample)
                      - bounce.audio.getSample (0, sample)));
    }
    CHECK (editDifference > 1.0e-4f);
    CHECK (repeatDifference < 1.0e-7f);

    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    const auto bypassed = vocal_project::resolveClipRenderState (
        clip, fingerprint, analysis);
    REQUIRE (bypassed.ok());
    CHECK (bypassed.bypassed);
    CHECK (bypassed.edits.empty());
    REQUIRE (bypassed.analysis.notes.size() == 2);
    const auto dry = vocal_project::renderClipNoteEdits (
        input, sampleRate, clip, fingerprint, analysis);
    REQUIRE (dry.rendered);
    CHECK (std::equal (dry.audio.getReadPointer (0),
                       dry.audio.getReadPointer (0) + sampleCount,
                       input.getReadPointer (0)));

    const auto stale = vocal_project::resolveClipRenderState (
        clip, "changed-audio", analysis);
    CHECK (stale.stale);
    CHECK_FALSE (stale.ok());
    const auto staleRender = vocal_project::renderClipNoteEdits (
        input, sampleRate, clip, "changed-audio", analysis);
    CHECK_FALSE (staleRender.rendered);
    CHECK (staleRender.plan.invalidAnalysis);
    CHECK (std::equal (staleRender.audio.getReadPointer (0),
                       staleRender.audio.getReadPointer (0) + sampleCount,
                       input.getReadPointer (0)));

    auto malformedClip = clip.createCopy();
    malformedClip.getChildWithName (ids::VocalNoteStructure)
        .getChild (0).setProperty (ids::length, 0.001, nullptr);
    const auto malformed = vocal_project::resolveClipRenderState (
        malformedClip, fingerprint, analysis);
    CHECK_FALSE (malformed.ok());
    CHECK (malformed.error.isNotEmpty());
}

TEST_CASE ("Vocal correction controls update partially without disturbing pitch or timing",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-control-edit.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.0, "Control edit");
    const juce::String fingerprint = "vocal-control-edit-fingerprint";
    dsp::vocal::Analysis analysis;
    dsp::vocal::Note note;
    note.id = 5;
    note.startSeconds = 0.10;
    note.endSeconds = 0.80;
    note.centerMidi = 60.0f;
    note.curve = { { 0.10, 60.0f, 0.9f }, { 0.80, 60.1f, 0.9f } };
    analysis.notes.push_back (note);

    vocal_project::NoteEdit original;
    original.noteId = 5;
    original.useTarget = true;
    original.targetMidi = 65.0f;
    original.pitchCenter = 0.9f;
    original.drift = 0.8f;
    original.modulation = 0.7f;
    original.formantSemitones = -1.0f;
    original.gainDb = 2.0f;
    original.timingOffsetSeconds = 0.04;
    original.timingScale = 1.1f;
    original.transition = 0.6f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, original, nullptr));
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    model.undo.clearUndoHistory();

    const auto beforeInvalid = clip.createXml()->toString();
    vocal_project::NoteControlPatch invalid;
    invalid.gainDb = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE (vocal_project::updateClipNoteControls (
        clip, fingerprint, analysis, 5, invalid, nullptr).applied);
    CHECK_FALSE (vocal_project::updateClipNoteControls (
        clip, fingerprint, analysis, 999, {}, nullptr).applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    const auto empty = vocal_project::updateClipNoteControls (
        clip, fingerprint, analysis, 5, {}, nullptr);
    REQUIRE (empty.applied);
    CHECK_FALSE (empty.changed);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    vocal_project::NoteControlPatch patch;
    patch.pitchCenter = -0.2f;
    patch.drift = 3.0f;
    patch.modulation = 1.5f;
    patch.formantSemitones = 20.0f;
    patch.gainDb = -100.0f;
    patch.transition = 2.0f;
    model.undo.beginNewTransaction ("Adjust vocal note controls");
    const auto changed = vocal_project::updateClipNoteControls (
        clip, fingerprint, analysis, 5, patch, &model.undo);
    REQUIRE (changed.applied);
    CHECK (changed.changed);
    CHECK (changed.edit.noteId == 5);
    CHECK (changed.edit.useTarget);
    CHECK (changed.edit.targetMidi == Approx (65.0f));
    CHECK (changed.edit.pitchCenter == Approx (0.0f));
    CHECK (changed.edit.drift == Approx (2.0f));
    CHECK (changed.edit.modulation == Approx (1.5f));
    CHECK (changed.edit.formantSemitones == Approx (12.0f));
    CHECK (changed.edit.gainDb == Approx (-60.0f));
    CHECK (changed.edit.timingOffsetSeconds == Approx (0.04));
    CHECK (changed.edit.timingScale == Approx (1.1f));
    CHECK (changed.edit.transition == Approx (1.0f));
    auto state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 1);
    CHECK_FALSE (state.enabled);
    CHECK (state.edits[0].targetMidi == Approx (65.0f));
    CHECK (state.edits[0].timingOffsetSeconds == Approx (0.04));

    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 1);
    CHECK_FALSE (state.enabled);
    CHECK (state.edits[0].pitchCenter == Approx (0.9f));
    CHECK (state.edits[0].drift == Approx (0.8f));
    CHECK (state.edits[0].targetMidi == Approx (65.0f));
    CHECK (state.edits[0].timingScale == Approx (1.1f));
    REQUIRE (model.undo.redo());
    CHECK (vocal_project::clipEdits (clip, fingerprint).edits[0].gainDb
           == Approx (-60.0f));

    const auto beforeNoOp = clip.createXml()->toString();
    const auto unchanged = vocal_project::updateClipNoteControls (
        clip, fingerprint, analysis, 5, patch, &model.undo);
    REQUIRE (unchanged.applied);
    CHECK_FALSE (unchanged.changed);
    CHECK (clip.createXml()->toString() == beforeNoOp);

    auto neutralClip = model.addClip (track, sourceId, 2.0, 1.0, "Neutral controls");
    vocal_project::NoteControlPatch defaults;
    defaults.pitchCenter = 1.0f;
    defaults.drift = 1.0f;
    defaults.modulation = 1.0f;
    defaults.formantSemitones = 0.0f;
    defaults.gainDb = 0.0f;
    defaults.transition = 0.5f;
    const auto neutral = vocal_project::updateClipNoteControls (
        neutralClip, fingerprint, analysis, 5, defaults, nullptr);
    REQUIRE (neutral.applied);
    CHECK_FALSE (neutral.changed);
    CHECK_FALSE (neutralClip.getChildWithName (ids::VocalPitchEdits).isValid());
}

TEST_CASE ("Vocal reset operations preserve structure selectively and undo completely",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-reset.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Reset edits");
    const juce::String fingerprint = "vocal-reset-fingerprint";
    dsp::vocal::Analysis analysis;
    dsp::vocal::Note first;
    first.id = 1;
    first.startSeconds = 0.10;
    first.endSeconds = 0.60;
    first.centerMidi = 60.0f;
    first.curve = { { 0.10, 60.0f, 0.9f }, { 0.60, 60.0f, 0.9f } };
    dsp::vocal::Note second;
    second.id = 2;
    second.startSeconds = 0.70;
    second.endSeconds = 1.20;
    second.centerMidi = 64.0f;
    second.curve = { { 0.70, 64.0f, 0.9f }, { 1.20, 64.0f, 0.9f } };
    analysis.notes = { first, second };

    vocal_project::NoteEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    edit.formantSemitones = 1.0f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
    const int rightId = vocal_project::splitClipNote (
        clip, fingerprint, analysis, 1, 0.35, nullptr);
    REQUIRE (rightId == 3);
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    model.undo.clearUndoHistory();
    auto state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 2);
    CHECK_FALSE (state.enabled);
    REQUIRE (vocal_project::structuredNotes (
        clip, fingerprint, analysis).notes.size() == 3);

    const auto beforeInvalid = clip.createXml()->toString();
    CHECK_FALSE (vocal_project::removeClipNoteEdit (
        clip, "changed-audio", rightId, nullptr));
    REQUIRE (vocal_project::removeClipNoteEdit (
        clip, fingerprint, 999, nullptr));
    CHECK (clip.createXml()->toString() == beforeInvalid);

    model.undo.beginNewTransaction ("Reset one vocal note");
    REQUIRE (vocal_project::removeClipNoteEdit (
        clip, fingerprint, rightId, &model.undo));
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 1);
    CHECK (state.edits[0].noteId == 1);
    CHECK_FALSE (state.enabled);
    REQUIRE (vocal_project::structuredNotes (
        clip, fingerprint, analysis).notes.size() == 3);
    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 2);
    CHECK_FALSE (state.enabled);
    REQUIRE (model.undo.redo());
    REQUIRE (vocal_project::clipEdits (clip, fingerprint).edits.size() == 1);

    model.undo.beginNewTransaction ("Clear vocal corrections");
    REQUIRE (vocal_project::clearClipNoteEdits (
        clip, fingerprint, &model.undo));
    CHECK_FALSE (clip.getChildWithName (ids::VocalPitchEdits).isValid());
    auto structured = vocal_project::structuredNotes (clip, fingerprint, analysis);
    REQUIRE (structured.ok());
    REQUIRE (structured.notes.size() == 3);
    CHECK (structured.notes[1].id == rightId);
    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 1);
    CHECK_FALSE (state.enabled);

    model.undo.beginNewTransaction ("Reset last vocal note");
    REQUIRE (vocal_project::removeClipNoteEdit (
        clip, fingerprint, 1, &model.undo));
    CHECK_FALSE (clip.getChildWithName (ids::VocalPitchEdits).isValid());
    REQUIRE (model.undo.undo());
    REQUIRE (vocal_project::clipEdits (clip, fingerprint).edits.size() == 1);

    auto fullResetClip = model.addClip (track, sourceId, 2.0, 1.5, "Full reset");
    REQUIRE (vocal_project::setClipNoteEdit (
        fullResetClip, fingerprint, edit, nullptr));
    REQUIRE (vocal_project::splitClipNote (
        fullResetClip, fingerprint, analysis, 1, 0.35, nullptr) == rightId);
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        fullResetClip, fingerprint, false, nullptr));
    model.undo.clearUndoHistory();
    const auto beforeStaleReset = fullResetClip.createXml()->toString();
    CHECK_FALSE (vocal_project::resetClipVocalEditing (
        fullResetClip, "changed-audio", nullptr));
    CHECK (fullResetClip.createXml()->toString() == beforeStaleReset);

    model.undo.beginNewTransaction ("Revert vocal editing");
    REQUIRE (vocal_project::resetClipVocalEditing (
        fullResetClip, fingerprint, &model.undo));
    CHECK_FALSE (fullResetClip.getChildWithName (ids::VocalPitchEdits).isValid());
    CHECK_FALSE (fullResetClip.getChildWithName (ids::VocalNoteStructure).isValid());
    structured = vocal_project::structuredNotes (fullResetClip, fingerprint, analysis);
    REQUIRE (structured.ok());
    REQUIRE (structured.notes.size() == 2);
    CHECK (structured.notes[0].id == 1);
    CHECK (structured.notes[1].id == 2);
    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (fullResetClip, fingerprint);
    REQUIRE (state.edits.size() == 2);
    CHECK_FALSE (state.enabled);
    structured = vocal_project::structuredNotes (fullResetClip, fingerprint, analysis);
    REQUIRE (structured.ok());
    REQUIRE (structured.notes.size() == 3);
    CHECK (structured.notes[1].id == rightId);

    auto emptyClip = model.addClip (track, sourceId, 4.0, 1.5, "Nothing to reset");
    REQUIRE (vocal_project::resetClipVocalEditing (
        emptyClip, fingerprint, nullptr));
    CHECK_FALSE (emptyClip.getChildWithName (ids::VocalPitchEdits).isValid());
    CHECK_FALSE (emptyClip.getChildWithName (ids::VocalNoteStructure).isValid());
}

TEST_CASE ("Vocal selected-note reset is atomic and preserves structure",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-batch-reset.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Batch reset");
    const juce::String fingerprint = "vocal-batch-reset-fingerprint";
    dsp::vocal::Analysis analysis;
    for (const auto [id, start, centre] : {
        std::tuple<int, double, float> { 1, 0.10, 60.0f },
        std::tuple<int, double, float> { 2, 0.70, 64.0f },
        std::tuple<int, double, float> { 3, 1.10, 67.0f } })
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = start + (id == 1 ? 0.50 : 0.30);
        note.centerMidi = centre;
        note.curve = { { start, centre, 0.9f },
                       { note.endSeconds, centre, 0.9f } };
        analysis.notes.push_back (note);
    }

    vocal_project::NoteEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
    const int splitId = vocal_project::splitClipNote (
        clip, fingerprint, analysis, 1, 0.35, nullptr);
    REQUIRE (splitId == 4);
    edit.noteId = 3;
    edit.targetMidi = 69.0f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    model.undo.clearUndoHistory();

    const auto beforeInvalid = clip.createXml()->toString();
    const auto invalid = vocal_project::removeClipNoteEdits (
        clip, fingerprint, analysis, { 1, 999 }, nullptr);
    CHECK_FALSE (invalid.applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);
    CHECK_FALSE (vocal_project::removeClipNoteEdits (
        clip, fingerprint, analysis, { 0, 1 }, nullptr).applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    model.undo.beginNewTransaction ("Reset selected vocal notes");
    const auto reset = vocal_project::removeClipNoteEdits (
        clip, fingerprint, analysis, { 2, 1, 1 }, &model.undo);
    REQUIRE (reset.applied);
    CHECK (reset.requestedNotes == 2);
    CHECK (reset.changedNotes == 1);
    auto state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.ok());
    REQUIRE (state.edits.size() == 2);
    CHECK (state.edits[0].noteId == 3);
    CHECK (state.edits[1].noteId == splitId);
    CHECK_FALSE (state.enabled);
    const auto structured = vocal_project::structuredNotes (
        clip, fingerprint, analysis);
    REQUIRE (structured.ok());
    REQUIRE (structured.notes.size() == 4);
    CHECK (structured.notes[1].id == splitId);

    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 3);
    CHECK_FALSE (state.enabled);
    REQUIRE (model.undo.redo());
    REQUIRE (vocal_project::clipEdits (clip, fingerprint).edits.size() == 2);

    const auto beforeNoOp = clip.createXml()->toString();
    const auto noOp = vocal_project::removeClipNoteEdits (
        clip, fingerprint, analysis, { 1, 2 }, &model.undo);
    REQUIRE (noOp.applied);
    CHECK (noOp.changedNotes == 0);
    CHECK (clip.createXml()->toString() == beforeNoOp);

    model.undo.beginNewTransaction ("Reset remaining vocal notes");
    const auto cleared = vocal_project::removeClipNoteEdits (
        clip, fingerprint, analysis, { 3, splitId }, &model.undo);
    REQUIRE (cleared.applied);
    CHECK (cleared.changedNotes == 2);
    CHECK_FALSE (clip.getChildWithName (ids::VocalPitchEdits).isValid());
    REQUIRE (vocal_project::structuredNotes (
        clip, fingerprint, analysis).notes.size() == 4);
    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 2);
    CHECK_FALSE (state.enabled);

    auto neutralClip = model.addClip (track, sourceId, 2.0, 1.5, "Neutral reset");
    const auto neutral = vocal_project::removeClipNoteEdits (
        neutralClip, fingerprint, analysis, { 1, 2 }, nullptr);
    REQUIRE (neutral.applied);
    CHECK (neutral.changedNotes == 0);
    CHECK_FALSE (neutralClip.getChildWithName (ids::VocalPitchEdits).isValid());
    const auto empty = vocal_project::removeClipNoteEdits (
        neutralClip, fingerprint, analysis, {}, nullptr);
    REQUIRE (empty.applied);
    CHECK (empty.requestedNotes == 0);
}

TEST_CASE ("Vocal clip copies preserve analysis and independent editing state",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-copy-state.wav"));
    auto source = model.getSourceById (sourceId);
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Edited vocal");
    const juce::String fingerprint = "vocal-copy-state-fingerprint";

    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    for (const auto [id, start, end, centre] : {
        std::tuple<int, double, double, float> { 1, 0.10, 0.70, 60.0f },
        std::tuple<int, double, double, float> { 2, 0.80, 1.30, 64.0f } })
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = centre;
        note.confidence = 0.9f;
        note.curve = { { start, centre, 0.9f }, { end, centre, 0.9f } };
        analysis.notes.push_back (note);
    }
    REQUIRE (vocal_project::storeAnalysis (source, analysis, fingerprint));
    vocal_project::NoteEdit edit;
    edit.noteId = 1;
    edit.useTarget = true;
    edit.targetMidi = 62.0f;
    edit.formantSemitones = 1.0f;
    REQUIRE (vocal_project::setClipNoteEdit (clip, fingerprint, edit, nullptr));
    const int splitId = vocal_project::splitClipNote (
        clip, fingerprint, analysis, 1, 0.40, nullptr);
    REQUIRE (splitId == 3);
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));

    const auto assertCopiedState = [&] (const juce::ValueTree& copied)
    {
        const auto copiedSource = model.getSourceById (copied[ids::contentRef]);
        REQUIRE (copiedSource.isValid());
        const auto decoded = vocal_project::decodeAnalysis (
            copiedSource.getChildWithName (ids::VocalAnalysis), fingerprint);
        REQUIRE (decoded.ok());
        REQUIRE (decoded.analysis.notes.size() == 2);
        const auto structure = vocal_project::structuredNotes (
            copied, fingerprint, decoded.analysis);
        REQUIRE (structure.ok());
        REQUIRE (structure.notes.size() == 3);
        CHECK (structure.notes[1].id == splitId);
        const auto edits = vocal_project::clipEdits (copied, fingerprint);
        REQUIRE (edits.ok());
        REQUIRE (edits.edits.size() == 2);
        CHECK_FALSE (edits.enabled);
        CHECK (edits.edits[0].targetMidi == Approx (62.0f));
        CHECK (edits.edits[1].noteId == splitId);
    };

    model.undo.clearUndoHistory();
    model.undo.beginNewTransaction ("Duplicate edited vocal");
    auto independent = model.duplicateClipCopy (clip);
    REQUIRE (independent.isValid());
    CHECK (independent[ids::contentRef].toString() != clip[ids::contentRef].toString());
    assertCopiedState (independent);
    REQUIRE (vocal_project::moveClipNotePitch (
        independent, fingerprint, analysis, 1, 67.0f,
        vocal_project::PitchSnapMode::none, 0, 0, &model.undo).applied);
    CHECK (vocal_project::clipEdits (independent, fingerprint).edits[0].targetMidi
           == Approx (67.0f));
    CHECK (vocal_project::clipEdits (clip, fingerprint).edits[0].targetMidi
           == Approx (62.0f));

    model.undo.beginNewTransaction ("Clone edited vocal");
    auto clone = model.duplicateClipClone (clip);
    REQUIRE (clone.isValid());
    CHECK (clone[ids::contentRef].toString() == clip[ids::contentRef].toString());
    assertCopiedState (clone);
    vocal_project::NoteControlPatch patch;
    patch.gainDb = 4.0f;
    REQUIRE (vocal_project::updateClipNoteControls (
        clone, fingerprint, analysis, 1, patch, &model.undo).applied);
    CHECK (vocal_project::clipEdits (clone, fingerprint).edits[0].gainDb
           == Approx (4.0f));
    CHECK (vocal_project::clipEdits (clip, fingerprint).edits[0].gainDb
           == Approx (0.0f));

    model.copyClipsToClipboard ({ clip });
    model.removeClip (clip);
    const auto pasted = model.pasteClipboard (track, 6.0);
    REQUIRE (pasted.size() == 1);
    CHECK (pasted[0][ids::contentRef].toString() != sourceId);
    assertCopiedState (pasted[0]);
    const auto pastedResolved = vocal_project::resolveClipRenderState (
        pasted[0], fingerprint, analysis);
    REQUIRE (pastedResolved.ok());
    CHECK (pastedResolved.bypassed);
    REQUIRE (pastedResolved.analysis.notes.size() == 3);
}

TEST_CASE ("Vocal source windows crop split clips without losing stable state",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-source-window.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Windowed vocal");
    const juce::String fingerprint = "vocal-source-window-fingerprint";
    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    for (const auto [id, start, end, centre] : {
        std::tuple<int, double, double, float> { 1, 0.10, 0.70, 60.0f },
        std::tuple<int, double, double, float> { 2, 0.80, 1.30, 64.0f } })
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = end;
        note.centerMidi = centre;
        note.confidence = 0.9f;
        note.curve = { { start, centre - 0.1f, 0.9f },
                       { end, centre + 0.1f, 0.9f } };
        analysis.notes.push_back (note);
    }
    analysis.unpitched.push_back ({ 0.70, 0.80,
                                    dsp::vocal::FrameKind::sibilant });
    analysis.frames.push_back ({ 9600, 0.20, dsp::vocal::FrameKind::voiced });
    analysis.frames.push_back ({ 17280, 0.36, dsp::vocal::FrameKind::voiced });

    vocal_project::NoteEdit firstEdit;
    firstEdit.noteId = 1;
    firstEdit.useTarget = true;
    firstEdit.targetMidi = 62.0f;
    firstEdit.timingOffsetSeconds = 0.03;
    firstEdit.timingScale = 1.10f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, firstEdit, nullptr));
    const int splitId = vocal_project::splitClipNote (
        clip, fingerprint, analysis, 1, 0.40, nullptr);
    REQUIRE (splitId == 3);
    vocal_project::NoteEdit secondEdit;
    secondEdit.noteId = 2;
    secondEdit.gainDb = 2.0f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, secondEdit, nullptr));
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));

    const auto window = vocal_project::resolveClipWindowState (
        clip, fingerprint, analysis, 0.35, 0.60);
    REQUIRE (window.ok());
    CHECK (window.bypassed);
    REQUIRE (window.analysis.notes.size() == 3);
    CHECK (window.analysis.notes[0].id == 1);
    CHECK (window.analysis.notes[0].startSeconds == Approx (0.0));
    CHECK (window.analysis.notes[0].endSeconds == Approx (0.05));
    CHECK (window.analysis.notes[0].curve.front().seconds == Approx (0.0));
    CHECK (window.analysis.notes[1].id == splitId);
    CHECK (window.analysis.notes[1].startSeconds == Approx (0.05));
    CHECK (window.analysis.notes[1].endSeconds == Approx (0.35));
    CHECK (window.analysis.notes[2].id == 2);
    CHECK (window.analysis.notes[2].startSeconds == Approx (0.45));
    CHECK (window.analysis.notes[2].endSeconds == Approx (0.60));
    REQUIRE (window.analysis.unpitched.size() == 1);
    CHECK (window.analysis.unpitched[0].startSeconds == Approx (0.35));
    CHECK (window.analysis.unpitched[0].endSeconds == Approx (0.45));
    REQUIRE (window.analysis.frames.size() == 1);
    CHECK (window.analysis.frames[0].seconds == Approx (0.01));
    CHECK (window.analysis.frames[0].sample == 480);
    REQUIRE (window.edits.size() == 3);
    CHECK (window.edits[0].noteId == 1);
    CHECK (window.edits[0].timingOffsetSeconds == Approx (0.055));
    CHECK (window.edits[2].noteId == splitId);
    CHECK (window.edits[2].timingOffsetSeconds == Approx (0.06));

    CHECK_FALSE (vocal_project::resolveClipWindowState (
        clip, fingerprint, analysis, -0.1, 1.0).ok());
    CHECK_FALSE (vocal_project::resolveClipWindowState (
        clip, fingerprint, analysis, 0.0, 0.0).ok());
    CHECK (vocal_project::resolveClipWindowState (
        clip, "changed-audio", analysis, 0.0, 1.0).stale);

    auto right = model.splitClip (clip, 0.35);
    REQUIRE (right.isValid());
    CHECK (model.clipOffsetSeconds (right) == Approx (0.35));
    const auto leftWindow = vocal_project::resolveClipWindowState (
        clip, fingerprint, analysis, model.clipOffsetSeconds (clip),
        model.clipLengthSeconds (clip));
    REQUIRE (leftWindow.ok());
    REQUIRE (leftWindow.analysis.notes.size() == 1);
    REQUIRE (leftWindow.edits.size() == 1);
    CHECK (leftWindow.edits[0].noteId == 1);
    CHECK (leftWindow.analysis.notes[0].id == 1);
    CHECK (leftWindow.analysis.notes[0].endSeconds == Approx (0.35));
    const auto rightWindow = vocal_project::resolveClipWindowState (
        right, fingerprint, analysis, model.clipOffsetSeconds (right),
        model.clipLengthSeconds (right));
    REQUIRE (rightWindow.ok());
    REQUIRE (rightWindow.analysis.notes.size() == 3);
    REQUIRE (rightWindow.edits.size() == 3);
    CHECK (rightWindow.analysis.notes[0].id == 1);
    CHECK (rightWindow.analysis.notes[1].id == splitId);
    CHECK (rightWindow.bypassed);

    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, true, nullptr));
    const auto leftActive = vocal_project::resolveClipWindowRenderState (
        clip, fingerprint, analysis, model.clipOffsetSeconds (clip),
        model.clipLengthSeconds (clip));
    REQUIRE (leftActive.ok());
    const auto leftActiveEdit = std::find_if (leftActive.edits.begin(),
        leftActive.edits.end(), [] (const auto& edit) { return edit.noteId == 1; });
    REQUIRE (leftActiveEdit != leftActive.edits.end());
    CHECK (leftActiveEdit->timingOffsetSeconds == Approx (-0.025));
    CHECK (leftActiveEdit->timingScale == Approx (1.10f));
    constexpr double edgeSampleRate = 48000.0;
    juce::AudioBuffer<float> leftInput (1, (int) std::lround (
        model.clipLengthSeconds (clip) * edgeSampleRate));
    for (int sample = 0; sample < leftInput.getNumSamples(); ++sample)
        leftInput.setSample (0, sample, 0.12f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0
                * sample / edgeSampleRate));
    const auto leftRendered = vocal_project::renderClipWindowNoteEdits (
        leftInput, edgeSampleRate, clip, fingerprint, analysis,
        model.clipOffsetSeconds (clip));
    REQUIRE (leftRendered.rendered);
    CHECK (leftRendered.plan.canRender());
    CHECK (leftRendered.audio.getNumSamples() == leftInput.getNumSamples());

    const auto tight = vocal_project::resolveClipWindowRenderState (
        clip, fingerprint, analysis, 0.20, 0.30);
    REQUIRE (tight.ok());
    REQUIRE (tight.analysis.notes.size() == 2);
    REQUIRE (tight.edits.size() == 2);
    for (const auto& tightEdit : tight.edits)
    {
        CHECK (tightEdit.timingOffsetSeconds == Approx (0.0));
        CHECK (tightEdit.timingScale == Approx (1.0f));
        CHECK (tightEdit.useTarget);
    }
    juce::AudioBuffer<float> tightInput (1, (int) std::lround (0.30 * edgeSampleRate));
    for (int sample = 0; sample < tightInput.getNumSamples(); ++sample)
        tightInput.setSample (0, sample, 0.12f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0
                * sample / edgeSampleRate));
    const auto tightRendered = vocal_project::renderClipWindowNoteEdits (
        tightInput, edgeSampleRate, clip, fingerprint, analysis, 0.20);
    REQUIRE (tightRendered.rendered);
    CHECK (tightRendered.plan.canRender());
    CHECK (tightRendered.audio.getNumSamples() == tightInput.getNumSamples());

    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    const auto savedBypassedClip = clip.toXmlString();
    for (const auto& windowRange : { std::pair { 0.0, model.clipLengthSeconds (clip) },
                                    std::pair { 0.20, 0.30 } })
    {
        const auto& active = windowRange.first == 0.0 ? leftActive : tight;
        const auto editor = vocal_project::resolveClipWindowEditorState (
            clip, fingerprint, analysis, windowRange.first, windowRange.second);
        REQUIRE (editor.ok());
        CHECK (editor.bypassed);
        REQUIRE (editor.edits.size() == active.edits.size());
        for (size_t i = 0; i < editor.edits.size(); ++i)
        {
            CHECK (editor.edits[i].noteId == active.edits[i].noteId);
            CHECK (editor.edits[i].targetMidi == active.edits[i].targetMidi);
            CHECK (editor.edits[i].timingOffsetSeconds == active.edits[i].timingOffsetSeconds);
            CHECK (editor.edits[i].timingScale == active.edits[i].timingScale);
        }
        const auto playback = vocal_project::resolveClipWindowRenderState (
            clip, fingerprint, analysis, windowRange.first, windowRange.second);
        REQUIRE (playback.ok());
        CHECK (playback.bypassed);
        CHECK (playback.edits.empty());
    }
    CHECK (clip.toXmlString() == savedBypassedClip);
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, true, nullptr));

    REQUIRE (vocal_project::moveClipNotePitch (
        right, fingerprint, analysis, splitId, 67.0f,
        vocal_project::PitchSnapMode::none, 0, 0, nullptr).applied);
    const auto leftEdits = vocal_project::clipEdits (clip, fingerprint);
    const auto rightEdits = vocal_project::clipEdits (right, fingerprint);
    REQUIRE (leftEdits.edits.size() == 3);
    REQUIRE (rightEdits.edits.size() == 3);
    CHECK (leftEdits.edits[2].targetMidi == Approx (62.0f));
    CHECK (rightEdits.edits[2].targetMidi == Approx (67.0f));

    const double sampleRate = 48000.0;
    const int windowSamples = (int) std::lround (
        model.clipLengthSeconds (right) * sampleRate);
    juce::AudioBuffer<float> input (1, windowSamples);
    for (int sample = 0; sample < windowSamples; ++sample)
        input.setSample (0, sample, 0.12f * (float) std::sin (
            2.0 * juce::MathConstants<double>::pi * 220.0 * sample / sampleRate));
    const auto bypassed = vocal_project::renderClipWindowNoteEdits (
        input, sampleRate, right, fingerprint, analysis,
        model.clipOffsetSeconds (right));
    REQUIRE (bypassed.rendered);
    REQUIRE (bypassed.audio.getNumSamples() == windowSamples);
    CHECK (std::equal (bypassed.audio.getReadPointer (0),
                       bypassed.audio.getReadPointer (0) + windowSamples,
                       input.getReadPointer (0)));

    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        right, fingerprint, true, nullptr));
    const auto activeWindow = vocal_project::resolveClipWindowRenderState (
        right, fingerprint, analysis, model.clipOffsetSeconds (right),
        model.clipLengthSeconds (right));
    REQUIRE (activeWindow.ok());
    const auto activeFirst = std::find_if (activeWindow.edits.begin(),
        activeWindow.edits.end(), [] (const auto& edit) { return edit.noteId == 1; });
    const auto activeSplit = std::find_if (activeWindow.edits.begin(),
        activeWindow.edits.end(), [splitId] (const auto& edit)
        {
            return edit.noteId == splitId;
        });
    REQUIRE (activeFirst != activeWindow.edits.end());
    REQUIRE (activeSplit != activeWindow.edits.end());
    CHECK (activeFirst->timingOffsetSeconds == Approx (0.0));
    CHECK (activeSplit->timingOffsetSeconds == Approx (0.005));
    const auto rendered = vocal_project::renderClipWindowNoteEdits (
        input, sampleRate, right, fingerprint, analysis,
        model.clipOffsetSeconds (right));
    const auto repeated = vocal_project::renderClipWindowNoteEdits (
        input, sampleRate, right, fingerprint, analysis,
        model.clipOffsetSeconds (right));
    REQUIRE (rendered.rendered);
    REQUIRE (rendered.plan.canRender());
    REQUIRE (rendered.audio.getNumSamples() == windowSamples);
    REQUIRE (repeated.rendered);
    float editDifference = 0.0f, repeatDifference = 0.0f;
    for (int sample = 0; sample < windowSamples; ++sample)
    {
        editDifference = std::max (editDifference, std::abs (
            rendered.audio.getSample (0, sample) - input.getSample (0, sample)));
        repeatDifference = std::max (repeatDifference, std::abs (
            rendered.audio.getSample (0, sample) - repeated.audio.getSample (0, sample)));
    }
    CHECK (editDifference > 1.0e-4f);
    CHECK (repeatDifference < 1.0e-7f);
    const auto staleRender = vocal_project::renderClipWindowNoteEdits (
        input, sampleRate, right, "changed-audio", analysis,
        model.clipOffsetSeconds (right));
    CHECK_FALSE (staleRender.rendered);
    CHECK (staleRender.plan.invalidAnalysis);
    CHECK (std::equal (staleRender.audio.getReadPointer (0),
                       staleRender.audio.getReadPointer (0) + windowSamples,
                       input.getReadPointer (0)));
    const auto invalidRate = vocal_project::renderClipWindowNoteEdits (
        input, 0.0, right, fingerprint, analysis, model.clipOffsetSeconds (right));
    CHECK_FALSE (invalidRate.rendered);
    CHECK (invalidRate.plan.invalidAnalysis);
    CHECK (std::equal (invalidRate.audio.getReadPointer (0),
                       invalidRate.audio.getReadPointer (0) + windowSamples,
                       input.getReadPointer (0)));

    model.undo.clearUndoHistory();
    model.undo.beginNewTransaction ("Trim edited vocal window");
    model.trimClip (right, 0.50, 0.70, 0.50);
    const auto trimmed = vocal_project::resolveClipWindowState (
        right, fingerprint, analysis, model.clipOffsetSeconds (right),
        model.clipLengthSeconds (right));
    REQUIRE (trimmed.ok());
    REQUIRE (trimmed.analysis.notes.size() == 2);
    REQUIRE (trimmed.edits.size() == 2);
    CHECK (trimmed.edits[0].noteId == 2);
    CHECK (trimmed.edits[1].noteId == splitId);
    CHECK (trimmed.analysis.notes[0].id == splitId);
    CHECK (trimmed.analysis.notes[0].startSeconds == Approx (0.0));
    CHECK (trimmed.analysis.notes[1].id == 2);
    CHECK (trimmed.analysis.notes[1].startSeconds == Approx (0.30));
    REQUIRE (model.undo.undo());
    CHECK (model.clipOffsetSeconds (right) == Approx (0.35));
    CHECK (model.clipLengthSeconds (right) == Approx (1.15));
    REQUIRE (vocal_project::structuredNotes (
        right, fingerprint, analysis).notes.size() == 3);
}

TEST_CASE ("Vocal multi-note transpose is atomic, snapped and one undo gesture",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-batch-pitch.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Batch pitch");
    const juce::String fingerprint = "vocal-batch-pitch-fingerprint";
    dsp::vocal::Analysis analysis;
    for (const auto [id, start, centre] : {
        std::tuple<int, double, float> { 1, 0.10, 60.0f },
        std::tuple<int, double, float> { 2, 0.50, 61.0f },
        std::tuple<int, double, float> { 3, 0.90, 64.0f } })
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = start + 0.30;
        note.centerMidi = centre;
        note.curve = { { start, centre, 0.9f }, { start + 0.30, centre, 0.9f } };
        analysis.notes.push_back (note);
    }

    vocal_project::NoteEdit firstEdit;
    firstEdit.noteId = 1;
    firstEdit.useTarget = true;
    firstEdit.targetMidi = 62.0f;
    firstEdit.formantSemitones = -1.25f;
    firstEdit.gainDb = 1.5f;
    firstEdit.timingOffsetSeconds = 0.03;
    firstEdit.timingScale = 1.1f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, firstEdit, nullptr));
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    model.undo.clearUndoHistory();

    const auto beforeInvalid = clip.createXml()->toString();
    const auto invalid = vocal_project::transposeClipNotes (
        clip, fingerprint, analysis, { 1, 999 }, 1.0f,
        vocal_project::PitchSnapMode::chromatic, 0, 0, nullptr);
    CHECK_FALSE (invalid.applied);
    CHECK (invalid.changedNotes == 0);
    CHECK (clip.createXml()->toString() == beforeInvalid);
    CHECK_FALSE (vocal_project::transposeClipNotes (
        clip, fingerprint, analysis, { 1 },
        std::numeric_limits<float>::quiet_NaN(),
        vocal_project::PitchSnapMode::none, 0, 0, nullptr).applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    model.undo.beginNewTransaction ("Transpose vocal notes");
    const auto transposed = vocal_project::transposeClipNotes (
        clip, fingerprint, analysis, { 3, 1, 2, 2 }, 1.4f,
        vocal_project::PitchSnapMode::projectScale, 0, 1, &model.undo);
    REQUIRE (transposed.applied);
    CHECK (transposed.requestedNotes == 3);
    CHECK (transposed.changedNotes == 3);
    auto state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 3);
    CHECK_FALSE (state.enabled);
    CHECK (state.edits[0].noteId == 1);
    CHECK (state.edits[0].targetMidi == Approx (64.0f));
    CHECK (state.edits[1].noteId == 2);
    CHECK (state.edits[1].targetMidi == Approx (62.0f));
    CHECK (state.edits[2].noteId == 3);
    CHECK (state.edits[2].targetMidi == Approx (65.0f));
    CHECK (state.edits[0].formantSemitones == Approx (-1.25f));
    CHECK (state.edits[0].gainDb == Approx (1.5f));
    CHECK (state.edits[0].timingOffsetSeconds == Approx (0.03));
    CHECK (state.edits[0].timingScale == Approx (1.1f));

    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 1);
    CHECK_FALSE (state.enabled);
    CHECK (state.edits[0].noteId == 1);
    CHECK (state.edits[0].targetMidi == Approx (62.0f));
    CHECK (state.edits[0].formantSemitones == Approx (-1.25f));
    REQUIRE (model.undo.redo());
    REQUIRE (vocal_project::clipEdits (clip, fingerprint).edits.size() == 3);

    const auto beforeNoOp = clip.createXml()->toString();
    const auto unchanged = vocal_project::transposeClipNotes (
        clip, fingerprint, analysis, { 1, 2, 3 }, 0.0f,
        vocal_project::PitchSnapMode::projectScale, 0, 1, &model.undo);
    REQUIRE (unchanged.applied);
    CHECK (unchanged.requestedNotes == 3);
    CHECK (unchanged.changedNotes == 0);
    CHECK (clip.createXml()->toString() == beforeNoOp);

    const auto empty = vocal_project::transposeClipNotes (
        clip, fingerprint, analysis, {}, 2.0f,
        vocal_project::PitchSnapMode::none, 0, 0, nullptr);
    REQUIRE (empty.applied);
    CHECK (empty.requestedNotes == 0);
    CHECK (empty.changedNotes == 0);

    auto neutralClip = model.addClip (track, sourceId, 2.0, 1.5, "Neutral batch pitch");
    const auto neutral = vocal_project::transposeClipNotes (
        neutralClip, fingerprint, analysis, { 1, 2, 3 }, 0.0f,
        vocal_project::PitchSnapMode::none, 0, 0, nullptr);
    REQUIRE (neutral.applied);
    CHECK (neutral.changedNotes == 0);
    CHECK_FALSE (neutralClip.getChildWithName (ids::VocalPitchEdits).isValid());
}

TEST_CASE ("Vocal multi-note controls are atomic partial phrase edits",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-batch-controls.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.5, "Batch controls");
    const juce::String fingerprint = "vocal-batch-controls-fingerprint";
    dsp::vocal::Analysis analysis;
    for (int index = 0; index < 3; ++index)
    {
        dsp::vocal::Note note;
        note.id = index + 1;
        note.startSeconds = 0.1 + index * 0.4;
        note.endSeconds = note.startSeconds + 0.3;
        note.centerMidi = 60.0f + (float) index * 2.0f;
        note.curve = { { note.startSeconds, note.centerMidi, 0.9f },
                       { note.endSeconds, note.centerMidi, 0.9f } };
        analysis.notes.push_back (note);
    }

    vocal_project::NoteEdit firstEdit;
    firstEdit.noteId = 1;
    firstEdit.useTarget = true;
    firstEdit.targetMidi = 65.0f;
    firstEdit.formantSemitones = -1.0f;
    firstEdit.timingOffsetSeconds = 0.03;
    firstEdit.timingScale = 1.1f;
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, firstEdit, nullptr));
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    model.undo.clearUndoHistory();

    vocal_project::NoteControlPatch patch;
    patch.pitchCenter = 0.5f;
    patch.drift = 1.2f;
    patch.modulation = 0.4f;
    patch.formantSemitones = 3.0f;
    patch.gainDb = -2.0f;
    patch.transition = 0.9f;

    const auto beforeInvalid = clip.createXml()->toString();
    const auto invalidId = vocal_project::updateClipNotesControls (
        clip, fingerprint, analysis, { 1, 999 }, patch, nullptr);
    CHECK_FALSE (invalidId.applied);
    CHECK (invalidId.changedNotes == 0);
    CHECK (clip.createXml()->toString() == beforeInvalid);
    auto invalidPatch = patch;
    invalidPatch.drift = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE (vocal_project::updateClipNotesControls (
        clip, fingerprint, analysis, { 1, 2 }, invalidPatch, nullptr).applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    model.undo.beginNewTransaction ("Adjust vocal phrase controls");
    const auto changed = vocal_project::updateClipNotesControls (
        clip, fingerprint, analysis, { 3, 1, 2, 2 }, patch, &model.undo);
    REQUIRE (changed.applied);
    CHECK (changed.requestedNotes == 3);
    CHECK (changed.changedNotes == 3);
    auto state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 3);
    CHECK_FALSE (state.enabled);
    for (const auto& edit : state.edits)
    {
        CHECK (edit.pitchCenter == Approx (0.5f));
        CHECK (edit.drift == Approx (1.2f));
        CHECK (edit.modulation == Approx (0.4f));
        CHECK (edit.formantSemitones == Approx (3.0f));
        CHECK (edit.gainDb == Approx (-2.0f));
        CHECK (edit.transition == Approx (0.9f));
    }
    CHECK (state.edits[0].useTarget);
    CHECK (state.edits[0].targetMidi == Approx (65.0f));
    CHECK (state.edits[0].timingOffsetSeconds == Approx (0.03));
    CHECK (state.edits[0].timingScale == Approx (1.1f));
    CHECK_FALSE (state.edits[1].useTarget);
    CHECK (state.edits[1].timingOffsetSeconds == Approx (0.0));

    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 1);
    CHECK_FALSE (state.enabled);
    CHECK (state.edits[0].targetMidi == Approx (65.0f));
    CHECK (state.edits[0].formantSemitones == Approx (-1.0f));
    CHECK (state.edits[0].timingOffsetSeconds == Approx (0.03));
    REQUIRE (model.undo.redo());
    REQUIRE (vocal_project::clipEdits (clip, fingerprint).edits.size() == 3);

    const auto beforeNoOp = clip.createXml()->toString();
    const auto unchanged = vocal_project::updateClipNotesControls (
        clip, fingerprint, analysis, { 1, 2, 3 }, patch, &model.undo);
    REQUIRE (unchanged.applied);
    CHECK (unchanged.changedNotes == 0);
    CHECK (clip.createXml()->toString() == beforeNoOp);
    const auto emptyPatch = vocal_project::updateClipNotesControls (
        clip, fingerprint, analysis, { 1, 2, 3 }, {}, nullptr);
    REQUIRE (emptyPatch.applied);
    CHECK (emptyPatch.changedNotes == 0);
    CHECK (clip.createXml()->toString() == beforeNoOp);

    auto neutralClip = model.addClip (track, sourceId, 2.0, 1.5, "Neutral batch controls");
    vocal_project::NoteControlPatch defaults;
    defaults.pitchCenter = 1.0f;
    defaults.drift = 1.0f;
    defaults.modulation = 1.0f;
    defaults.formantSemitones = 0.0f;
    defaults.gainDb = 0.0f;
    defaults.transition = 0.5f;
    const auto neutral = vocal_project::updateClipNotesControls (
        neutralClip, fingerprint, analysis, { 1, 2, 3 }, defaults, nullptr);
    REQUIRE (neutral.applied);
    CHECK (neutral.changedNotes == 0);
    CHECK_FALSE (neutralClip.getChildWithName (ids::VocalPitchEdits).isValid());
}

TEST_CASE ("Vocal multi-note timing preserves phrase rhythm and preflights collisions",
           "[model][vocal-pitch]")
{
    ProjectModel model;
    const auto track = model.addAudioTrack ("Vocals");
    const auto sourceId = model.addAudioSource (
        juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getChildFile ("vocal-batch-timing.wav"));
    auto clip = model.addClip (track, sourceId, 0.0, 1.4, "Batch timing");
    const juce::String fingerprint = "vocal-batch-timing-fingerprint";
    dsp::vocal::Analysis analysis;
    for (const auto [id, start] : {
        std::pair<int, double> { 1, 0.20 },
        std::pair<int, double> { 2, 0.50 },
        std::pair<int, double> { 3, 0.90 } })
    {
        dsp::vocal::Note note;
        note.id = id;
        note.startSeconds = start;
        note.endSeconds = start + 0.20;
        note.centerMidi = 59.0f + (float) id;
        note.curve = { { note.startSeconds, note.centerMidi, 0.9f },
                       { note.endSeconds, note.centerMidi, 0.9f } };
        analysis.notes.push_back (note);
    }
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;

    vocal_project::NoteEdit firstEdit;
    firstEdit.noteId = 1;
    firstEdit.useTarget = true;
    firstEdit.targetMidi = 62.0f;
    firstEdit.formantSemitones = -1.0f;
    vocal_project::NoteEdit thirdEdit;
    thirdEdit.noteId = 3;
    thirdEdit.timingScale = 1.05f; // unselected pinned neighbour
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, firstEdit, nullptr));
    REQUIRE (vocal_project::setClipNoteEdit (
        clip, fingerprint, thirdEdit, nullptr));
    REQUIRE (vocal_project::setClipVocalEditsEnabled (
        clip, fingerprint, false, nullptr));
    model.undo.clearUndoHistory();

    const auto beforeInvalid = clip.createXml()->toString();
    const auto invalid = vocal_project::moveClipNotesTiming (
        clip, fingerprint, analysis, { 1, 999 }, 0.05, 1.4, 0.05, nullptr);
    CHECK_FALSE (invalid.applied);
    CHECK (invalid.changedNotes == 0);
    CHECK (clip.createXml()->toString() == beforeInvalid);
    CHECK_FALSE (vocal_project::moveClipNotesTiming (
        clip, fingerprint, analysis, { 1, 2 }, 0.05, 1.4, -0.05, nullptr).applied);
    CHECK (clip.createXml()->toString() == beforeInvalid);

    model.undo.beginNewTransaction ("Move vocal phrase in time");
    const auto moved = vocal_project::moveClipNotesTiming (
        clip, fingerprint, analysis, { 2, 1, 2 }, 0.063, 1.4, 0.05, &model.undo);
    REQUIRE (moved.applied);
    CHECK_FALSE (moved.renderPlanRejected);
    CHECK (moved.requestedNotes == 2);
    CHECK (moved.changedNotes == 2);
    CHECK (moved.effectiveDeltaSeconds == Approx (0.05));
    auto state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 3);
    CHECK_FALSE (state.enabled);
    CHECK (state.edits[0].noteId == 1);
    CHECK (state.edits[0].timingOffsetSeconds == Approx (0.05));
    CHECK (state.edits[1].noteId == 2);
    CHECK (state.edits[1].timingOffsetSeconds == Approx (0.05));
    CHECK (state.edits[2].noteId == 3);
    CHECK (state.edits[2].timingOffsetSeconds == Approx (0.0));
    CHECK (state.edits[2].timingScale == Approx (1.05f));
    CHECK (state.edits[0].targetMidi == Approx (62.0f));
    CHECK (state.edits[0].formantSemitones == Approx (-1.0f));
    const double movedSpacing = (analysis.notes[1].startSeconds
        + state.edits[1].timingOffsetSeconds)
        - (analysis.notes[0].startSeconds + state.edits[0].timingOffsetSeconds);
    CHECK (movedSpacing == Approx (0.30));

    const auto beforeCollision = clip.createXml()->toString();
    const auto collision = vocal_project::moveClipNotesTiming (
        clip, fingerprint, analysis, { 1, 2 }, 0.30, 1.4, 0.0, nullptr);
    CHECK_FALSE (collision.applied);
    CHECK (collision.renderPlanRejected);
    CHECK (clip.createXml()->toString() == beforeCollision);

    REQUIRE (model.undo.undo());
    state = vocal_project::clipEdits (clip, fingerprint);
    REQUIRE (state.edits.size() == 2);
    CHECK_FALSE (state.enabled);
    CHECK (state.edits[0].noteId == 1);
    CHECK (state.edits[0].timingOffsetSeconds == Approx (0.0));
    CHECK (state.edits[1].noteId == 3);
    CHECK (state.edits[1].timingScale == Approx (1.05f));
    REQUIRE (model.undo.redo());
    REQUIRE (vocal_project::clipEdits (clip, fingerprint).edits.size() == 3);

    const auto beforeNoOp = clip.createXml()->toString();
    const auto unchanged = vocal_project::moveClipNotesTiming (
        clip, fingerprint, analysis, { 1, 2 }, 0.0, 1.4, 0.0, &model.undo);
    REQUIRE (unchanged.applied);
    CHECK (unchanged.changedNotes == 0);
    CHECK (unchanged.effectiveDeltaSeconds == Approx (0.0));
    CHECK (clip.createXml()->toString() == beforeNoOp);

    const auto empty = vocal_project::moveClipNotesTiming (
        clip, fingerprint, analysis, {}, 0.1, 1.4, 0.05, nullptr);
    REQUIRE (empty.applied);
    CHECK (empty.requestedNotes == 0);
    CHECK (empty.changedNotes == 0);

    auto neutralClip = model.addClip (track, sourceId, 2.0, 1.4, "Neutral batch timing");
    const auto neutral = vocal_project::moveClipNotesTiming (
        neutralClip, fingerprint, analysis, { 1, 2 }, 0.0, 1.4, 0.0, nullptr);
    REQUIRE (neutral.applied);
    CHECK (neutral.changedNotes == 0);
    CHECK_FALSE (neutralClip.getChildWithName (ids::VocalPitchEdits).isValid());
}

TEST_CASE ("Vocal persisted edit sets reject malformed and unresolved state",
           "[model][vocal-pitch]")
{
    using namespace vocal_project;

    const juce::String fingerprint = "strict-vocal-edit-set";
    dsp::vocal::Analysis analysis;
    analysis.sampleRate = 48000.0;
    analysis.suitability.level = dsp::vocal::SuitabilityLevel::suitable;
    dsp::vocal::Note note;
    note.id = 1;
    note.startSeconds = 0.10;
    note.endSeconds = 0.70;
    note.centerMidi = 60.0f;
    note.confidence = 0.95f;
    note.curve = { { 0.10, 60.0f, 0.95f }, { 0.40, 60.1f, 0.95f },
                   { 0.70, 60.0f, 0.95f } };
    analysis.notes.push_back (note);

    juce::ValueTree validClip (ids::Clip);
    NoteEdit validEdit;
    validEdit.noteId = 1;
    validEdit.useTarget = true;
    validEdit.targetMidi = 62.0f;
    REQUIRE (setClipNoteEdit (validClip, fingerprint, validEdit, nullptr));
    REQUIRE (clipEdits (validClip, fingerprint).ok());
    REQUIRE (resolveClipRenderState (validClip, fingerprint, analysis).ok());

    SECTION ("duplicate stable IDs fail closed before rendering or mutation")
    {
        auto clip = validClip.createCopy();
        auto parent = clip.getChildWithName (ids::VocalPitchEdits);
        parent.appendChild (editTree (validEdit), nullptr);
        const auto before = clip.createXml()->toString();
        const auto loaded = clipEdits (clip, fingerprint);
        CHECK_FALSE (loaded.ok());
        CHECK (loaded.error.isNotEmpty());
        CHECK (loaded.edits.empty());
        CHECK (renderEdits (loaded).empty());

        const auto resolved = resolveClipRenderState (clip, fingerprint, analysis);
        CHECK_FALSE (resolved.ok());
        CHECK (resolved.error.isNotEmpty());

        juce::AudioBuffer<float> input (1, 64);
        input.clear();
        input.setSample (0, 12, 0.25f);
        const auto rendered = renderClipNoteEdits (
            input, 48000.0, clip, fingerprint, analysis);
        CHECK (rendered.plan.invalidAnalysis);
        CHECK (rendered.audio.getSample (0, 12) == Approx (0.25f));

        const auto pitch = moveClipNotePitch (
            clip, fingerprint, analysis, 1, 64.0f,
            PitchSnapMode::chromatic, 0, 0, nullptr);
        CHECK_FALSE (pitch.applied);
        NoteControlPatch patch;
        patch.gainDb = 3.0f;
        CHECK_FALSE (updateClipNoteControls (
            clip, fingerprint, analysis, 1, patch, nullptr).applied);
        CHECK_FALSE (moveClipNoteTiming (
            clip, fingerprint, analysis, 1, 0.20, 1.0, 0.0, nullptr).applied);
        CHECK (splitClipNote (clip, fingerprint, analysis, 1, 0.40, nullptr) == 0);
        CHECK (clip.createXml()->toString() == before);
    }

    SECTION ("unexpected children and invalid IDs are rejected")
    {
        auto unexpected = validClip.createCopy();
        unexpected.getChildWithName (ids::VocalPitchEdits).appendChild (
            juce::ValueTree ("Unexpected"), nullptr);
        CHECK_FALSE (clipEdits (unexpected, fingerprint).ok());

        auto invalidId = validClip.createCopy();
        invalidId.getChildWithName (ids::VocalPitchEdits).getChild (0).setProperty (
            ids::noteId, 0, nullptr);
        CHECK_FALSE (clipEdits (invalidId, fingerprint).ok());

        auto duplicateSet = validClip.createCopy();
        juce::ValueTree secondSet (ids::VocalPitchEdits);
        secondSet.setProperty (ids::analysisFingerprint, fingerprint, nullptr);
        duplicateSet.appendChild (secondSet, nullptr);
        CHECK_FALSE (clipEdits (duplicateSet, fingerprint).ok());
    }

    SECTION ("non-finite values and unresolved note targets are rejected")
    {
        auto nonFinite = validClip.createCopy();
        nonFinite.getChildWithName (ids::VocalPitchEdits).getChild (0).setProperty (
            ids::noteGainDb, std::numeric_limits<double>::quiet_NaN(), nullptr);
        const auto malformed = clipEdits (nonFinite, fingerprint);
        CHECK_FALSE (malformed.ok());
        CHECK (malformed.edits.empty());

        auto unresolved = validClip.createCopy();
        unresolved.getChildWithName (ids::VocalPitchEdits).getChild (0).setProperty (
            ids::noteId, 99, nullptr);
        REQUIRE (clipEdits (unresolved, fingerprint).ok());
        const auto resolved = resolveClipRenderState (unresolved, fingerprint, analysis);
        CHECK_FALSE (resolved.ok());
        CHECK (resolved.error.isNotEmpty());
        const auto before = unresolved.createXml()->toString();
        CHECK_FALSE (moveClipNotePitch (
            unresolved, fingerprint, analysis, 1, 64.0f,
            PitchSnapMode::none, 0, 0, nullptr).applied);
        CHECK (unresolved.createXml()->toString() == before);

        unresolved.getChildWithName (ids::VocalPitchEdits).setProperty (
            ids::enabled, false, nullptr);
        CHECK_FALSE (resolveClipRenderState (
            unresolved, fingerprint, analysis).ok());
    }
}

TEST_CASE ("Decoded-audio fingerprints are content and format sensitive",
           "[model][vocal-pitch]")
{
    juce::AudioBuffer<float> first (1, 8), second (1, 8);
    first.clear();
    second.clear();
    first.setSample (0, 3, 0.25f);
    second.setSample (0, 3, 0.25f);
    const auto original = vocal_project::fingerprintDecodedAudio (first, 48000.0);
    CHECK (original.length() == 16);
    CHECK (vocal_project::fingerprintDecodedAudio (second, 48000.0) == original);
    second.setSample (0, 4, 1.0e-5f);
    CHECK (vocal_project::fingerprintDecodedAudio (second, 48000.0) != original);
    CHECK (vocal_project::fingerprintDecodedAudio (first, 44100.0) != original);
    second.setSample (
        0, 4, std::numeric_limits<float>::infinity());
    CHECK (vocal_project::fingerprintDecodedAudio (
        second, 48000.0).isEmpty());
    second.setSample (
        0, 4, dsp::vocal::maximumAnalysisSampleMagnitude + 1.0f);
    CHECK (vocal_project::fingerprintDecodedAudio (
        second, 48000.0).isEmpty());
    juce::AudioBuffer<float> excessiveChannels (
        vocal_project::maximumDecodedChannels + 1, 1);
    excessiveChannels.clear();
    CHECK (vocal_project::fingerprintDecodedAudio (
        excessiveChannels, 48000.0).isEmpty());
    juce::AudioBuffer<float> emptyAudio;
    CHECK (vocal_project::fingerprintDecodedAudio (
        emptyAudio, 48000.0).isEmpty());
    CHECK (vocal_project::fingerprintDecodedAudio (
        first, 0.0).isEmpty());

    juce::ValueTree malformed (ids::VocalAnalysis);
    malformed.setProperty (ids::analysisVersion, vocal_project::cacheProtocol, nullptr);
    malformed.setProperty (ids::analysisFingerprint, original, nullptr);
    malformed.setProperty (ids::analysisSampleRate, 48000.0, nullptr);
    juce::ValueTree note (ids::VocalNoteAnalysis);
    note.setProperty (ids::start, 0.0, nullptr);
    note.setProperty (ids::length, 1.0, nullptr);
    note.setProperty (ids::pitchCurve, "not-base64", nullptr);
    malformed.appendChild (note, nullptr);
    const auto rejected = vocal_project::decodeAnalysis (malformed, original);
    CHECK_FALSE (rejected.ok());
    CHECK (rejected.error.isNotEmpty());

    dsp::vocal::Analysis strictAnalysis;
    strictAnalysis.sampleRate = 48000.0;
    dsp::vocal::Note strictNote;
    strictNote.id = 1;
    strictNote.startSeconds = 0.0;
    strictNote.endSeconds = 0.001;
    strictNote.centerMidi = 60.0f;
    strictNote.confidence = 0.9f;
    strictNote.curve = { { 0.0, 60.0f, 0.9f } };
    strictAnalysis.notes.push_back (strictNote);
    const auto strictTree = vocal_project::encodeAnalysis (
        strictAnalysis, original);
    REQUIRE (strictTree.isValid());
    REQUIRE (vocal_project::decodeAnalysis (
        strictTree, original).ok());

    auto invalidForEncoding = strictAnalysis;
    invalidForEncoding.sampleRate =
        std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE (vocal_project::encodeAnalysis (
        invalidForEncoding, original).isValid());
    invalidForEncoding = strictAnalysis;
    invalidForEncoding.notes.push_back (strictNote);
    CHECK_FALSE (vocal_project::encodeAnalysis (
        invalidForEncoding, original).isValid());
    invalidForEncoding = strictAnalysis;
    invalidForEncoding.notes.front().curve.push_back (
        { 0.5, 60.0f, 0.9f });
    CHECK_FALSE (vocal_project::encodeAnalysis (
        invalidForEncoding, original).isValid());
    invalidForEncoding = strictAnalysis;
    invalidForEncoding.notes.front().curve.clear();
    CHECK_FALSE (vocal_project::encodeAnalysis (
        invalidForEncoding, original).isValid());
    invalidForEncoding = strictAnalysis;
    auto overlappingNote = strictNote;
    overlappingNote.id = 2;
    overlappingNote.startSeconds = 0.0005;
    overlappingNote.endSeconds = 0.002;
    overlappingNote.curve = { { 0.001, 60.0f, 0.9f } };
    invalidForEncoding.notes.push_back (overlappingNote);
    CHECK_FALSE (vocal_project::encodeAnalysis (
        invalidForEncoding, original).isValid());

    auto invalidMetadata = strictTree.createCopy();
    invalidMetadata.setProperty (
        ids::analysisSuitabilityConfidence, 2.0f, nullptr);
    CHECK_FALSE (vocal_project::decodeAnalysis (
        invalidMetadata, original).ok());

    auto incompleteMetadata = strictTree.createCopy();
    incompleteMetadata.removeProperty (
        ids::analysisSuitabilityConfidence, nullptr);
    CHECK_FALSE (vocal_project::decodeAnalysis (
        incompleteMetadata, original).ok());

    auto emptyCurve = strictTree.createCopy();
    emptyCurve.getChild (0).setProperty (
        ids::pitchCurve,
        vocal_project::encodeCurve ({}), nullptr);
    CHECK_FALSE (vocal_project::decodeAnalysis (
        emptyCurve, original).ok());

    auto duplicateNote = strictTree.createCopy();
    duplicateNote.appendChild (
        duplicateNote.getChild (0).createCopy(), nullptr);
    CHECK_FALSE (vocal_project::decodeAnalysis (
        duplicateNote, original).ok());

    auto unexpectedChild = strictTree.createCopy();
    unexpectedChild.appendChild (juce::ValueTree ("Unexpected"), nullptr);
    CHECK_FALSE (vocal_project::decodeAnalysis (
        unexpectedChild, original).ok());
}

TEST_CASE ("Score PDF pagination respects meter changes, page bounds and paper setup",
           "[model][notation][pdf]")
{
    const music::TimeSignatureMap meters ({
        { 0.0, { 4, 4 } },
        { 16.0, { 3, 4 } }
    });
    scorepdf::Options options;
    options.paper = scorepdf::Paper::letter;
    options.landscape = true;
    options.measuresPerSystem = 3;
    const auto layout = scorepdf::paginate (82.0, meters, options);

    CHECK (layout.pageWidth == Approx (792.0));
    CHECK (layout.pageHeight == Approx (612.0));
    CHECK (layout.pageCount >= 2);
    REQUIRE_FALSE (layout.measures.empty());
    CHECK (layout.measures.front().startQuarter == Approx (0.0));
    CHECK (layout.measures.back().endQuarter >= 82.0);
    for (size_t index = 1; index < layout.measures.size(); ++index)
    {
        CHECK (layout.measures[index].startQuarter
               == Approx (layout.measures[index - 1].endQuarter));
        CHECK (layout.measures[index].number == (int) index + 1);
    }
    REQUIRE (layout.measures.size() > 5);
    CHECK (layout.measures[4].startQuarter == Approx (16.0));
    CHECK (layout.measures[4].endQuarter == Approx (19.0));
    for (const auto& system : layout.systems)
    {
        CHECK (system.page >= 0);
        CHECK (system.page < layout.pageCount);
        CHECK (system.y >= 0.0);
        CHECK (system.y + system.height <= layout.pageHeight - 40.0);
        CHECK (system.measures.size() <= 3);
    }
}

TEST_CASE ("Score PDF writer emits a bounded multipage vector document",
           "[model][notation][pdf]")
{
    std::vector<scorepdf::Note> notes;
    for (int bar = 0; bar < 28; ++bar)
    {
        scorepdf::Note note;
        note.midi = 48 + bar % 24;
        note.startQuarter = bar * 4.0;
        note.lengthQuarters = bar == 0 ? 5.5
            : (bar == 2 ? 1.5 : (bar % 2 == 0 ? 1.0 : 0.5));
        note.dynamic = bar == 0 ? "mf" : "";
        note.text = bar == 0 ? "cantabile" : "";
        note.textAbove = true;
        notes.push_back (note);
    }
    scorepdf::Options options;
    options.title = "PDF structure test";
    options.subtitle = "Vector score";
    options.measuresPerSystem = 4;
    const auto rendered = scorepdf::render (notes, music::TimeSignatureMap {},
                                             music::KeySignatureMap {}, options);
    REQUIRE (rendered.ok());
    CHECK (rendered.layout.pageCount >= 2);
    CHECK (rendered.bytes.rfind ("%PDF-1.4", 0) == 0);
    CHECK (rendered.bytes.find ("/Type /Catalog") != std::string::npos);
    CHECK (rendered.bytes.find ("/MediaBox") != std::string::npos);
    CHECK (rendered.bytes.find ("PDF structure test") != std::string::npos);
    CHECK (rendered.bytes.find ("xref\n") != std::string::npos);
    CHECK (rendered.bytes.find ("%%EOF\n") != std::string::npos);

    size_t pages = 0, cursor = 0;
    while ((cursor = rendered.bytes.find ("/Type /Page ", cursor)) != std::string::npos)
    {
        ++pages;
        cursor += 11;
    }
    CHECK (pages == (size_t) rendered.layout.pageCount);
    CHECK (rendered.bytes.size() < 2 * 1024 * 1024);

    const auto fixturePath = juce::SystemStats::getEnvironmentVariable (
        "DISHSOAP_SCORE_PDF_QA", {});
    if (fixturePath.isNotEmpty())
    {
        const juce::File fixture (fixturePath);
        REQUIRE (fixture.getParentDirectory().createDirectory());
        REQUIRE (fixture.replaceWithData (rendered.bytes.data(), rendered.bytes.size()));
    }
}

TEST_CASE ("MusicXML round-trip preserves chords, overlaps, ties, velocity and channel",
           "[model][notation][musicxml]")
{
    musicxml::Document source;
    source.title = "Score & interchange";
    source.bpm = 137.25;
    source.numerator = 4;
    source.denominator = 4;
    source.notes = {
        { 60, 0.0, 1.0, 0.5f, 1 },
        { 64, 0.0, 1.0, 0.75f, 2 },
        { 67, 0.5, 2.75, 0.9f, 3 },
        { 45, 3.5, 5.0, 1.0f, 16 }
    };

    const auto xml = musicxml::write (source);
    REQUIRE (xml.isNotEmpty());
    CHECK (xml.contains ("score-partwise"));
    CHECK (xml.contains ("<chord"));
    CHECK (xml.contains ("<backup"));
    CHECK (xml.contains ("type=\"start\""));
    CHECK (xml.contains ("<rest"));
    CHECK (xml.contains ("<midi-channel>16</midi-channel>"));
    CHECK (xml.contains ("Score &amp; interchange"));

    const auto parsed = musicxml::parse (xml);
    INFO (parsed.error);
    REQUIRE (parsed.ok());
    CHECK (parsed.document.title == source.title);
    CHECK (parsed.document.bpm == Approx (source.bpm));
    CHECK (parsed.document.numerator == 4);
    CHECK (parsed.document.denominator == 4);
    REQUIRE (parsed.document.notes.size() == source.notes.size());

    auto ordered = parsed.document.notes;
    std::sort (ordered.begin(), ordered.end(), [] (const auto& a, const auto& b)
    {
        if (! juce::approximatelyEqual (a.startQuarter, b.startQuarter))
            return a.startQuarter < b.startQuarter;
        return a.midi < b.midi;
    });
    CHECK (ordered[0].midi == 60);
    CHECK (ordered[0].startQuarter == Approx (0.0));
    CHECK (ordered[0].lengthQuarters == Approx (1.0));
    CHECK (ordered[0].velocity == Approx (0.5f).margin (0.001f));
    CHECK (ordered[0].channel == 1);
    CHECK (ordered[1].midi == 64);
    CHECK (ordered[1].channel == 2);
    CHECK (ordered[2].midi == 67);
    CHECK (ordered[2].startQuarter == Approx (0.5));
    CHECK (ordered[2].lengthQuarters == Approx (2.75));
    CHECK (ordered[2].channel == 3);
    CHECK (ordered[3].midi == 45);
    CHECK (ordered[3].startQuarter == Approx (3.5));
    CHECK (ordered[3].lengthQuarters == Approx (5.0));
    CHECK (ordered[3].channel == 16);
}

TEST_CASE ("MusicXML import rejects malformed or unsupported documents transactionally",
           "[model][notation][musicxml]")
{
    CHECK_FALSE (musicxml::parse ("<score-timewise/>").ok());
    CHECK_FALSE (musicxml::parse ("<score-partwise/>").ok());

    const juce::String invalidDivisions =
        "<score-partwise><part-list><score-part id=\"P1\"><part-name>X</part-name>"
        "</score-part></part-list><part id=\"P1\"><measure number=\"1\">"
        "<attributes><divisions>0</divisions></attributes></measure></part></score-partwise>";
    CHECK_FALSE (musicxml::parse (invalidDivisions).ok());

    const juce::String microtonal =
        "<score-partwise><part-list><score-part id=\"P1\"><part-name>X</part-name>"
        "</score-part></part-list><part id=\"P1\"><measure number=\"1\">"
        "<attributes><divisions>4</divisions></attributes><note><pitch><step>C</step>"
        "<alter>0.5</alter><octave>4</octave></pitch><duration>4</duration></note>"
        "</measure></part></score-partwise>";
    CHECK_FALSE (musicxml::parse (microtonal).ok());

    musicxml::Document empty;
    const auto restOnly = musicxml::parse (musicxml::write (empty));
    REQUIRE (restOnly.ok());
    CHECK (restOnly.document.notes.empty());
}

TEST_CASE ("MusicXML project apply validates before one undoable replacement",
           "[model][notation][musicxml]")
{
    ProjectModel model;
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    model.addNoteBeats (source, 72, 0.0, 1.0, 0.6f);
    const auto before = source.createXml()->toString();

    musicxml::Document invalid;
    invalid.notes.push_back ({ 60, 0.0, -1.0, 0.8f, 1 });
    const auto rejected = musicxml::applyToMidiSource (
        model, source, invalid, 0.0, true, "Rejected import");
    CHECK_FALSE (rejected.ok());
    CHECK (source.createXml()->toString() == before);

    musicxml::Document valid;
    valid.notes = {
        { 60, 0.0, 1.5, 0.5f, 2 },
        { 67, 1.5, 0.5, 0.9f, 16 }
    };
    const auto applied = musicxml::applyToMidiSource (
        model, source, valid, 2.0, true, "Import MusicXML");
    REQUIRE (applied.ok());
    CHECK (applied.notesAdded == 2);
    CHECK (applied.endQuarter == Approx (4.0));
    auto notes = ProjectModel::getNotes (source);
    REQUIRE (notes.getNumChildren() == 2);
    CHECK ((double) notes.getChild (0)[ids::start] == Approx (2.0));
    CHECK ((int) notes.getChild (0)[ids::channel] == 2);
    CHECK ((double) notes.getChild (1)[ids::start] == Approx (3.5));
    CHECK ((int) notes.getChild (1)[ids::channel] == 16);

    REQUIRE (model.undo.undo());
    CHECK (source.createXml()->toString() == before);
}

TEST_CASE ("Music math: grid, quantize, scales")
{
    using namespace music;

    CHECK (gridStepSeconds (120.0, 4) == Approx (0.125));   // 16ths at 120
    CHECK (quantizeTime (0.13, 0.125) == Approx (0.125));
    CHECK (quantizeTime (0.19, 0.125) == Approx (0.25));

    // C major: C yes, C# no; A minor: A yes, G# no.
    CHECK (isInScale (60, 0, 1));
    CHECK_FALSE (isInScale (61, 0, 1));
    CHECK (isInScale (69, 9, 2));
    CHECK_FALSE (isInScale (68, 9, 2));
    CHECK (isInScale (61, 0, 0));                           // scale off: all pass

    CHECK (snapToScale (61, 0, 1) == 60);                   // C# → C in C major
    CHECK (snapToScale (62, 0, 1) == 62);                   // D stays
}

TEST_CASE ("Edits are undoable and redoable")
{
    ProjectModel model;

    model.undo.beginNewTransaction();
    model.addAudioTrack ("Bass");
    REQUIRE (model.tracks().getNumChildren() == 2);

    REQUIRE (model.undo.undo());
    CHECK (model.tracks().getNumChildren() == 1);

    REQUIRE (model.undo.redo());
    CHECK (model.tracks().getNumChildren() == 2);
    CHECK (model.tracks().getChild (1)[ids::name].toString() == "Bass");

    SECTION ("master gain changes undo too")
    {
        model.undo.beginNewTransaction();
        model.setMasterGainDb (-6.0f);
        CHECK (model.getMasterGainDb() == Approx (-6.0f));

        model.undo.undo();
        CHECK (model.getMasterGainDb() == Approx (0.0f));
    }
}

TEST_CASE ("New projects start the master at unity; older files keep their level", "[model][master]")
{
    ProjectModel fresh;
    CHECK (fresh.getMasterGainDb() == Approx (0.0f));

    // A project written before the master value was always saved has no
    // masterGainDb property; it keeps the level it played at then.
    ProjectModel old;
    old.state.removeProperty (ids::masterGainDb, nullptr);
    CHECK (old.getMasterGainDb() == Approx (-12.0f));
}

TEST_CASE ("Master fader automation is persisted on the Master node")
{
    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-master-auto", ".dishsoap");
    ProjectModel model;
    model.setMasterAutoMode (ProjectModel::AutoMode::latch);
    auto base = model.getOrCreateLane (model.master(), ids::masterGainDb);
    auto trim = model.getOrCreateLane (
        model.master(), ProjectModel::trimParamRef (ids::masterGainDb.toString()));
    model.addAutomationPoint (base, 0.5, -9.0f);
    model.addAutomationPoint (trim, 0.5, 2.0f);
    REQUIRE (model.saveTo (file));

    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    CHECK (loaded.getMasterAutoMode() == ProjectModel::AutoMode::latch);
    const auto loadedBase = ProjectModel::getLane (loaded.master(), ids::masterGainDb);
    const auto loadedTrim = ProjectModel::getLane (
        loaded.master(), ProjectModel::trimParamRef (ids::masterGainDb.toString()));
    REQUIRE (loadedBase.getNumChildren() == 1);
    REQUIRE (loadedTrim.getNumChildren() == 1);
    CHECK ((float) loadedBase.getChild (0)[ids::value] == Approx (-9.0f));
    CHECK ((float) loadedTrim.getChild (0)[ids::value] == Approx (2.0f));
    file.deleteFile();
}

TEST_CASE ("Plugin slots: tag, getInstrument, one instrument per track")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Keys");

    // Default slot is audiofx; no instrument yet.
    auto fx = model.addPlugin (track, "<desc/>", "Reverb");
    CHECK (fx[ids::slot].toString() == pluginslot::audiofx);
    CHECK_FALSE (ProjectModel::getInstrument (track).isValid());

    // A MIDI-FX and an instrument land in the chain alongside the audio FX.
    model.addPlugin (track, "<desc/>", "Arp", pluginslot::midifx);
    auto inst1 = model.addPlugin (track, "<desc/>", "SubSynth", pluginslot::instrument);
    auto chain = ProjectModel::getPlugins (track);
    CHECK (chain.getNumChildren() == 3);
    CHECK (ProjectModel::getInstrument (track) == inst1);

    // A second instrument replaces the first — one instrument per track.
    auto inst2 = model.addPlugin (track, "<desc/>", "Sampler", pluginslot::instrument);
    CHECK (chain.getNumChildren() == 3);
    CHECK (ProjectModel::getInstrument (track) == inst2);
    CHECK_FALSE (inst1.getParent().isValid());   // the old instrument was detached
}

TEST_CASE ("Unavailable plugin identity and opaque state survive save and load")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getNonexistentChildFile ("dishsoap-missing-plugin", {}, false);
    REQUIRE (folder.createDirectory());
    const auto file = folder.getChildFile ("Missing.dishsoap");

    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const juce::String description = "<PLUGIN name=\"Unavailable\" format=\"VST3\"/>";
    const juce::String stateBlob = "AQIDBAUGBwg=";
    auto plugin = model.addPlugin (track, description, "Unavailable",
                                   pluginslot::audiofx, stateBlob);
    model.setPluginEnabled (plugin, false);
    REQUIRE (model.saveTo (file));

    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    const auto recovered = ProjectModel::getPlugins (loaded.tracks().getChild (0)).getChild (0);
    REQUIRE (recovered.isValid());
    CHECK (recovered[ids::desc].toString() == description);
    CHECK (recovered[ids::blob].toString() == stateBlob);
    CHECK (recovered[ids::slot].toString() == pluginslot::audiofx);
    CHECK_FALSE ((bool) recovered[ids::enabled]);

    folder.deleteRecursively();
}

TEST_CASE ("Plugin external sidechains persist and reject routing cycles",
           "[model][plugins][routing]")
{
    ProjectModel model;
    auto key    = model.addAudioTrack ("Kick");
    auto target = model.addAudioTrack ("Bass");
    auto plugin = model.addPlugin (target, "<desc/>", "Compressor");
    const auto keyId = key[ids::id].toString();

    REQUIRE (model.setPluginSidechain (plugin, keyId));
    CHECK (ProjectModel::getPluginSidechain (plugin) == keyId);
    CHECK_FALSE (model.canSetPluginSidechain (plugin, target[ids::id].toString()));

    SECTION ("a return path to the key would close a graph cycle")
    {
        model.setTrackOutput (target, keyId);   // target -> key, prospective key -> target
        CHECK_FALSE (model.canSetPluginSidechain (plugin, keyId));

        model.setPluginSidechain (plugin, {});
        CHECK (ProjectModel::getPluginSidechain (plugin).isEmpty());
        CHECK_FALSE (model.setPluginSidechain (plugin, keyId));
    }

    SECTION ("deleting the source clears every plugin reference to it")
    {
        model.removeTrack (key);
        CHECK (ProjectModel::getPluginSidechain (plugin).isEmpty());
    }

    SECTION ("the route is undoable")
    {
        model.undo.beginNewTransaction ("Clear key");
        REQUIRE (model.setPluginSidechain (plugin, {}));
        REQUIRE (ProjectModel::getPluginSidechain (plugin).isEmpty());
        REQUIRE (model.undo.undo());
        CHECK (ProjectModel::getPluginSidechain (plugin) == keyId);
    }
}

TEST_CASE ("Plugin output mixer tracks are persistent and unique",
           "[model][plugins][routing]")
{
    ProjectModel model;
    auto owner = model.addMidiTrack ("Drums");
    auto plugin = model.addPlugin (owner, "<desc/>", "Dish Soap Beats",
                                   pluginslot::instrument);

    auto out = model.addPluginOutputTrack (plugin, 3, "Out 4");
    REQUIRE (out.isValid());
    CHECK (out[ids::kind].toString() == "bus");
    CHECK (ProjectModel::getTrackPluginRef (out) == plugin[ids::id].toString());
    CHECK (ProjectModel::getTrackPluginBus (out) == 3);
    CHECK (model.getPluginOutputTrack (plugin[ids::id].toString(), 3) == out);

    SECTION ("adding the same bus returns its existing strip")
    {
        const int before = model.tracks().getNumChildren();
        CHECK (model.addPluginOutputTrack (plugin, 3, "Renamed") == out);
        CHECK (model.tracks().getNumChildren() == before);
    }

    SECTION ("the source survives a project round-trip")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-plugin-output", ".dishsoap");
        REQUIRE (model.saveTo (file));

        ProjectModel loaded;
        REQUIRE (loaded.loadFrom (file));
        auto restored = loaded.getPluginOutputTrack (plugin[ids::id].toString(), 3);
        REQUIRE (restored.isValid());
        CHECK (ProjectModel::getTrackPluginRef (restored) == plugin[ids::id].toString());
        CHECK (ProjectModel::getTrackPluginBus (restored) == 3);
        file.deleteFile();
    }

    SECTION ("replacing the instrument detaches its old output strips")
    {
        model.undo.beginNewTransaction ("Replace instrument");
        auto replacement = model.addPlugin (owner, "<other/>", "Replacement",
                                            pluginslot::instrument);
        REQUIRE (replacement.isValid());
        CHECK (ProjectModel::getTrackPluginRef (out).isEmpty());
        CHECK (ProjectModel::getTrackPluginBus (out) == -1);
    }

    SECTION ("removing the instrument leaves a reusable ordinary bus")
    {
        model.undo.beginNewTransaction ("Remove instrument");
        model.removePlugin (plugin);
        CHECK (ProjectModel::getTrackPluginRef (out).isEmpty());
        CHECK (ProjectModel::getTrackPluginBus (out) == -1);
        REQUIRE (model.undo.undo());
        CHECK (ProjectModel::getTrackPluginRef (out) == plugin[ids::id].toString());
        CHECK (ProjectModel::getTrackPluginBus (out) == 3);
    }
}

TEST_CASE ("Starter templates replace the tracks with a ready-to-play set")
{
    using namespace dishsoap;

    SECTION ("electronic: three MIDI tracks, drums in drum mode")
    {
        ProjectModel model;
        model.newFromTemplate ("electronic");

        REQUIRE (model.tracks().getNumChildren() == 3);
        auto drums = model.tracks().getChild (0);
        CHECK (drums[ids::name].toString() == "Drums");
        CHECK (drums[ids::kind].toString() == "midi");
        CHECK (ProjectModel::getEditorMode (drums) == "drum");
    }

    SECTION ("band: four audio tracks")
    {
        ProjectModel model;
        model.newFromTemplate ("band");
        REQUIRE (model.tracks().getNumChildren() == 4);
        for (int i = 0; i < 4; ++i)
            CHECK (model.tracks().getChild (i)[ids::kind].toString() == "audio");
    }

    SECTION ("podcast: two audio tracks named Host/Guest")
    {
        ProjectModel model;
        model.newFromTemplate ("podcast");
        REQUIRE (model.tracks().getNumChildren() == 2);
        CHECK (model.tracks().getChild (0)[ids::name].toString() == "Host");
        CHECK (model.tracks().getChild (1)[ids::name].toString() == "Guest");
    }

    SECTION ("applying a template starts a new undo history")
    {
        ProjectModel model;                 // fresh: one "Track 1"
        model.newFromTemplate ("band");
        CHECK (model.tracks().getNumChildren() == 4);
        CHECK_FALSE (model.undo.canUndo());
        CHECK_FALSE (model.undo.canRedo());
    }
}

TEST_CASE ("Bars/beats: time signature + musical position")
{
    using namespace dishsoap;

    SECTION ("time signature defaults to 4/4 and persists")
    {
        ProjectModel model;
        CHECK (model.getTimeSig().num == 4);
        CHECK (model.getTimeSig().den == 4);
        model.setTimeSig (3, 4);
        CHECK (model.getTimeSig().num == 3);
        model.setTimeSig (6, 8);
        CHECK (model.getTimeSig().den == 8);
        model.setTimeSig (5, 7);          // 7 is not a power of two -> clamps to 4
        CHECK (model.getTimeSig().den == 4);
    }

    SECTION ("toBarBeat at 120 BPM, 4/4: a beat is 0.5s")
    {
        const double bpm = 120.0;
        music::TimeSig ts { 4, 4 };
        CHECK (music::secondsPerBeat (bpm, ts) == Catch::Approx (0.5));
        CHECK (music::secondsPerBar  (bpm, ts) == Catch::Approx (2.0));

        auto a = music::toBarBeat (0.0, bpm, ts);
        CHECK (a.bar == 1); CHECK (a.beat == 1);

        auto b = music::toBarBeat (2.0, bpm, ts);   // one bar in
        CHECK (b.bar == 2); CHECK (b.beat == 1);

        auto c = music::toBarBeat (2.5, bpm, ts);   // bar 2, beat 2
        CHECK (c.bar == 2); CHECK (c.beat == 2);
    }
}

TEST_CASE ("Split clip: two windows on one Source, fades preserved at outer edges")
{
    using namespace dishsoap;
    ProjectModel model;
    auto track = model.tracks().getChild (0);

    // A 10s clip starting at t=2, with both fades.
    const auto srcId = model.addAudioSource (juce::File ("/tmp/x.wav"));
    auto clip = model.addClip (track, srcId, 2.0, 10.0, "X");
    model.setClipFades (clip, 1.0, 1.5, 0.0);

    auto right = model.splitClip (clip, 7.0);   // 5s into the clip
    REQUIRE (right.isValid());

    auto clips = track.getChildWithName (ids::Clips);
    CHECK (clips.getNumChildren() == 2);

    // Left keeps start/fadeIn, loses fadeOut, length = 5.
    CHECK (model.clipStartSeconds  (clip) == Catch::Approx (2.0));
    CHECK (model.clipLengthSeconds (clip) == Catch::Approx (5.0));
    CHECK (model.clipFadeInSeconds  (clip) == Catch::Approx (1.0));
    CHECK (model.clipFadeOutSeconds (clip) == Catch::Approx (0.0));

    // Right starts at the split, shares the Source, offset advances by 5.
    CHECK (model.clipStartSeconds  (right) == Catch::Approx (7.0));
    CHECK (model.clipLengthSeconds (right) == Catch::Approx (5.0));
    CHECK (model.clipOffsetSeconds (right) == Catch::Approx (5.0));
    CHECK (model.clipFadeOutSeconds (right) == Catch::Approx (1.5));
    CHECK (right[ids::contentRef].toString() == clip[ids::contentRef].toString());
    CHECK (model.sources().getNumChildren() == 1);   // no new Source — it's a clone split

    // Out-of-range split is a no-op.
    CHECK_FALSE (model.splitClip (right, 1.0).isValid());
}

TEST_CASE ("MIDI split keeps its source-beat offset across tempo changes",
           "[model][midi][tempo][persistence]")
{
    ProjectModel model;
    model.addTempoPoint (4.0, 60.0);
    auto track = model.addMidiTrack ("Tempo split");
    const auto sourceId = model.addMidiSource();
    auto clip = model.addClip (track, sourceId,
                               model.beatsToSeconds (8.0),
                               model.beatSpanToSeconds (8.0, 4.0), "Phrase");

    auto right = model.splitClip (clip, model.beatsToSeconds (10.0));
    REQUIRE (right.isValid());
    CHECK ((double) clip[ids::length] == Approx (2.0));
    CHECK ((double) right[ids::start] == Approx (10.0));
    CHECK ((double) right[ids::length] == Approx (2.0));
    CHECK ((double) right[ids::contentOffset] == Approx (2.0));

    auto looped = model.addClip (track, sourceId,
                                 model.beatsToSeconds (12.0),
                                 model.beatSpanToSeconds (12.0, 4.0), "Looped phrase");
    looped.setProperty (ids::loopLength, 2.0, nullptr);
    auto loopedRight = model.splitClip (looped, model.beatsToSeconds (15.0));
    REQUIRE (loopedRight.isValid());
    CHECK ((double) loopedRight[ids::contentOffset] == Approx (1.0));

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-midi-tempo-split", ".dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel reopened;
    REQUIRE (reopened.loadFrom (file));
    auto reopenedRight = reopened.getTrackById (track[ids::id].toString())
                            .getChildWithName (ids::Clips).getChildWithProperty (
                                ids::id, right[ids::id]);
    REQUIRE (reopenedRight.isValid());
    CHECK ((double) reopenedRight[ids::contentOffset] == Approx (2.0));
    file.deleteFile();
}

TEST_CASE ("Ripple delete pulls later clips earlier to close the gap")
{
    using namespace dishsoap;
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto src = model.addAudioSource (juce::File ("/tmp/x.wav"));

    auto a = model.addClip (track, src, 0.0, 4.0, "A");   // 0..4
    auto b = model.addClip (track, src, 4.0, 2.0, "B");   // 4..6  (deleted)
    auto c = model.addClip (track, src, 6.0, 3.0, "C");   // 6..9

    model.rippleDeleteClip (b);

    auto clips = track.getChildWithName (ids::Clips);
    CHECK (clips.getNumChildren() == 2);
    CHECK (model.clipStartSeconds (a) == Catch::Approx (0.0));   // before the gap: unchanged
    CHECK (model.clipStartSeconds (c) == Catch::Approx (4.0));   // pulled earlier by B's length (2)

    model.undo.undo();
    CHECK (track.getChildWithName (ids::Clips).getNumChildren() == 3);
    CHECK (model.clipStartSeconds (c) == Catch::Approx (6.0));   // restored
}

TEST_CASE ("Clip gain (dB) stores as a clamped linear factor")
{
    using namespace dishsoap;
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto src = model.addAudioSource (juce::File ("/tmp/x.wav"));
    auto clip = model.addClip (track, src, 0.0, 4.0, "A");

    model.setClipGainDb (clip, 0.0f);
    CHECK ((float) clip[ids::gain] == Catch::Approx (1.0f));
    CHECK (ProjectModel::getClipGainDb (clip) == Catch::Approx (0.0f));
    model.setClipGainDb (clip, -6.0f);
    CHECK ((float) clip[ids::gain] == Catch::Approx (0.50118721f).margin (1e-4));
    CHECK (ProjectModel::getClipGainDb (clip) == Catch::Approx (-6.0f).margin (1e-4));
    model.setClipGainDb (clip, 99.0f);                 // clamps to +12 dB
    CHECK ((float) clip[ids::gain] == Catch::Approx (3.9810717f));
    CHECK (ProjectModel::getClipGainDb (clip) == Catch::Approx (12.0f).margin (1e-4));

    model.undo.beginNewTransaction ("Clip gain drag");
    model.setClipGainDb (clip, -9.5f);
    CHECK (ProjectModel::getClipGainDb (clip) == Catch::Approx (-9.5f).margin (1e-4));
    REQUIRE (model.undo.undo());
    CHECK (ProjectModel::getClipGainDb (clip) == Catch::Approx (12.0f).margin (1e-4));
}

TEST_CASE ("Arrangement markers: add, rename, remove (undoable)")
{
    using namespace dishsoap;
    ProjectModel model;
    CHECK (model.markers().getNumChildren() == 0);

    auto m = model.addMarker (4.5, "Chorus");
    REQUIRE (model.markers().getNumChildren() == 1);
    CHECK (model.markerTimeSeconds (m) == Catch::Approx (4.5));
    CHECK (m[ids::name].toString() == "Chorus");

    model.renameMarker (m, "Verse");
    CHECK (m[ids::name].toString() == "Verse");

    model.addMarker (8.0, "Bridge");
    CHECK (model.markers().getNumChildren() == 2);

    model.removeMarker (m);
    CHECK (model.markers().getNumChildren() == 1);

    model.undo.undo();                       // undo the remove
    CHECK (model.markers().getNumChildren() == 2);

    // Negative time clamps to 0.
    CHECK (model.markerTimeSeconds (model.addMarker (-3.0, "x")) == Catch::Approx (0.0));
}

TEST_CASE ("TempoMap converts step changes and linear ramps exactly")
{
    using namespace dishsoap::music;

    SECTION ("step changes integrate piecewise and invert")
    {
        TempoMap map ({ { 0.0, 120.0, false },
                        { 4.0,  60.0, false },
                        { 8.0, 180.0, false } });

        CHECK (map.toSeconds (4.0) == Catch::Approx (2.0));
        CHECK (map.toSeconds (8.0) == Catch::Approx (6.0));
        CHECK (map.toSeconds (11.0) == Catch::Approx (7.0));
        CHECK (map.toQuarters (2.0) == Catch::Approx (4.0));
        CHECK (map.toQuarters (6.0) == Catch::Approx (8.0));
        CHECK (map.toQuarters (7.0) == Catch::Approx (11.0));
        CHECK (map.bpmAtQuarter (6.0) == Catch::Approx (60.0));
    }

    SECTION ("linear ramps use the integral of reciprocal tempo")
    {
        TempoMap map ({ { 0.0, 60.0, true },
                        { 4.0, 120.0, false } });
        const double expected = 4.0 * std::log (2.0); // 60/slope * ln(120/60)
        CHECK (map.toSeconds (4.0) == Catch::Approx (expected));
        CHECK (map.toQuarters (expected) == Catch::Approx (4.0));
        CHECK (map.bpmAtQuarter (2.0) == Catch::Approx (90.0));

        for (double q : { 0.25, 1.0, 2.5, 4.0, 7.0 })
            CHECK (map.toQuarters (map.toSeconds (q)) == Catch::Approx (q).margin (1.0e-9));
    }

    SECTION ("bad and duplicate points normalise deterministically")
    {
        TempoMap map ({ { 4.0, -1.0, false },
                        { 4.0, 90.0, false } });
        REQUIRE (map.points.front().quarter == Catch::Approx (0.0));
        CHECK (map.points.back().bpm == Catch::Approx (90.0));
    }
}

TEST_CASE ("TimeSignatureMap reports meter and bars across changes")
{
    using namespace dishsoap::music;
    TimeSignatureMap map ({ { 0.0, { 4, 4 } },
                            { 8.0, { 3, 4 } },
                            { 14.0, { 6, 8 } } });

    CHECK (map.atQuarter (7.9).num == 4);
    CHECK (map.atQuarter (8.0).num == 3);
    CHECK (map.atQuarter (14.0).den == 8);

    auto a = map.toBarBeatAtQuarter (0.0);
    auto b = map.toBarBeatAtQuarter (8.0);  // two 4/4 bars completed
    auto c = map.toBarBeatAtQuarter (11.0); // one 3/4 bar later
    CHECK (a.bar == 1); CHECK (a.beat == 1);
    CHECK (b.bar == 3); CHECK (b.beat == 1);
    CHECK (c.bar == 4); CHECK (c.beat == 1);
}

TEST_CASE ("Bar, beat and tick land on the tick a position names")
{
    using namespace dishsoap::music;
    TimeSignatureMap map ({ { 0.0, { 4, 4 } } });
    auto text = [&] (double quarter)
    {
        const auto p = map.toBarBeatAtQuarter (quarter);
        return juce::String (p.bar) + "." + juce::String (p.beat) + "."
             + juce::String (p.tick).paddedLeft ('0', 3);
    };
    // 1.9 beats into a bar is a hair under 1900 ticks in binary.
    CHECK (text (257.9)  == "65.2.900");
    CHECK (text (105.49) == "27.2.490");
    CHECK (text (185.49) == "47.2.490");
    CHECK (text (256.0 - 1.0e-9) == "65.1.000");   // a bar line reached by arithmetic
    CHECK (text (255.9995) == "64.4.999");         // a real position just before it
    CHECK (text (0.0) == "1.1.000");

    // The same through a meter change and a seconds round trip.
    TimeSignatureMap changing ({ { 0.0, { 4, 4 } }, { 8.0, { 6, 8 } } });
    const auto p = changing.toBarBeatAtQuarter (8.0 + 2.5 * 0.5 + 0.3 * 0.5);
    CHECK (p.bar == 3); CHECK (p.beat == 3); CHECK (p.tick == 800);
}

TEST_CASE ("KeySignatureMap normalises modal project key changes")
{
    using namespace dishsoap::music;
    KeySignatureMap map ({ { 8.0, { 19, 99 } },
                           { 4.0, { -2, 3 } },
                           { 4.0, { 5, 1 } } });
    REQUIRE (map.points.size() == 3);
    CHECK (map.points.front().quarter == Approx (0.0));
    CHECK (map.atQuarter (3.9).root == 5);
    CHECK (map.atQuarter (4.0).root == 5); // last duplicate writer wins
    CHECK (map.atQuarter (4.0).mode == 1);
    CHECK (map.atQuarter (8.0).root == 7);
    CHECK (map.atQuarter (8.0).mode == 7);
    CHECK_FALSE (notation::keyPrefersFlats (2, 3)); // D Dorian -> C major
    CHECK (notation::keyPrefersFlats (3, 3)); // E-flat Dorian -> D-flat major
}

TEST_CASE ("Tempo drives seconds; musical positions are stored in beats")
{
    ProjectModel model;
    REQUIRE (model.getBpm() == Catch::Approx (120.0));

    auto midiTrack = model.addMidiTrack ("Keys");
    auto midiSrc   = model.addMidiSource();
    auto midiClip  = model.addClip (midiTrack, midiSrc, 1.0, 4.0, "riff");
    auto note0     = model.addNote (model.getSourceById (midiSrc), 60, 0.5, 0.25, 0.8f);

    auto audioTrack = model.addAudioTrack ("Drums");
    auto audioSrc   = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto audioClip  = model.addClip (audioTrack, audioSrc, 2.0, 2.0, "loop");
    auto lane       = model.getOrCreateLane (audioTrack, ids::gainDb);
    auto pt         = model.addAutomationPoint (lane, 2.0, -6.0f);
    auto mk         = model.addMarker (2.0, "Drop");

    // Storage is QUARTER-NOTE beats: at 120 BPM, 1s = 2 beats.
    CHECK ((double) midiClip[ids::start] == Catch::Approx (2.0));   // 1.0s
    CHECK ((double) note0[ids::start]    == Catch::Approx (1.0));   // 0.5s

    SECTION ("changing tempo re-derives seconds; stored beats don't move")
    {
        model.setBpm (240.0);   // twice as fast → half the seconds

        // Stored beats: unchanged.
        CHECK ((double) midiClip[ids::start] == Catch::Approx (2.0));

        // Derived seconds (what the UI + engine see): halved.
        CHECK (model.clipStartSeconds  (midiClip)  == Catch::Approx (0.5));
        CHECK (model.clipLengthSeconds (midiClip)  == Catch::Approx (2.0));
        CHECK (model.noteStartSeconds  (note0)     == Catch::Approx (0.25));
        CHECK (model.clipStartSeconds  (audioClip) == Catch::Approx (1.0));
        CHECK (model.pointTimeSeconds  (pt)        == Catch::Approx (1.0));
        CHECK (model.markerTimeSeconds (mk)        == Catch::Approx (1.0));
    }

    SECTION ("audio clips remember the tempo their samples sit at")
    {
        CHECK ((double) audioClip[ids::originalBpm] == Catch::Approx (120.0));
    }

    SECTION ("a tempo round-trip restores the seconds exactly (no drift)")
    {
        model.setBpm (137.0);
        model.setBpm (200.0);
        model.setBpm (120.0);   // back to where we started — beats never moved
        CHECK (model.clipStartSeconds  (midiClip)  == Catch::Approx (1.0));
        CHECK (model.clipLengthSeconds (midiClip)  == Catch::Approx (4.0));
        CHECK (model.clipStartSeconds  (audioClip) == Catch::Approx (2.0));
    }
}

TEST_CASE ("Legacy (v1, seconds) projects migrate to beats on load")
{
    using namespace dishsoap;

    // Hand-build a minimal legacy document: NO version property, musical times in
    // SECONDS, a 90 BPM tempo, one audio clip + one marker.
    juce::ValueTree proj (ids::Project);
    proj.setProperty (ids::bpm, 90.0, nullptr);

    juce::ValueTree tracks (ids::Tracks), track (ids::Track), clips (ids::Clips), clip (ids::Clip);
    clip.setProperty (ids::start,  2.0, nullptr);   // seconds
    clip.setProperty (ids::length, 4.0, nullptr);
    clips.appendChild (clip, nullptr);
    track.appendChild (clips, nullptr);
    tracks.appendChild (track, nullptr);

    // The first release also saved MIDI clips in the Clip Tray. It had no
    // timeline start, but its length/offset/fades were still seconds and must
    // be migrated before the tray is converted into today's Dumpster.
    juce::ValueTree midiTrack (ids::Track), midiClips (ids::Clips);
    midiTrack.setProperty (ids::id, "legacy-midi-track", nullptr);
    midiTrack.setProperty (ids::kind, "midi", nullptr);
    midiTrack.appendChild (midiClips, nullptr);
    tracks.appendChild (midiTrack, nullptr);
    proj.appendChild (tracks, nullptr);

    juce::ValueTree sources (ids::ClipSources), midiSource (ids::Source);
    midiSource.setProperty (ids::id, "legacy-midi-source", nullptr);
    midiSource.setProperty (ids::type, "midi", nullptr);
    juce::ValueTree notes (ids::Notes), note (ids::Note);
    note.setProperty (ids::note, 64, nullptr);
    note.setProperty (ids::start, 0.5, nullptr);
    note.setProperty (ids::length, 0.25, nullptr);
    notes.appendChild (note, nullptr);
    midiSource.appendChild (notes, nullptr);
    sources.appendChild (midiSource, nullptr);
    proj.appendChild (sources, nullptr);

    juce::ValueTree tray (ids::ClipTray), trayClip (ids::TrayClip);
    trayClip.setProperty (ids::name, "Legacy phrase", nullptr);
    trayClip.setProperty (ids::contentRef, "legacy-midi-source", nullptr);
    trayClip.setProperty (ids::length, 2.0, nullptr);
    trayClip.setProperty (ids::contentOffset, 0.5, nullptr);
    trayClip.setProperty (ids::fadeIn, 0.25, nullptr);
    trayClip.setProperty (ids::fadeOut, 0.5, nullptr);
    tray.appendChild (trayClip, nullptr);
    proj.appendChild (tray, nullptr);

    juce::ValueTree markers (ids::Markers), marker (ids::Marker);
    marker.setProperty (ids::time, 3.0, nullptr);   // seconds
    markers.appendChild (marker, nullptr);
    proj.appendChild (markers, nullptr);

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-legacy", ".dishsoap");
    proj.createXml()->writeTo (file);

    ProjectModel model;
    REQUIRE (model.loadFrom (file));
    file.deleteFile();

    CHECK ((int) model.state.getProperty (ids::version, 1)
           == ProjectModel::currentSchemaVersion);

    auto loaded = model.tracks().getChild (0).getChildWithName (ids::Clips).getChild (0);
    // 2.0s at 90 BPM → 3.0 beats stored; seconds are preserved through the migration.
    CHECK ((double) loaded[ids::start] == Catch::Approx (3.0));      // beats
    CHECK (model.clipStartSeconds  (loaded) == Catch::Approx (2.0)); // seconds intact
    CHECK (model.clipLengthSeconds (loaded) == Catch::Approx (4.0));
    CHECK (model.markerTimeSeconds (model.markers().getChild (0)) == Catch::Approx (3.0));

    CHECK_FALSE (model.clipTray().isValid());
    const auto slot = model.launcherSlotAt ("legacy-midi-track", 0);
    REQUIRE (slot.isValid());
    CHECK ((double) slot[ids::length] == Catch::Approx (3.0));
    CHECK ((double) slot[ids::contentOffset] == Catch::Approx (0.75));
    CHECK ((double) slot[ids::fadeIn] == Catch::Approx (0.375));
    CHECK ((double) slot[ids::fadeOut] == Catch::Approx (0.75));
    CHECK (model.clipLengthSeconds (slot) == Catch::Approx (2.0));
    CHECK (model.clipOffsetSeconds (slot) == Catch::Approx (0.5));
    const auto restoredSource = model.getSourceById (slot[ids::contentRef]);
    REQUIRE (restoredSource.isValid());
    const auto restoredNote = ProjectModel::getNotes (restoredSource).getChild (0);
    CHECK ((double) restoredNote[ids::start] == Catch::Approx (0.75));
    CHECK ((double) restoredNote[ids::length] == Catch::Approx (0.375));
}

TEST_CASE ("Project tempo and time-signature changes persist and affect spans")
{
    using namespace dishsoap;
    ProjectModel model;

    auto tempo = model.addTempoPoint (4.0, 60.0);
    REQUIRE (tempo.isValid());
    model.addTempoPoint (8.0, 120.0, true); // the 4..8 segment ramps
    model.addTimeSignaturePoint (8.0, 3, 4);
    auto key = model.addKeySignaturePoint (10.8, 7, 6); // snaps to the bar at 11

    CHECK (model.tempoPoints().getNumChildren() == 3);
    CHECK (model.timeSignaturePoints().getNumChildren() == 2);
    CHECK (model.keySignaturePoints().getNumChildren() == 2);
    CHECK ((double) key[ids::time] == Approx (11.0));
    CHECK (model.keySignatureMap().atQuarter (11.0).root == 7);
    CHECK (model.keySignatureMap().atQuarter (11.0).mode == 6);
    CHECK (model.getBpmAtSeconds (model.beatsToSeconds (5.0)) == Catch::Approx (75.0));
    CHECK (model.getTimeSigAtSeconds (model.beatsToSeconds (8.0)).num == 3);

    // A clip's length is a musical span beginning at its own start, not a
    // duration projected from beat zero.
    auto track = model.tracks().getChild (0);
    const auto source = model.addAudioSource (juce::File ("/tmp/tempo-map.wav"));
    auto clip = model.addClip (track, source, model.beatsToSeconds (3.0),
                              model.beatSpanToSeconds (3.0, 3.0), "Across change");
    CHECK ((double) clip[ids::start] == Catch::Approx (3.0));
    CHECK ((double) clip[ids::length] == Catch::Approx (3.0));
    CHECK (model.clipLengthSeconds (clip)
           == Catch::Approx (model.beatsToSeconds (6.0) - model.beatsToSeconds (3.0)));

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-tempo-map", ".dishsoap");
    REQUIRE (model.saveSnapshotTo (file));

    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    file.deleteFile();
    CHECK (loaded.tempoPoints().getNumChildren() == 3);
    CHECK (loaded.timeSignaturePoints().getNumChildren() == 2);
    CHECK (loaded.keySignaturePoints().getNumChildren() == 2);
    CHECK (loaded.keySignatureMap().atQuarter (11.0).root == 7);
    CHECK (loaded.tempoMap().toSeconds (8.0) == Catch::Approx (model.tempoMap().toSeconds (8.0)));

    loaded.removeTempoPoint (loaded.tempoPoints().getChild (1));
    CHECK (loaded.tempoPoints().getNumChildren() == 2);
    loaded.undo.undo();
    CHECK (loaded.tempoPoints().getNumChildren() == 3);

    loaded.removeKeySignaturePoint (loaded.keySignaturePoints().getChild (1));
    CHECK (loaded.keySignaturePoints().getNumChildren() == 1);
    loaded.undo.undo();
    CHECK (loaded.keySignaturePoints().getNumChildren() == 2);
}

TEST_CASE ("Insert and cut time carry tempo and meter events")
{
    ProjectModel model;
    model.addTempoPoint (4.0, 90.0);
    model.addTempoPoint (8.0, 60.0);
    model.addTimeSignaturePoint (8.0, 3, 4);
    model.addKeySignaturePoint (8.0, 7, 1);

    SECTION ("insert shifts events by the inserted musical span")
    {
        const double at = model.beatsToSeconds (4.0);
        const double duration = model.beatSpanToSeconds (4.0, 2.0);
        model.insertTime (at, duration);
        CHECK ((double) model.tempoPoints().getChild (1)[ids::time] == Approx (6.0));
        CHECK ((double) model.tempoPoints().getChild (2)[ids::time] == Approx (10.0));
        CHECK ((double) model.timeSignaturePoints().getChild (1)[ids::time] == Approx (10.0));
        CHECK ((double) model.keySignaturePoints().getChild (1)[ids::time] == Approx (10.0));
    }

    SECTION ("cut preserves the tempo and meter heard after the removed range")
    {
        const double from = model.beatsToSeconds (4.0);
        const double to   = model.beatsToSeconds (8.0);
        model.removeTime (from, to);

        const auto tempo = model.tempoMap();
        CHECK (tempo.bpmAtQuarter (4.0) == Approx (60.0));
        CHECK (model.timeSignatureMap().atQuarter (4.0).num == 3);
        CHECK (model.keySignatureMap().atQuarter (4.0).root == 7);
        CHECK (model.keySignatureMap().atQuarter (4.0).mode == 1);
        CHECK (model.tempoPoints().getNumChildren() == 2); // zero + join, no duplicates
        CHECK (model.timeSignaturePoints().getNumChildren() == 2);
        CHECK (model.keySignaturePoints().getNumChildren() == 2);
    }
}

TEST_CASE ("Clip manual stretch ratio: default, set, clamp, persist")
{
    using namespace dishsoap;
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto src = model.addAudioSource (juce::File ("/tmp/x.wav"));
    auto clip = model.addClip (track, src, 0.0, 4.0, "A");

    CHECK (ProjectModel::getClipStretchRatio (clip) == Catch::Approx (1.0));   // default

    model.setClipStretchRatio (clip, 2.0);
    CHECK (ProjectModel::getClipStretchRatio (clip) == Catch::Approx (2.0));

    model.setClipStretchRatio (clip, 99.0);    // clamps to the sane max
    CHECK (ProjectModel::getClipStretchRatio (clip) == Catch::Approx (10.0));
    model.setClipStretchRatio (clip, 0.0);     // clamps to the sane min
    CHECK (ProjectModel::getClipStretchRatio (clip) == Catch::Approx (0.1));

    CHECK (ProjectModel::getClipStretchMode (clip) == 0);   // legacy/default = Poly
    model.setClipStretchMode (clip, 2);
    CHECK (ProjectModel::getClipStretchMode (clip) == 2);
    model.setClipStretchMode (clip, 99);
    CHECK (ProjectModel::getClipStretchMode (clip) == 3);
    model.setClipStretchMode (clip, -4);
    CHECK (ProjectModel::getClipStretchMode (clip) == 0);
}

TEST_CASE ("movePlugin reorders within a slot (engine runs in child order)")
{
    using namespace dishsoap;
    ProjectModel model;
    auto track = model.addMidiTrack ("Keys");
    model.addPlugin (track, "<x/>", "EQ",         pluginslot::audiofx);
    model.addPlugin (track, "<x/>", "Compressor", pluginslot::audiofx);
    model.addPlugin (track, "<x/>", "Reverb",     pluginslot::audiofx);

    auto chain = ProjectModel::getPlugins (track);
    auto nameAt = [&] (int i) { return chain.getChild (i)[ids::name].toString(); };
    REQUIRE (chain.getNumChildren() == 3);
    CHECK (nameAt (0) == "EQ"); CHECK (nameAt (1) == "Compressor"); CHECK (nameAt (2) == "Reverb");

    model.movePlugin (chain.getChild (2), -1);   // Reverb up
    CHECK (nameAt (0) == "EQ"); CHECK (nameAt (1) == "Reverb"); CHECK (nameAt (2) == "Compressor");

    model.movePlugin (chain.getChild (0), +1);   // EQ down
    CHECK (nameAt (0) == "Reverb"); CHECK (nameAt (1) == "EQ"); CHECK (nameAt (2) == "Compressor");

    model.movePlugin (chain.getChild (0), -1);   // already first: no-op
    CHECK (nameAt (0) == "Reverb");

    model.movePlugin (chain.getChild (0), +2);   // first -> last in one marked drop
    CHECK (nameAt (0) == "EQ"); CHECK (nameAt (1) == "Compressor"); CHECK (nameAt (2) == "Reverb");

    model.movePlugin (chain.getChild (2), -2);   // last -> first in one marked drop
    CHECK (nameAt (0) == "Reverb"); CHECK (nameAt (1) == "EQ"); CHECK (nameAt (2) == "Compressor");
}

TEST_CASE ("saveTo collects external audio into the project folder and stores relative paths")
{
    auto tmp     = juce::File::getSpecialLocation (juce::File::tempDirectory);
    auto projDir = tmp.getChildFile ("ds_collect_test");
    projDir.deleteRecursively();
    projDir.createDirectory();

    // An audio file living OUTSIDE the project folder.
    auto external = tmp.getChildFile ("ds_external_sample.wav");
    external.replaceWithText ("pretend-audio-bytes");

    ProjectModel model;
    const auto sid = model.addAudioSource (external);

    auto projFile = projDir.getChildFile ("song.dishsoap");
    REQUIRE (model.saveTo (projFile));

    // The file was copied into <projDir>/Audio, and the saved XML is relative.
    CHECK (projDir.getChildFile ("Audio").getChildFile ("ds_external_sample.wav").existsAsFile());
    const auto xmlText = projFile.loadFileAsString();
    CHECK (xmlText.contains ("Audio/ds_external_sample.wav"));
    CHECK (! xmlText.contains (external.getFullPathName()));

    // Loading resolves the relative path back to an absolute one inside the project.
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (projFile));
    const auto resolved = loaded.getSourceById (sid)[ids::file].toString();
    CHECK (juce::File::isAbsolutePath (resolved));
    CHECK (juce::File (resolved).isAChildOf (projDir));

    projDir.deleteRecursively();
    external.deleteFile();
}

TEST_CASE ("Comp takes: overlapping recordings stash, and activating swaps them in")
{
    ProjectModel model;
    auto track = model.addAudioTrack ("Vox");
    const auto s1 = model.addAudioSource (juce::File ("/tmp/dishsoap-test/take1.wav"));
    const auto s2 = model.addAudioSource (juce::File ("/tmp/dishsoap-test/take2.wav"));

    auto clips = track.getChildWithName (ids::Clips);

    // Take 1 over bars [0,4); then a re-record over the same region.
    auto t1 = model.addClip (track, s1, 0.0, 4.0, "Take 1");
    auto t2 = model.addClip (track, s2, 0.0, 4.0, "Take 2");
    model.recordTakeStash (track, t2);

    SECTION ("the new take is active, the old one is stashed")
    {
        CHECK (clips.getNumChildren() == 1);                      // only the active take plays
        CHECK (clips.getChild (0)[ids::contentRef].toString() == s2);
        auto takes = ProjectModel::getTakes (track);
        REQUIRE (takes.isValid());
        CHECK (takes.getNumChildren() == 1);
        CHECK (takes.getChild (0)[ids::contentRef].toString() == s1);
        // both share a take group
        CHECK (clips.getChild (0)[ids::takeGroup].toString().isNotEmpty());
        CHECK (clips.getChild (0)[ids::takeGroup] == takes.getChild (0)[ids::takeGroup]);
    }

    SECTION ("activating the stashed take swaps it back to active")
    {
        auto stashed = ProjectModel::getTakes (track).getChild (0);   // Take 1
        model.activateTake (stashed);
        CHECK (clips.getNumChildren() == 1);
        CHECK (clips.getChild (0)[ids::contentRef].toString() == s1);  // Take 1 now plays
        CHECK (ProjectModel::getTakes (track).getChild (0)[ids::contentRef].toString() == s2);
    }

    SECTION ("quick-swipe promotes only the selected region and undo restores the full pass")
    {
        auto stashed = ProjectModel::getTakes (track).getChild (0);   // Take 1
        auto selected = model.compTakeRange (stashed, 1.0, 3.0);
        REQUIRE (selected.isValid());
        CHECK (clips.getNumChildren() == 3);
        CHECK (ProjectModel::getTakes (track).getNumChildren() == 2); // both full passes archived

        std::vector<juce::ValueTree> regions;
        for (auto c : clips) regions.push_back (c);
        std::sort (regions.begin(), regions.end(), [&] (const auto& a, const auto& b)
        {
            return model.clipStartSeconds (a) < model.clipStartSeconds (b);
        });
        CHECK (model.clipStartSeconds (regions[0]) == Approx (0.0));
        CHECK (model.clipLengthSeconds (regions[0]) == Approx (1.0));
        CHECK (regions[0][ids::contentRef].toString() == s2);
        CHECK (model.clipStartSeconds (regions[1]) == Approx (1.0));
        CHECK (model.clipLengthSeconds (regions[1]) == Approx (2.0));
        CHECK (model.clipOffsetSeconds (regions[1]) == Approx (1.0));
        CHECK (regions[1][ids::contentRef].toString() == s1);
        CHECK (model.clipStartSeconds (regions[2]) == Approx (3.0));
        CHECK (model.clipLengthSeconds (regions[2]) == Approx (1.0));
        CHECK (model.clipOffsetSeconds (regions[2]) == Approx (3.0));
        CHECK (regions[2][ids::contentRef].toString() == s2);
        for (const auto& region : regions)
            CHECK ((bool) region.getProperty (ids::compSegment, false));
        CHECK (model.countSourceRefs (s1) == 2); // archived full take + selected region
        CHECK (model.countSourceRefs (s2) == 3); // archived full take + left/right regions

        REQUIRE (model.undo.canUndo());
        model.undo.undo();
        CHECK (clips.getNumChildren() == 1);
        CHECK (clips.getChild (0)[ids::contentRef].toString() == s2);
        CHECK (ProjectModel::getTakes (track).getNumChildren() == 1);
    }

    SECTION ("whole-take selection replaces a regional composite without keeping fragments")
    {
        auto take1 = ProjectModel::getTakes (track).getChild (0);
        REQUIRE (model.compTakeRange (take1, 1.0, 3.0).isValid());
        model.activateTake (take1);

        REQUIRE (clips.getNumChildren() == 1);
        CHECK (clips.getChild (0)[ids::contentRef].toString() == s1);
        CHECK (model.clipStartSeconds (clips.getChild (0)) == Approx (0.0));
        CHECK (model.clipLengthSeconds (clips.getChild (0)) == Approx (4.0));
        auto takes = ProjectModel::getTakes (track);
        REQUIRE (takes.getNumChildren() == 1);
        CHECK (takes.getChild (0)[ids::contentRef].toString() == s2);
    }
}

TEST_CASE ("Modulation: LFOs and their targets form a per-track mod matrix")
{
    ProjectModel model;
    auto track = model.addAudioTrack ("Synth");

    SECTION ("a new modulator gets sensible defaults")
    {
        auto lfo = model.addModulator (track);
        REQUIRE (lfo.isValid());
        CHECK (ProjectModel::getModulators (track).getNumChildren() == 1);
        CHECK (lfo[ids::shape].toString() == "sine");
        CHECK (lfo[ids::sourceType].toString() == "lfo");
        CHECK ((bool) lfo[ids::sync] == true);
        CHECK ((bool) lfo[ids::bipolar] == true);
        CHECK ((bool) lfo[ids::enabled] == true);
        CHECK (lfo[ids::id].toString().isNotEmpty());
        CHECK ((float) lfo[ids::macroValue] == Approx (0.5f));
        CHECK (lfo[ids::stepValues].toString().isNotEmpty());
    }

    SECTION ("targets route an LFO to params; one target per param")
    {
        auto lfo = model.addModulator (track);
        model.addModTarget (lfo, "pan", 0.5f);
        model.addModTarget (lfo, "gainDb", 0.3f);
        CHECK (lfo.getNumChildren() == 2);

        // Re-adding the same paramRef updates depth rather than duplicating.
        model.addModTarget (lfo, "pan", -0.8f);
        CHECK (lfo.getNumChildren() == 2);
        auto t = ProjectModel::getModTarget (lfo, "pan");
        REQUIRE (t.isValid());
        CHECK ((float) t[ids::depth] == Approx (-0.8f));
    }

    SECTION ("depth clamps to [-1, 1]")
    {
        auto lfo = model.addModulator (track);
        auto t = model.addModTarget (lfo, "pan", 0.0f);
        model.setModTargetDepth (t, 5.0f);
        CHECK ((float) t[ids::depth] == Approx (1.0f));
    }

    SECTION ("source settings and per-target curves validate and clamp")
    {
        auto mod = model.addModulator (track);
        model.setModSourceType (mod, "follower");
        model.setModAttackMs (mod, 0.0);
        model.setModReleaseMs (mod, 50000.0);
        model.setModSensitivity (mod, 50.0f);
        model.setModMacroValue (mod, -1.0f);
        model.setModStepValues (mod, "0,1,0,1,0,1,0,1");
        auto target = model.addModTarget (mod, "pan", 0.5f);
        model.setModTargetCurve (target, "sCurve");

        CHECK (mod[ids::sourceType].toString() == "follower");
        CHECK ((double) mod[ids::attackMs] == Approx (1.0));
        CHECK ((double) mod[ids::releaseMs] == Approx (10000.0));
        CHECK ((float) mod[ids::sensitivity] == Approx (36.0f));
        CHECK ((float) mod[ids::macroValue] == Approx (0.0f));
        CHECK (mod[ids::stepValues].toString() == "0,1,0,1,0,1,0,1");
        CHECK (target[ids::curve].toString() == "sCurve");

        model.setModSourceType (mod, "not-a-source");
        model.setModTargetCurve (target, "not-a-curve");
        CHECK (mod[ids::sourceType].toString() == "lfo");
        CHECK (target[ids::curve].toString() == "linear");
    }

    SECTION ("removing a target and a modulator")
    {
        auto lfo = model.addModulator (track);
        auto t = model.addModTarget (lfo, "pan", 0.5f);
        model.removeModTarget (t);
        CHECK (lfo.getNumChildren() == 0);
        model.removeModulator (lfo);
        CHECK (ProjectModel::getModulators (track).getNumChildren() == 0);
    }

    SECTION ("undo restores a removed modulator")
    {
        auto lfo = model.addModulator (track);
        model.addModTarget (lfo, "pan", 0.5f);
        model.undo.beginNewTransaction();
        model.removeModulator (lfo);
        CHECK (ProjectModel::getModulators (track).getNumChildren() == 0);
        model.undo.undo();
        CHECK (ProjectModel::getModulators (track).getNumChildren() == 1);
    }
}

TEST_CASE ("MIDI learn mappings persist targets, channels and controller ranges")
{
    ProjectModel model;
    auto track = model.addAudioTrack ("Mapped");
    auto macro = model.addModulator (track);
    model.setModSourceType (macro, "macro");

    SECTION ("one target is relearned without duplicating its mapping")
    {
        auto first = model.addMidiMapping ("cc74", 2, "macro", macro[ids::id].toString());
        REQUIRE (first.isValid());
        CHECK (model.midiMappings().getNumChildren() == 1);
        CHECK (first[ids::controllerRef].toString() == "cc74");
        CHECK ((int) first[ids::channel] == 2);

        auto learnedAgain = model.addMidiMapping ("cc1", 7, "macro", macro[ids::id].toString());
        CHECK (learnedAgain == first);
        CHECK (model.midiMappings().getNumChildren() == 1);
        CHECK (first[ids::controllerRef].toString() == "cc1");
        CHECK ((int) first[ids::channel] == 7);
    }

    SECTION ("one controller may intentionally drive several targets")
    {
        auto macroMap = model.addMidiMapping ("cc1", 0, "macro", macro[ids::id].toString());
        auto pluginMap = model.addMidiMapping ("cc1", 0, "plugin", "node-1", 6);
        REQUIRE (macroMap.isValid());
        REQUIRE (pluginMap.isValid());
        CHECK (model.midiMappings().getNumChildren() == 2);
        CHECK (ProjectModel::getMidiMappingForTarget (
            model.state, "plugin", "node-1", 6) == pluginMap);
    }

    SECTION ("command and footswitch mappings retain their source device")
    {
        const auto command = control_surface::commandId (control_surface::Command::record);
        auto mapping = model.addMidiMapping (
            "cc64", 1, "command", command, -1, "midi-input-stable-id");
        REQUIRE (mapping.isValid());
        CHECK (mapping[ids::targetType].toString() == "command");
        CHECK (mapping[ids::targetId].toString() == "record");
        CHECK (mapping[ids::sourceDevice].toString() == "midi-input-stable-id");
        CHECK (ProjectModel::getMidiMappingForTarget (
            model.state, "command", "record") == mapping);
    }

    SECTION ("ranges clamp and may invert")
    {
        auto mapping = model.addMidiMapping ("cc11", 99, "plugin", "node-2", 3);
        REQUIRE (mapping.isValid());
        CHECK ((int) mapping[ids::channel] == 16);
        model.setMidiMappingChannel (mapping, -4);
        CHECK ((int) mapping[ids::channel] == 0);
        model.setMidiMappingRange (mapping, 0.8f, 0.2f);
        CHECK (ProjectModel::applyMidiMapping (mapping, 0.0f) == Approx (0.8f));
        CHECK (ProjectModel::applyMidiMapping (mapping, 0.5f) == Approx (0.5f));
        CHECK (ProjectModel::applyMidiMapping (mapping, 1.0f) == Approx (0.2f));
    }

    SECTION ("controller moves bypass undo history and removal is recoverable")
    {
        auto mapping = model.addMidiMapping ("cc7", 1, "macro", macro[ids::id].toString());
        model.undo.clearUndoHistory();
        model.setModMacroValueFromController (macro, 0.9f);
        CHECK ((float) macro[ids::macroValue] == Approx (0.9f));
        CHECK_FALSE (model.undo.canUndo());

        model.undo.beginNewTransaction ("Remove mapping");
        model.removeMidiMapping (mapping);
        CHECK (model.midiMappings().getNumChildren() == 0);
        REQUIRE (model.undo.undo());
        CHECK (model.midiMappings().getNumChildren() == 1);
    }

    SECTION ("mapping state survives project serialization")
    {
        model.addMidiMapping ("pitchbend", 3, "plugin", "node-roundtrip", 9);
        const auto xml = model.state.toXmlString();
        auto restored = juce::ValueTree::fromXml (xml);
        REQUIRE (restored.isValid());
        auto mapping = ProjectModel::getMidiMappingForTarget (
            restored, "plugin", "node-roundtrip", 9);
        REQUIRE (mapping.isValid());
        CHECK (mapping[ids::controllerRef].toString() == "pitchbend");
        CHECK ((int) mapping[ids::channel] == 3);
    }

    SECTION ("removing a mapped macro removes and undo restores its mapping")
    {
        model.addMidiMapping ("cc2", 1, "macro", macro[ids::id].toString());
        model.undo.beginNewTransaction ("Remove mapped macro");
        model.removeModulator (macro);
        CHECK (model.midiMappings().getNumChildren() == 0);
        REQUIRE (model.undo.undo());
        CHECK (ProjectModel::getModulators (track).getNumChildren() == 1);
        CHECK (model.midiMappings().getNumChildren() == 1);
    }

    SECTION ("removing a mapped plugin removes and undo restores its mapping")
    {
        auto plugin = model.addPlugin (track, "<desc/>", "Mapped effect");
        model.addMidiMapping ("cc12", 1, "plugin", plugin[ids::id].toString(), 4);
        model.undo.beginNewTransaction ("Remove mapped plugin");
        model.removePlugin (plugin);
        CHECK (model.midiMappings().getNumChildren() == 0);
        REQUIRE (model.undo.undo());
        CHECK (ProjectModel::getPlugins (track).getNumChildren() == 1);
        CHECK (model.midiMappings().getNumChildren() == 1);
    }

    CHECK_FALSE (model.addMidiMapping ({}, 1, "macro", "target").isValid());
    CHECK_FALSE (model.addMidiMapping ("cc1", 1, "unknown", "target").isValid());
}

TEST_CASE ("MCU control-surface messages decode without musical MIDI leakage",
           "[model][control-surface]")
{
    using namespace control_surface;
    Decoder decoder;
    Event event;

    REQUIRE (decoder.decode (Protocol::mackieControl,
        juce::MidiMessage::pitchWheel (3, 12288), event));
    CHECK (event.type == EventType::trackFader);
    CHECK (event.strip == 2);
    CHECK (event.value == Approx (12288.0 / 16383.0));

    REQUIRE (decoder.decode (Protocol::mackieControl,
        juce::MidiMessage::controllerEvent (1, 18, 65), event));
    CHECK (event.type == EventType::trackPanDelta);
    CHECK (event.strip == 2);
    CHECK (event.delta == -1);

    REQUIRE (decoder.decode (Protocol::mackieControl,
        juce::MidiMessage::noteOn (1, 19, (juce::uint8) 127), event));
    CHECK (event.type == EventType::trackMute);
    CHECK (event.strip == 3);
    CHECK (event.pressed);

    REQUIRE (decoder.decode (Protocol::mackieControl,
        juce::MidiMessage::noteOn (1, 94, (juce::uint8) 127), event));
    CHECK (event.type == EventType::command);
    CHECK (event.command == Command::play);
    CHECK (event.pressed);

    REQUIRE (decoder.decode (Protocol::mackieControl,
        juce::MidiMessage::noteOn (1, 47, (juce::uint8) 127), event));
    CHECK (event.type == EventType::bankDelta);
    CHECK (event.delta == 8);
}

TEST_CASE ("HUI zone pairs, split faders, and command names round-trip",
           "[model][control-surface]")
{
    using namespace control_surface;
    Decoder decoder;
    Event event;

    CHECK (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 15, 0x0e), event));
    REQUIRE (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 47, 0x44), event));
    CHECK (event.type == EventType::command);
    CHECK (event.command == Command::play);
    CHECK (event.pressed);

    CHECK (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 15, 4), event));
    REQUIRE (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 47, 0x42), event));
    CHECK (event.type == EventType::trackMute);
    CHECK (event.strip == 4);

    CHECK (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 32, 12), event));
    REQUIRE (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 0, 64), event));
    CHECK (event.type == EventType::trackFader);
    CHECK (event.strip == 0);
    CHECK (event.value == Approx (((64 << 7) | 12) / 16383.0));

    CHECK (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 15, 0x0a), event));
    REQUIRE (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 47, 0x43), event));
    CHECK (event.type == EventType::bankDelta);
    CHECK (event.delta == 8);

    CHECK (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 15, 0x1d), event));
    REQUIRE (decoder.decode (Protocol::hui,
        juce::MidiMessage::controllerEvent (1, 47, 0x40), event));
    CHECK (event.type == EventType::command);
    CHECK (event.command == Command::playStop);

    for (int value = (int) Command::play; value <= (int) Command::redo; ++value)
    {
        const auto command = static_cast<Command> (value);
        CHECK (commandFromId (commandId (command)) == command);
        CHECK (commandName (command) != "Unknown command");
    }
    CHECK (protocolName (Protocol::mackieControl) == "Mackie Control (MCU)");
    CHECK (gainDbFromFader (faderFromGainDb (0.0f)) == Approx (0.0f).margin (1.0e-5f));
}

TEST_CASE ("MIDI export writes a readable Standard MIDI File")
{
    ProjectModel model;
    model.setBpm (120.0);
    auto track = model.addMidiTrack ("Keys");
    const auto srcId = model.addMidiSource();
    auto src = model.getSourceById (srcId);
    model.addNote (src, 60, 0.0, 0.5, 0.8f);
    model.addNote (src, 64, 0.5, 0.5, 0.7f);
    model.addNote (src, 67, 1.0, 1.0, 0.9f);
    auto cc = model.getOrCreateControllerLane (src, "cc1");
    auto ccStart = model.addControllerPointBeats (cc, 0.0, 0.0f);
    model.addControllerPointBeats (cc, 1.0, 1.0f);
    model.setAutomationPointCurve (ccStart, 1.0f);
    auto poly = model.getOrCreateControllerLane (src, "keypress60");
    model.addControllerPointBeats (poly, 0.25, 0.75f);
    auto channelCc = model.getOrCreateControllerLane (
        src, ProjectModel::controllerParamRef ("cc74", 4));
    model.addControllerPointBeats (channelCc, 0.75, 0.5f);
    model.addClip (track, srcId, 0.0, 2.0, "riff");
    model.addTempoPoint (4.0, 90.0);
    model.addTimeSignaturePoint (4.0, 3, 4);

    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile ("dishsoap-miditest.mid");
    REQUIRE (midiexport::writeProject (model, tmp));

    juce::MidiFile mf;
    juce::FileInputStream in (tmp);
    REQUIRE (in.openedOk());
    REQUIRE (mf.readFrom (in));

    CHECK (mf.getNumTracks() == 2);          // meta track + the Keys track
    int tempos = 0, meters = 0;
    if (auto* seq = mf.getTrack (0))
        for (int i = 0; i < seq->getNumEvents(); ++i)
        {
            const auto& msg = seq->getEventPointer (i)->message;
            tempos += msg.isTempoMetaEvent() ? 1 : 0;
            meters += msg.isTimeSignatureMetaEvent() ? 1 : 0;
        }
    CHECK (tempos >= 2);
    CHECK (meters >= 2);

    int noteOns = 0, modEvents = 0;
    bool curvedMidpoint = false, polyPressure = false, channelController = false;
    if (auto* seq = mf.getTrack (1))
        for (int i = 0; i < seq->getNumEvents(); ++i)
        {
            const auto& event = *seq->getEventPointer (i);
            if (event.message.isNoteOn())
                ++noteOns;
            if (event.message.isController() && event.message.getControllerNumber() == 1)
            {
                ++modEvents;
                if (std::abs (event.message.getTimeStamp() / 960.0 - 0.5) < 1.0e-6)
                    curvedMidpoint = event.message.getControllerValue() < 32;
            }
            polyPressure = polyPressure || (event.message.isAftertouch()
                && event.message.getNoteNumber() == 60
                && event.message.getAfterTouchValue() == 95);
            channelController = channelController || (event.message.isController()
                && event.message.getChannel() == 4
                && event.message.getControllerNumber() == 74);
        }
    CHECK (noteOns == 3);
    CHECK (modEvents > 2);
    CHECK (curvedMidpoint);
    CHECK (polyPressure);
    CHECK (channelController);

    SECTION ("a project with no MIDI tracks exports nothing")
    {
        ProjectModel audioOnly;          // fresh project has an audio track only
        auto t2 = juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getChildFile ("dishsoap-miditest-empty.mid");
        CHECK (! midiexport::writeProject (audioOnly, t2));
    }

    tmp.deleteFile();
}

TEST_CASE ("MIDI export resolves fill, previous-note, and 1-in-N conditions")
{
    ProjectModel model;
    model.setBpm (120.0);
    auto track = model.addMidiTrack ("Conditional");
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    auto add = [&] (int pitch, double startQ, music::NoteCondition condition, int cycle = 2)
    {
        auto note = model.addNoteBeats (source, pitch, startQ, 0.1, 0.8f);
        model.setNoteCondition (note, condition, cycle);
    };
    add (60, 0.00, music::NoteCondition::always);
    add (61, 0.25, music::NoteCondition::previous);
    add (62, 0.50, music::NoteCondition::notPrevious);
    add (63, 0.75, music::NoteCondition::fill);
    add (64, 1.00, music::NoteCondition::notFill);
    add (65, 1.25, music::NoteCondition::oneIn, 3);
    auto clip = model.addClip (track, sourceId, 0.0, 6.0, "conditions");
    model.setClipLoopLengthSeconds (clip, 1.0); // six passes

    auto countsFor = [&] (bool fill)
    {
        model.setFillMode (fill);
        auto path = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-condition-export", ".mid");
        REQUIRE (midiexport::writeProject (model, path));
        juce::MidiFile midi;
        juce::FileInputStream input (path);
        REQUIRE (input.openedOk());
        REQUIRE (midi.readFrom (input));
        std::array<int, 128> counts {};
        if (const auto* sequence = midi.getTrack (1))
            for (int i = 0; i < sequence->getNumEvents(); ++i)
            {
                const auto& message = sequence->getEventPointer (i)->message;
                if (message.isNoteOn())
                    ++counts[(size_t) message.getNoteNumber()];
            }
        path.deleteFile();
        return counts;
    };

    const auto normal = countsFor (false);
    CHECK (normal[60] == 6);
    CHECK (normal[61] == 6);
    CHECK (normal[62] == 0);
    CHECK (normal[63] == 0);
    CHECK (normal[64] == 6);
    CHECK (normal[65] == 2);

    const auto fill = countsFor (true);
    CHECK (fill[63] == 6);
    CHECK (fill[64] == 0);
}

TEST_CASE ("MIDI export flattens drum variation chains")
{
    ProjectModel model;
    model.setBpm (120.0);
    auto track = model.addMidiTrack ("Drums");
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    model.addNote (source, 36, 0.0, 0.1, 0.9f);   // A: kick

    auto variationB = model.addDrumVariation (source, 0);
    REQUIRE (variationB.isValid());
    for (int i = ProjectModel::getNotes (variationB).getNumChildren(); --i >= 0;)
        model.removeNote (ProjectModel::getNotes (variationB).getChild (i));
    model.addNote (variationB, 38, 0.0, 0.1, 0.9f);   // B: snare

    auto clip = model.addClip (track, sourceId, 0.0, 4.0, "A-B");
    model.setClipLoopLengthSeconds (clip, 1.0);
    model.setDrumPatternChain (clip, { 0, 1 });

    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile ("dishsoap-pattern-chain.mid");
    REQUIRE (midiexport::writeProject (model, tmp));

    juce::MidiFile file;
    juce::FileInputStream input (tmp);
    REQUIRE (input.openedOk());
    REQUIRE (file.readFrom (input));
    REQUIRE (file.getNumTracks() == 2);

    std::vector<std::pair<int, double>> notes;
    if (auto* sequence = file.getTrack (1))
        for (int i = 0; i < sequence->getNumEvents(); ++i)
        {
            const auto& message = sequence->getEventPointer (i)->message;
            if (message.isNoteOn())
                notes.emplace_back (message.getNoteNumber(),
                                    message.getTimeStamp() / 960.0);
        }

    REQUIRE (notes.size() == 4);
    CHECK (notes[0] == std::pair<int, double> { 36, 0.0 });
    CHECK (notes[1] == std::pair<int, double> { 38, 2.0 });
    CHECK (notes[2] == std::pair<int, double> { 36, 4.0 });
    CHECK (notes[3] == std::pair<int, double> { 38, 6.0 });

    tmp.deleteFile();
}

TEST_CASE ("MIDI export matches drum-pad mute and solo playback",
           "[model][midi][export]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Drums");
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    model.addNoteBeats (source, 36, 0.0, 0.25, 0.9f);
    model.addNoteBeats (source, 38, 1.0, 0.25, 0.9f);
    model.addClip (track, sourceId, 0.0, 1.0, "Beat");

    const auto map = ProjectModel::getDrumMap (track);
    const auto kick = map.getChildWithProperty (ids::note, 36);
    const auto snare = map.getChildWithProperty (ids::note, 38);
    REQUIRE (kick.isValid());
    REQUIRE (snare.isValid());
    model.setPadMuted (kick, true);

    auto exportedPitches = [&]
    {
        const auto path = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("dishsoap-pad-state", ".mid");
        REQUIRE (midiexport::writeProject (model, path));
        juce::MidiFile midi;
        juce::FileInputStream input (path);
        REQUIRE (input.openedOk());
        REQUIRE (midi.readFrom (input));
        std::vector<int> pitches;
        if (const auto* sequence = midi.getTrack (1))
            for (int i = 0; i < sequence->getNumEvents(); ++i)
                if (const auto& message = sequence->getEventPointer (i)->message;
                    message.isNoteOn())
                    pitches.push_back (message.getNoteNumber());
        path.deleteFile();
        return pitches;
    };

    CHECK (exportedPitches() == std::vector<int> { 38 });
    model.setPadSoloed (kick, true);  // solo wins over its own mute
    CHECK (exportedPitches() == std::vector<int> { 36 });
}

TEST_CASE ("Arrangement time edits: insert and cut time across tracks")
{
    ProjectModel model;
    auto track = model.addAudioTrack ("A");
    auto srcId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/x.wav"));
    auto clips = track.getChildWithName (ids::Clips);

    SECTION ("insertTime shifts clips starting at/after the point")
    {
        auto a = model.addClip (track, srcId, 0.0, 2.0, "A");
        auto b = model.addClip (track, srcId, 4.0, 2.0, "B");
        model.insertTime (4.0, 3.0);
        CHECK (model.clipStartSeconds (a) == Approx (0.0));   // before: stays
        CHECK (model.clipStartSeconds (b) == Approx (7.0));   // after: +3
    }

    SECTION ("insertTime splits a clip straddling the point and moves its right half")
    {
        model.addClip (track, srcId, 3.0, 3.0, "S");          // [3, 6)
        model.insertTime (4.0, 2.0);
        REQUIRE (clips.getNumChildren() == 2);
        std::vector<double> starts;
        for (auto c : clips) starts.push_back (model.clipStartSeconds (c));
        std::sort (starts.begin(), starts.end());
        CHECK (starts[0] == Approx (3.0));                    // left half [3,1)
        CHECK (starts[1] == Approx (6.0));                    // right half moved 4→6
    }

    SECTION ("removeTime deletes the range and pulls later clips earlier")
    {
        auto a   = model.addClip (track, srcId, 0.0, 2.0, "A");   // [0,2)
        auto mid = model.addClip (track, srcId, 4.0, 2.0, "M");   // [4,6) inside [3,7)
        auto c   = model.addClip (track, srcId, 8.0, 2.0, "C");   // [8,10)
        model.removeTime (3.0, 7.0);                              // dur 4
        CHECK (clips.getNumChildren() == 2);                     // mid gone
        CHECK_FALSE (mid.getParent().isValid());
        CHECK (model.clipStartSeconds (a) == Approx (0.0));
        CHECK (model.clipStartSeconds (c) == Approx (4.0));      // 8 - 4
    }

    SECTION ("removeTime splits a clip straddling a boundary")
    {
        model.addClip (track, srcId, 2.0, 6.0, "wide");          // [2,8) straddles [4,6)
        model.removeTime (4.0, 6.0);                             // cut 2s from the middle
        // left [2,4) kept; middle [4,6) removed; right [6,8) -> pulled to [4,6)
        REQUIRE (clips.getNumChildren() == 2);
        std::vector<double> starts;
        for (auto cc : clips) starts.push_back (model.clipStartSeconds (cc));
        std::sort (starts.begin(), starts.end());
        CHECK (starts[0] == Approx (2.0));
        CHECK (starts[1] == Approx (4.0));
    }
}

TEST_CASE ("Arrangement time edits keep MIDI clips on beats across tempo changes",
           "[model][midi][tempo][persistence]")
{
    auto configure = [] (ProjectModel& model)
    {
        model.addTempoPoint (4.0, 60.0);
        model.addTempoPoint (8.0, 240.0);
        return model.addMidiTrack ("Tempo edits");
    };

    SECTION ("ripple delete closes the deleted clip's beat span")
    {
        ProjectModel model;
        auto track = configure (model);
        const auto sourceId = model.addMidiSource();
        auto removed = model.addClip (track, sourceId,
                                      model.beatsToSeconds (4.0),
                                      model.beatSpanToSeconds (4.0, 4.0), "removed");
        auto later = model.addClip (track, sourceId,
                                    model.beatsToSeconds (12.0),
                                    model.beatSpanToSeconds (12.0, 2.0), "later");
        model.rippleDeleteClip (removed);
        CHECK ((double) later[ids::start] == Approx (8.0));
    }

    SECTION ("insert time shifts later clips by the inserted beat span")
    {
        ProjectModel model;
        auto track = configure (model);
        const auto sourceId = model.addMidiSource();
        auto later = model.addClip (track, sourceId,
                                    model.beatsToSeconds (12.0),
                                    model.beatSpanToSeconds (12.0, 2.0), "later");
        const double at = model.beatsToSeconds (4.0);
        model.insertTime (at, model.beatSpanToSeconds (4.0, 4.0));
        CHECK ((double) later[ids::start] == Approx (16.0));
    }

    SECTION ("remove time shifts later clips by the removed beat span and persists")
    {
        ProjectModel model;
        auto track = configure (model);
        const auto sourceId = model.addMidiSource();
        auto later = model.addClip (track, sourceId,
                                    model.beatsToSeconds (12.0),
                                    model.beatSpanToSeconds (12.0, 2.0), "later");
        model.removeTime (model.beatsToSeconds (4.0), model.beatsToSeconds (8.0));
        CHECK ((double) later[ids::start] == Approx (8.0));

        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("dishsoap-tempo-time-edit", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel reopened;
        REQUIRE (reopened.loadFrom (file));
        const auto reopenedLater = reopened.getTrackById (track[ids::id].toString())
                                       .getChildWithName (ids::Clips)
                                       .getChildWithProperty (ids::id, later[ids::id]);
        REQUIRE (reopenedLater.isValid());
        CHECK ((double) reopenedLater[ids::start] == Approx (8.0));
        file.deleteFile();
    }
}

TEST_CASE ("Arrangement time edits carry MIDI-track automation and markers",
           "[model][midi][automation][tempo][persistence]")
{
    auto configure = [] (ProjectModel& model)
    {
        model.addTempoPoint (4.0, 60.0);
        model.addTempoPoint (8.0, 240.0);
        auto track = model.addMidiTrack ("Automated MIDI");
        auto lane = model.getOrCreateLane (track, juce::String ("gain"));
        model.addAutomationPoint (lane, model.beatsToSeconds (2.0), 0.2f);
        model.addAutomationPoint (lane, model.beatsToSeconds (6.0), 0.6f);
        model.addAutomationPoint (lane, model.beatsToSeconds (10.0), 1.0f);
        return track;
    };

    SECTION ("insert moves breakpoints and markers and expands crossing sections")
    {
        ProjectModel model;
        auto track = configure (model);
        auto marker = model.addMarker (model.beatsToSeconds (10.0), "Later");
        auto section = model.addSection (model.beatsToSeconds (2.0),
                                         model.beatSpanToSeconds (2.0, 10.0), "Song");
        model.insertTime (model.beatsToSeconds (4.0),
                          model.beatSpanToSeconds (4.0, 4.0));

        const auto lane = ProjectModel::getLane (track, juce::String ("gain"));
        REQUIRE (lane.getNumChildren() == 3);
        CHECK ((double) lane.getChild (0)[ids::time] == Approx (2.0));
        CHECK ((double) lane.getChild (1)[ids::time] == Approx (10.0));
        CHECK ((double) lane.getChild (2)[ids::time] == Approx (14.0));
        CHECK ((double) marker[ids::time] == Approx (14.0));
        CHECK ((double) section[ids::time] == Approx (2.0));
        CHECK ((double) section[ids::length] == Approx (14.0));
    }

    SECTION ("cut removes interior breakpoints and preserves the value at its join")
    {
        ProjectModel model;
        auto track = configure (model);
        auto marker = model.addMarker (model.beatsToSeconds (10.0), "Later");
        auto section = model.addSection (model.beatsToSeconds (2.0),
                                         model.beatSpanToSeconds (2.0, 10.0), "Song");
        model.removeTime (model.beatsToSeconds (4.0), model.beatsToSeconds (8.0));

        const auto lane = ProjectModel::getLane (track, juce::String ("gain"));
        REQUIRE (lane.getNumChildren() == 3);
        CHECK ((double) lane.getChild (0)[ids::time] == Approx (2.0));
        CHECK ((double) lane.getChild (1)[ids::time] == Approx (4.0));
        CHECK ((float) lane.getChild (1)[ids::value] == Approx (0.8f));
        CHECK ((double) lane.getChild (2)[ids::time] == Approx (6.0));
        CHECK ((double) marker[ids::time] == Approx (6.0));
        CHECK ((double) section[ids::time] == Approx (2.0));
        CHECK ((double) section[ids::length] == Approx (6.0));

        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("dishsoap-time-edit-events", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel reopened;
        REQUIRE (reopened.loadFrom (file));
        const auto reopenedTrack = reopened.getTrackById (track[ids::id].toString());
        const auto reopenedLane = ProjectModel::getLane (
            reopenedTrack, juce::String ("gain"));
        REQUIRE (reopenedLane.getNumChildren() == 3);
        CHECK ((double) reopenedLane.getChild (1)[ids::time] == Approx (4.0));
        CHECK ((float) reopenedLane.getChild (1)[ids::value] == Approx (0.8f));
        const auto reopenedMarker = reopened.markers().getChildWithProperty (
            ids::id, marker[ids::id]);
        const auto reopenedSection = reopened.markers().getChildWithProperty (
            ids::id, section[ids::id]);
        REQUIRE (reopenedMarker.isValid());
        REQUIRE (reopenedSection.isValid());
        CHECK ((double) reopenedMarker[ids::time] == Approx (6.0));
        CHECK ((double) reopenedSection[ids::length] == Approx (6.0));
        file.deleteFile();
    }
}

TEST_CASE ("Clip clipboard: copy/cut/paste across tracks")
{
    ProjectModel model;
    auto trackA = model.tracks().getChild (0);
    REQUIRE (trackA.isValid());
    auto trackB = model.addAudioTrack ("B");

    auto srcId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto a = model.addClip (trackA, srcId, 4.0, 2.0, "one");

    SECTION ("paste makes an INDEPENDENT copy of the source")
    {
        model.copyClipsToClipboard ({ a });
        CHECK (model.clipboardNumClips() == 1);

        auto pasted = model.pasteClipboard (trackA, 10.0);
        REQUIRE (pasted.size() == 1);
        CHECK (model.clipStartSeconds (pasted[0]) == Approx (10.0));
        CHECK (pasted[0][ids::contentRef].toString() != a[ids::contentRef].toString());
        CHECK (pasted[0][ids::id].toString() != a[ids::id].toString());
    }

    SECTION ("the clipboard survives deleting the original — that is what cut needs")
    {
        model.copyClipsToClipboard ({ a });
        model.removeClip (a);
        CHECK (model.clipboardHasClips());

        auto pasted = model.pasteClipboard (trackA, 1.0);
        REQUIRE (pasted.size() == 1);
        CHECK (model.clipStartSeconds (pasted[0]) == Approx (1.0));
    }

    SECTION ("multi-clip paste keeps relative time and relative track offsets")
    {
        auto b = model.addClip (trackA, srcId, 6.0, 2.0, "two");    // +2s after a
        auto c = model.addClip (trackB, srcId, 4.0, 2.0, "three");  // same time, next track

        model.copyClipsToClipboard ({ a, b, c });
        auto pasted = model.pasteClipboard (trackA, 20.0);
        REQUIRE (pasted.size() == 3);

        // a -> 20, b -> 22 (kept its +2), both on trackA; c -> 20 on trackB.
        CHECK (model.clipStartSeconds (pasted[0]) == Approx (20.0));
        CHECK (model.clipStartSeconds (pasted[1]) == Approx (22.0));
        CHECK (model.clipStartSeconds (pasted[2]) == Approx (20.0));
        CHECK (model.trackForClip (pasted[0]) == trackA);
        CHECK (model.trackForClip (pasted[1]) == trackA);
        CHECK (model.trackForClip (pasted[2]) == trackB);
    }

    SECTION ("an audio clip is not pasted onto a MIDI track")
    {
        auto midiTrack = model.addMidiTrack ("M");
        model.copyClipsToClipboard ({ a });
        CHECK (model.pasteClipboard (midiTrack, 0.0).isEmpty());
    }
}

TEST_CASE ("Clipboard keeps copied MIDI clones linked after save and reopen",
           "[model][midi][clipboard][persistence]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Linked phrases");
    const auto originalSourceId = model.addMidiSource();
    model.addNoteBeats (model.getSourceById (originalSourceId),
                        60, 0.0, 1.0, 0.8f);
    auto first = model.addClip (track, originalSourceId, 0.0, 2.0, "Phrase");
    auto linked = model.duplicateClipClone (first);

    model.copyClipsToClipboard ({ first, linked });
    auto pasted = model.pasteClipboard (track, 8.0);
    REQUIRE (pasted.size() == 2);
    const auto pastedSourceId = pasted[0][ids::contentRef].toString();
    CHECK (pastedSourceId != originalSourceId);
    CHECK (pasted[1][ids::contentRef].toString() == pastedSourceId);
    CHECK (model.sources().getNumChildren() == 2);

    // Editing either pasted clone edits their one shared fork, while the
    // original clone group remains independent.
    model.addNoteBeats (model.getSourceById (pastedSourceId),
                        67, 1.0, 0.5, 0.7f);
    CHECK (ProjectModel::getNotes (model.getSourceById (originalSourceId))
               .getNumChildren() == 1);
    CHECK (ProjectModel::getNotes (model.getSourceById (pasted[1][ids::contentRef]))
               .getNumChildren() == 2);

    const auto firstPastedId = pasted[0][ids::id].toString();
    const auto secondPastedId = pasted[1][ids::id].toString();
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-linked-clipboard", ".dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel reopened;
    REQUIRE (reopened.loadFrom (file));
    const auto reopenedTrack = reopened.getTrackById (track[ids::id].toString());
    const auto reopenedClips = reopenedTrack.getChildWithName (ids::Clips);
    const auto reopenedFirst = reopenedClips.getChildWithProperty (ids::id, firstPastedId);
    const auto reopenedSecond = reopenedClips.getChildWithProperty (ids::id, secondPastedId);
    REQUIRE (reopenedFirst.isValid());
    REQUIRE (reopenedSecond.isValid());
    CHECK (reopenedFirst[ids::contentRef].toString() == pastedSourceId);
    CHECK (reopenedSecond[ids::contentRef].toString() == pastedSourceId);
    CHECK (ProjectModel::getNotes (reopened.getSourceById (pastedSourceId))
               .getNumChildren() == 2);
    file.deleteFile();
}

TEST_CASE ("Clipboard preserves musical spacing across tempo regions",
           "[model][midi][clipboard][tempo][persistence]")
{
    ProjectModel model;
    model.addTempoPoint (4.0, 60.0);
    auto track = model.addMidiTrack ("Tempo clipboard");
    const auto sourceId = model.addMidiSource();
    auto first = model.addClip (track, sourceId,
                                model.beatsToSeconds (4.0),
                                model.beatSpanToSeconds (4.0, 2.0), "first");
    auto second = model.addClip (track, sourceId,
                                 model.beatsToSeconds (8.0),
                                 model.beatSpanToSeconds (8.0, 2.0), "second");

    model.copyClipsToClipboard ({ first, second });
    auto pasted = model.pasteClipboard (track, model.beatsToSeconds (0.0));
    REQUIRE (pasted.size() == 2);
    CHECK ((double) pasted[0][ids::start] == Approx (0.0));
    // The originals are four quarter notes apart. Their pasted copies remain
    // four quarter notes apart even though elapsed seconds differ by region.
    CHECK ((double) pasted[1][ids::start] == Approx (4.0));

    const auto pastedSecondId = pasted[1][ids::id].toString();
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-tempo-clipboard", ".dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel reopened;
    REQUIRE (reopened.loadFrom (file));
    const auto reopenedSecond = reopened.getTrackById (track[ids::id].toString())
                                    .getChildWithName (ids::Clips)
                                    .getChildWithProperty (ids::id, pastedSecondId);
    REQUIRE (reopenedSecond.isValid());
    CHECK ((double) reopenedSecond[ids::start] == Approx (4.0));
    file.deleteFile();
}

TEST_CASE ("Per-clip mute and colour")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    auto srcId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto clip  = model.addClip (track, srcId, 0.0, 2.0, "c");

    SECTION ("clips default to unmuted and to inheriting the track colour")
    {
        CHECK_FALSE (ProjectModel::getClipMuted (clip));
        CHECK_FALSE (ProjectModel::hasClipColour (clip));
    }

    SECTION ("mute and colour are undoable")
    {
        model.undo.beginNewTransaction ("mute");
        model.setClipMuted (clip, true);
        CHECK (ProjectModel::getClipMuted (clip));
        model.undo.undo();
        CHECK_FALSE (ProjectModel::getClipMuted (clip));

        model.undo.beginNewTransaction ("colour");
        model.setClipColourArgb (clip, 0xff4a7fd4);
        CHECK (ProjectModel::hasClipColour (clip));
        CHECK (ProjectModel::getClipColourArgb (clip) == 0xff4a7fd4);
        model.undo.undo();
        CHECK_FALSE (ProjectModel::hasClipColour (clip));
    }

    SECTION ("clearing the colour goes back to inheriting the track")
    {
        model.setClipColourArgb (clip, 0xffd2534f);
        model.clearClipColour (clip);
        CHECK_FALSE (ProjectModel::hasClipColour (clip));
    }

    SECTION ("copy/paste carries mute and colour to the new clip")
    {
        model.setClipMuted (clip, true);
        model.setClipColourArgb (clip, 0xff4f9d5d);

        model.copyClipsToClipboard ({ clip });
        auto pasted = model.pasteClipboard (track, 8.0);
        REQUIRE (pasted.size() == 1);
        CHECK (ProjectModel::getClipMuted (pasted[0]));
        CHECK (ProjectModel::getClipColourArgb (pasted[0]) == 0xff4f9d5d);
    }
}

TEST_CASE ("Track lane height is optional, clamped and undoable")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);

    SECTION ("absent height falls back to whatever the view asks for")
    {
        CHECK (ProjectModel::getTrackHeight (track, 64) == 64);
        CHECK (ProjectModel::getTrackHeight (track, 90) == 90);
    }

    SECTION ("a set height wins over the fallback")
    {
        model.setTrackHeight (track, 120);
        CHECK (ProjectModel::getTrackHeight (track, 64) == 120);
    }

    SECTION ("dragging past the limits clamps instead of collapsing the lane")
    {
        model.setTrackHeight (track, -500);
        CHECK (ProjectModel::getTrackHeight (track, 64) == ProjectModel::minTrackHeight);
        model.setTrackHeight (track, 99999);
        CHECK (ProjectModel::getTrackHeight (track, 64) == ProjectModel::maxTrackHeight);
    }

    SECTION ("undoable")
    {
        model.undo.beginNewTransaction ("h");
        model.setTrackHeight (track, 150);
        model.undo.undo();
        CHECK (ProjectModel::getTrackHeight (track, 64) == 64);
    }
}

TEST_CASE ("Clip content looping captures the clip length as the repeat unit")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    auto srcId = model.addAudioSource (juce::File ("/tmp/dishsoap-test/loop.wav"));
    auto clip  = model.addClip (track, srcId, 0.0, 2.0, "c");

    SECTION ("off by default")
    {
        CHECK_FALSE (ProjectModel::getClipLooping (clip));
        CHECK (model.clipLoopLengthSeconds (clip) == Approx (0.0));
    }

    SECTION ("enabling captures the CURRENT length, so stretching adds repeats")
    {
        model.setClipLoopEnabled (clip, true);
        CHECK (ProjectModel::getClipLooping (clip));
        CHECK (model.clipLoopLengthSeconds (clip) == Approx (2.0));

        // Making the clip longer must NOT change the repeat unit - that is what
        // turns extra length into extra repetitions.
        model.setClipLengthSeconds (clip, 8.0, nullptr);
        CHECK (model.clipLoopLengthSeconds (clip) == Approx (2.0));
        CHECK (model.clipLengthSeconds (clip) == Approx (8.0));
    }

    SECTION ("disabling removes it entirely")
    {
        model.setClipLoopEnabled (clip, true);
        model.setClipLoopEnabled (clip, false);
        CHECK_FALSE (ProjectModel::getClipLooping (clip));
        CHECK_FALSE (clip.hasProperty (ids::loopLength));
    }

    SECTION ("copy/paste carries looping")
    {
        model.setClipLoopEnabled (clip, true);
        model.copyClipsToClipboard ({ clip });
        auto pasted = model.pasteClipboard (track, 20.0);
        REQUIRE (pasted.size() == 1);
        CHECK (ProjectModel::getClipLooping (pasted[0]));
        CHECK (model.clipLoopLengthSeconds (pasted[0]) == Approx (2.0));
    }

    SECTION ("right-edge gesture crosses a visible threshold before looping")
    {
        CHECK_FALSE (music::rightEdgeDragCreatesLoop (2.0, 2.0, 0.02));
        CHECK_FALSE (music::rightEdgeDragCreatesLoop (2.0, 2.01, 0.02));
        CHECK (music::rightEdgeDragCreatesLoop (2.0, 2.5, 0.02));
        CHECK_FALSE (music::rightEdgeDragCreatesLoop (2.0, 1.5, 0.02));

        model.setClipLoopLengthSeconds (clip, 2.0);
        model.trimClip (clip, 0.0, 6.0, 0.0);
        CHECK (model.clipLoopLengthSeconds (clip) == Approx (2.0));
        CHECK (model.clipLengthSeconds (clip) == Approx (6.0));
    }
}

TEST_CASE ("Cross-track clip moves accept only compatible audio or MIDI lanes")
{
    ProjectModel model;
    auto audioA = model.tracks().getChild (0);
    auto audioB = model.addAudioTrack ("Audio B");
    auto midiA = model.addMidiTrack ("MIDI A");
    auto midiB = model.addMidiTrack ("MIDI B");
    auto bus = model.addBusTrack ("Bus");

    const auto audioSource = model.addAudioSource (juce::File ("/tmp/dishsoap-move.wav"));
    const auto midiSource = model.addMidiSource();
    auto audioClip = model.addClip (audioA, audioSource, 0.0, 1.0, "audio");
    auto midiClip = model.addClip (midiA, midiSource, 0.0, 1.0, "midi");

    SECTION ("MIDI lane hopping is allowed and undo restores the source lane")
    {
        model.undo.beginNewTransaction ("Move MIDI clip");
        REQUIRE (model.moveClipToTrack (midiClip, midiB));
        CHECK (model.trackForClip (midiClip) == midiB);
        REQUIRE (model.undo.undo());
        CHECK (model.trackForClip (midiClip) == midiA);
    }

    SECTION ("audio lane hopping still works")
    {
        REQUIRE (model.moveClipToTrack (audioClip, audioB));
        CHECK (model.trackForClip (audioClip) == audioB);
    }

    SECTION ("wrong content types and non-content tracks are rejected")
    {
        CHECK_FALSE (model.moveClipToTrack (midiClip, audioB));
        CHECK_FALSE (model.moveClipToTrack (audioClip, midiA));
        CHECK_FALSE (model.moveClipToTrack (audioClip, bus));
        CHECK (model.trackForClip (midiClip) == midiA);
        CHECK (model.trackForClip (audioClip) == audioA);
    }
}

TEST_CASE ("Slipping content preserves clip placement and clamps at source start")
{
    ProjectModel model;
    auto audioTrack = model.tracks().getChild (0);
    auto midiTrack = model.addMidiTrack ("MIDI");
    const auto audioSource = model.addAudioSource (juce::File ("/tmp/dishsoap-slip.wav"));
    const auto midiSource = model.addMidiSource();
    auto audioClip = model.addClip (audioTrack, audioSource, 3.0, 2.0, "audio");
    auto midiClip = model.addClip (midiTrack, midiSource, 7.0, 4.0, "midi");

    SECTION ("audio source window moves without changing clip bounds or lane")
    {
        model.undo.beginNewTransaction ("Slip audio");
        model.slipClipContent (audioClip, 1.25);
        CHECK (model.clipOffsetSeconds (audioClip) == Approx (1.25));
        CHECK (model.clipStartSeconds (audioClip) == Approx (3.0));
        CHECK (model.clipLengthSeconds (audioClip) == Approx (2.0));
        CHECK (model.trackForClip (audioClip) == audioTrack);

        REQUIRE (model.undo.undo());
        CHECK (model.clipOffsetSeconds (audioClip) == Approx (0.0));
    }

    SECTION ("negative offsets clamp to the source beginning")
    {
        model.slipClipContent (audioClip, 0.75);
        model.slipClipContent (audioClip, -12.0);
        CHECK (model.clipOffsetSeconds (audioClip) == Approx (0.0));
    }

    SECTION ("MIDI uses the same seconds-facing gesture without moving the clip")
    {
        model.slipClipContent (midiClip, 1.5);
        CHECK (model.clipOffsetSeconds (midiClip) == Approx (1.5));
        CHECK (model.clipStartSeconds (midiClip) == Approx (7.0));
        CHECK (model.clipLengthSeconds (midiClip) == Approx (4.0));
        CHECK (model.trackForClip (midiClip) == midiTrack);
    }

    SECTION ("MIDI timeline drags convert through the local tempo in beats")
    {
        model.addTempoPoint (4.0, 60.0);
        auto tempoClip = model.addClip (
            midiTrack, midiSource, model.beatsToSeconds (8.0),
            model.beatSpanToSeconds (8.0, 4.0), "tempo slip");
        // Source offsets use the song-start 120 BPM scale at the public API:
        // 2 seconds represents four source quarter notes.
        model.slipClipContent (tempoClip, 2.0);
        model.slipClipContentByTimelineDelta (
            tempoClip, 2.0, model.beatsToSeconds (8.0), 1.0);

        // One second at the clip's 60 BPM position is one quarter note, so the
        // source window moves from Q4 to Q3 (not Q2 as seconds subtraction did).
        CHECK ((double) tempoClip[ids::contentOffset] == Approx (3.0));
        CHECK ((double) tempoClip[ids::start] == Approx (8.0));
        CHECK ((double) tempoClip[ids::length] == Approx (4.0));

        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getNonexistentChildFile ("dishsoap-tempo-slip", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel reopened;
        REQUIRE (reopened.loadFrom (file));
        const auto reopenedClip = reopened.getTrackById (midiTrack[ids::id].toString())
                                      .getChildWithName (ids::Clips)
                                      .getChildWithProperty (ids::id, tempoClip[ids::id]);
        REQUIRE (reopenedClip.isValid());
        CHECK ((double) reopenedClip[ids::contentOffset] == Approx (3.0));
        file.deleteFile();
    }
}

TEST_CASE ("Rolling a shared clip boundary preserves the outer span and right content")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto source = model.addAudioSource (juce::File ("/tmp/dishsoap-roll.wav"));
    auto left = model.addClip (track, source, 2.0, 3.0, "left");
    auto right = model.addClip (track, source, 5.0, 4.0, "right");
    model.setClipOffsetSeconds (right, 1.0, nullptr);

    SECTION ("rolling right trims both sides and advances the right source window")
    {
        model.undo.beginNewTransaction ("Roll right");
        REQUIRE (model.rollClipBoundary (left, right, 6.0));
        CHECK (model.clipStartSeconds (left) == Approx (2.0));
        CHECK (model.clipLengthSeconds (left) == Approx (4.0));
        CHECK (model.clipStartSeconds (right) == Approx (6.0));
        CHECK (model.clipLengthSeconds (right) == Approx (3.0));
        CHECK (model.clipOffsetSeconds (right) == Approx (2.0));

        REQUIRE (model.undo.undo());
        CHECK (model.clipLengthSeconds (left) == Approx (3.0));
        CHECK (model.clipStartSeconds (right) == Approx (5.0));
        CHECK (model.clipLengthSeconds (right) == Approx (4.0));
        CHECK (model.clipOffsetSeconds (right) == Approx (1.0));
    }

    SECTION ("rolling left reveals earlier right-hand content")
    {
        REQUIRE (model.rollClipBoundary (left, right, 4.5));
        CHECK (model.clipLengthSeconds (left) == Approx (2.5));
        CHECK (model.clipStartSeconds (right) == Approx (4.5));
        CHECK (model.clipLengthSeconds (right) == Approx (4.5));
        CHECK (model.clipOffsetSeconds (right) == Approx (0.5));
    }

    SECTION ("source start and minimum clip lengths clamp the edit point")
    {
        REQUIRE (model.rollClipBoundary (left, right, -100.0));
        CHECK (model.clipStartSeconds (right) == Approx (4.0));
        CHECK (model.clipOffsetSeconds (right) == Approx (0.0));
        CHECK (model.clipStartSeconds (left) + model.clipLengthSeconds (left)
               == Approx (model.clipStartSeconds (right)));
        CHECK (model.clipStartSeconds (right) + model.clipLengthSeconds (right)
               == Approx (9.0));
    }

    SECTION ("clips without a shared edge are rejected without mutation")
    {
        auto gapped = model.addClip (track, source, 10.0, 1.0, "gapped");
        CHECK_FALSE (model.rollClipBoundary (left, gapped, 8.0));
        CHECK (model.clipLengthSeconds (left) == Approx (3.0));
        CHECK (model.clipStartSeconds (gapped) == Approx (10.0));
    }
}

TEST_CASE ("Rolling a MIDI boundary left uses the tempo before the edit point",
           "[model][midi][tempo][persistence]")
{
    ProjectModel model;
    model.addTempoPoint (2.0, 240.0);
    model.addTempoPoint (4.0, 60.0);
    auto track = model.addMidiTrack ("Tempo roll");
    const auto sourceId = model.addMidiSource();
    auto left = model.addClip (track, sourceId,
                               model.beatsToSeconds (0.0),
                               model.beatSpanToSeconds (0.0, 4.0), "left");
    auto right = model.addClip (track, sourceId,
                                model.beatsToSeconds (4.0),
                                model.beatSpanToSeconds (4.0, 4.0), "right");
    model.setClipOffsetSeconds (right, music::TempoMap (model.getBpm()).toSeconds (2.0),
                                nullptr);

    // Moving from Q4 back to Q2 crosses the preceding 240 BPM region. The
    // right Source must move back by two quarter notes, not by one quarter at
    // the 60 BPM tempo on the other side of the boundary.
    REQUIRE (model.rollClipBoundary (left, right, model.beatsToSeconds (2.0)));
    CHECK ((double) left[ids::length] == Approx (2.0));
    CHECK ((double) right[ids::start] == Approx (2.0));
    CHECK ((double) right[ids::contentOffset] == Approx (0.0));

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-tempo-roll", ".dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel reopened;
    REQUIRE (reopened.loadFrom (file));
    const auto reopenedRight = reopened.getTrackById (track[ids::id].toString())
                                   .getChildWithName (ids::Clips)
                                   .getChildWithProperty (ids::id, right[ids::id]);
    REQUIRE (reopenedRight.isValid());
    CHECK ((double) reopenedRight[ids::contentOffset] == Approx (0.0));
    file.deleteFile();
}

TEST_CASE ("Track input stage: trim is clamped, polarity is a plain toggle")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);

    CHECK (ProjectModel::getTrackTrimDb (track) == Approx (0.0f));
    CHECK_FALSE (ProjectModel::getTrackPolarity (track));

    model.setTrackTrimDb (track, 6.0f);
    CHECK (ProjectModel::getTrackTrimDb (track) == Approx (6.0f));
    model.setTrackTrimDb (track, 999.0f);
    CHECK (ProjectModel::getTrackTrimDb (track) == Approx (ProjectModel::maxTrimDb));
    model.setTrackTrimDb (track, -999.0f);
    CHECK (ProjectModel::getTrackTrimDb (track) == Approx (ProjectModel::minTrimDb));

    model.undo.beginNewTransaction ("pol");
    model.setTrackPolarity (track, true);
    CHECK (ProjectModel::getTrackPolarity (track));
    model.undo.undo();
    CHECK_FALSE (ProjectModel::getTrackPolarity (track));
}

TEST_CASE ("Quantize with strength, swing and humanize")
{
    using music::QuantizeOptions;
    const double step = 0.5;          // half-second grid
    const double late = 0.62;         // a note 0.12 s behind slot 1 (0.5)

    SECTION ("strength 1 snaps hard, 0 leaves it alone, 0.5 halves the error")
    {
        QuantizeOptions o;
        o.strength = 1.0;
        CHECK (music::quantizeTime (late, step, o, 0) == Approx (0.5));
        o.strength = 0.0;
        CHECK (music::quantizeTime (late, step, o, 0) == Approx (late));
        o.strength = 0.5;
        CHECK (music::quantizeTime (late, step, o, 0) == Approx (0.56));   // half of 0.12 removed
    }

    SECTION ("swing delays the off-beat slots only, never the down-beats")
    {
        QuantizeOptions o;
        o.swing = 1.0;                                   // full triplet shuffle
        // Slot 0 and slot 2 are down-beats: untouched.
        CHECK (music::quantizeTime (0.01, step, o, 0) == Approx (0.0));
        CHECK (music::quantizeTime (1.01, step, o, 0) == Approx (1.0));
        // Slot 1 and 3 are off-beats: pushed by step/3.
        CHECK (music::quantizeTime (0.51, step, o, 0) == Approx (0.5 + step / 3.0));
        CHECK (music::quantizeTime (1.49, step, o, 0) == Approx (1.5 + step / 3.0));
    }

    SECTION ("half swing is half the offset")
    {
        QuantizeOptions o;
        o.swing = 0.5;
        CHECK (music::quantizeTime (0.51, step, o, 0) == Approx (0.5 + step / 6.0));
    }

    SECTION ("humanize is deterministic, bounded, and differs per note")
    {
        QuantizeOptions o;
        o.humanizeSeconds = 0.02;
        o.seed = 7;

        const double a1 = music::quantizeTime (0.51, step, o, 0);
        const double a2 = music::quantizeTime (0.51, step, o, 0);
        CHECK (a1 == Approx (a2));                       // same input -> same answer

        const double b = music::quantizeTime (0.51, step, o, 1);
        CHECK (a1 != Approx (b));                        // different note -> different jitter

        // Bounded by the humanize amount around the grid line.
        for (int i = 0; i < 50; ++i)
        {
            const double t = music::quantizeTime (0.51, step, o, i);
            CHECK (t >= 0.5 - 0.02 - 1e-9);
            CHECK (t <= 0.5 + 0.02 + 1e-9);
        }
    }

    SECTION ("a different seed gives a different pattern")
    {
        QuantizeOptions a; a.humanizeSeconds = 0.02; a.seed = 1;
        QuantizeOptions b; b.humanizeSeconds = 0.02; b.seed = 2;
        CHECK (music::quantizeTime (0.51, step, a, 3) != Approx (music::quantizeTime (0.51, step, b, 3)));
    }

    SECTION ("never produces a negative time")
    {
        QuantizeOptions o; o.humanizeSeconds = 1.0; o.seed = 5;
        for (int i = 0; i < 50; ++i)
            CHECK (music::quantizeTime (0.0, step, o, i) >= 0.0);
    }

    SECTION ("the plain two-argument form still behaves as before")
    {
        CHECK (music::quantizeTime (late, step) == Approx (0.5));
    }
}

TEST_CASE ("Triplet and dotted grid divisors")
{
    const double bpm = 120.0;                     // one beat = 0.5 s
    const double straight16 = music::gridStepSeconds (bpm, 4.0);
    CHECK (straight16 == Approx (0.125));

    SECTION ("a triplet step is two thirds of the straight one")
    {
        const double d = music::gridDivisorFor (4.0, music::GridFlavour::triplet);
        CHECK (music::gridStepSeconds (bpm, d) == Approx (straight16 * 2.0 / 3.0));
        // Three triplet steps fill the same span as two straight ones.
        CHECK (3.0 * music::gridStepSeconds (bpm, d) == Approx (2.0 * straight16));
    }

    SECTION ("a dotted step is one and a half straight ones")
    {
        const double d = music::gridDivisorFor (4.0, music::GridFlavour::dotted);
        CHECK (music::gridStepSeconds (bpm, d) == Approx (straight16 * 1.5));
    }

    SECTION ("straight is unchanged")
    {
        CHECK (music::gridDivisorFor (4.0, music::GridFlavour::straight) == Approx (4.0));
    }

    SECTION ("a zero or negative divisor yields no grid rather than dividing by zero")
    {
        CHECK (music::gridStepSeconds (bpm, 0.0) == Approx (0.0));
        CHECK (music::gridStepSeconds (bpm, -1.0) == Approx (0.0));
        // And quantizing against no grid leaves the time alone.
        CHECK (music::quantizeTime (0.3333, 0.0) == Approx (0.3333));
    }
}

TEST_CASE ("Scale conform pulls a pitch to the nearest in-scale note")
{
    // C major (root 0, mode 1 = major in the editor's list).
    const int root = 0, major = 1;

    SECTION ("in-scale notes are left alone")
    {
        for (int n : { 60, 62, 64, 65, 67, 69, 71, 72 })   // C D E F G A B C
            CHECK (music::snapToScale (n, root, major) == n);
    }

    SECTION ("out-of-scale notes move to a neighbour, preferring downward")
    {
        CHECK (music::snapToScale (61, root, major) == 60);   // C# -> C
        CHECK (music::snapToScale (66, root, major) == 65);   // F# -> F
        CHECK (music::snapToScale (70, root, major) == 69);   // A# -> A
    }

    SECTION ("the result is always in the scale")
    {
        for (int n = 0; n <= 127; ++n)
            CHECK (music::isInScale (music::snapToScale (n, root, major), root, major));
    }

    SECTION ("conform is idempotent - running it twice changes nothing more")
    {
        for (int n = 0; n <= 127; ++n)
        {
            const int once = music::snapToScale (n, root, major);
            CHECK (music::snapToScale (once, root, major) == once);
        }
    }

    SECTION ("stays inside the MIDI range at the extremes")
    {
        for (int n = 0; n <= 127; ++n)
        {
            const int s = music::snapToScale (n, root, major);
            CHECK (s >= 0);
            CHECK (s <= 127);
        }
    }
}

TEST_CASE ("Drum pad mute and solo")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Drums");
    auto map   = ProjectModel::getDrumMap (track);
    REQUIRE (map.isValid());
    REQUIRE (map.getNumChildren() >= 3);

    auto padA = map.getChild (0);
    auto padB = map.getChild (1);
    const int noteA = padA[ids::note], noteB = padB[ids::note];

    SECTION ("everything is audible by default")
    {
        CHECK_FALSE (ProjectModel::anyPadSoloed (map));
        CHECK (ProjectModel::isPadAudible (map, noteA));
        CHECK (ProjectModel::isPadAudible (map, noteB));
    }

    SECTION ("muting silences only that pad")
    {
        model.setPadMuted (padA, true);
        CHECK_FALSE (ProjectModel::isPadAudible (map, noteA));
        CHECK (ProjectModel::isPadAudible (map, noteB));
    }

    SECTION ("solo wins over mute, exactly like the mixer")
    {
        model.setPadMuted (padA, true);
        model.setPadSoloed (padA, true);
        CHECK (ProjectModel::isPadAudible (map, noteA));    // soloed despite being muted
        CHECK_FALSE (ProjectModel::isPadAudible (map, noteB));
    }

    SECTION ("soloing one pad silences the others")
    {
        model.setPadSoloed (padB, true);
        CHECK_FALSE (ProjectModel::isPadAudible (map, noteA));
        CHECK (ProjectModel::isPadAudible (map, noteB));
    }

    SECTION ("a note with no pad in the map still plays")
    {
        // Muting is opt-in; a note we cannot even see in the grid must not
        // silently vanish.
        CHECK (ProjectModel::isPadAudible (map, 127));
        model.setPadMuted (padA, true);
        CHECK (ProjectModel::isPadAudible (map, 127));
    }

    SECTION ("undoable")
    {
        model.undo.beginNewTransaction ("m");
        model.setPadMuted (padA, true);
        model.undo.undo();
        CHECK (ProjectModel::isPadAudible (map, noteA));
    }
}

TEST_CASE ("Choke groups truncate the earlier hit")
{
    using music::TimedSpan;

    SECTION ("an overlapping hit is cut short at the next one")
    {
        std::vector<TimedSpan> spans { { 0.0, 1.0 }, { 0.25, 1.0 } };
        music::applyChoke (spans);
        CHECK (spans[0].length == Approx (0.25));   // cut where the next begins
        CHECK (spans[1].length == Approx (1.0));    // the last one rings on
    }

    SECTION ("a hit that already ends before the next is left alone")
    {
        std::vector<TimedSpan> spans { { 0.0, 0.1 }, { 0.5, 0.1 } };
        music::applyChoke (spans);
        CHECK (spans[0].length == Approx (0.1));
        CHECK (spans[1].length == Approx (0.1));
    }

    SECTION ("a chain of hits each cut by the following one")
    {
        std::vector<TimedSpan> spans { { 0.0, 5.0 }, { 1.0, 5.0 }, { 1.5, 5.0 }, { 4.0, 5.0 } };
        music::applyChoke (spans);
        CHECK (spans[0].length == Approx (1.0));
        CHECK (spans[1].length == Approx (0.5));
        CHECK (spans[2].length == Approx (2.5));
        CHECK (spans[3].length == Approx (5.0));
    }

    SECTION ("never truncates to nothing - a silent hit is worse than a choked one")
    {
        std::vector<TimedSpan> spans { { 0.0, 1.0 }, { 0.0, 1.0 } };   // same instant
        music::applyChoke (spans);
        CHECK (spans[0].length > 0.0);
    }

    SECTION ("empty and single-element inputs are safe")
    {
        std::vector<TimedSpan> none;
        music::applyChoke (none);
        CHECK (none.empty());

        std::vector<TimedSpan> one { { 0.0, 2.0 } };
        music::applyChoke (one);
        CHECK (one[0].length == Approx (2.0));
    }
}

TEST_CASE ("Choke group is stored per pad and clamped")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Drums");
    auto map   = ProjectModel::getDrumMap (track);
    auto pad   = map.getChild (0);

    CHECK (ProjectModel::getPadChokeGroup (pad) == 0);
    CHECK (ProjectModel::chokeGroupForNote (map, (int) pad[ids::note]) == 0);

    model.setPadChokeGroup (pad, 2);
    CHECK (ProjectModel::chokeGroupForNote (map, (int) pad[ids::note]) == 2);

    model.setPadChokeGroup (pad, 999);
    CHECK (ProjectModel::getPadChokeGroup (pad) == 8);
    model.setPadChokeGroup (pad, -5);
    CHECK (ProjectModel::getPadChokeGroup (pad) == 0);

    // A note with no pad in the map is in no group.
    CHECK (ProjectModel::chokeGroupForNote (map, 126) == 0);
}

TEST_CASE ("Drum pad add / remove / reorder")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Drums");
    auto map   = ProjectModel::getDrumMap (track);
    const int n0 = map.getNumChildren();
    REQUIRE (n0 >= 2);

    SECTION ("add appends a pad on a free note")
    {
        const int freeNote = ProjectModel::firstFreePadNote (map);
        auto pad = model.addPad (track, freeNote, "New pad");
        REQUIRE (pad.isValid());
        CHECK (map.getNumChildren() == n0 + 1);
        CHECK ((int) pad[ids::note] == freeNote);

        // The suggested note was genuinely unused before we added it.
        int matches = 0;
        for (auto p : map) if ((int) p[ids::note] == freeNote) ++matches;
        CHECK (matches == 1);
    }

    SECTION ("removing a pad KEEPS its notes - they just stop being shown")
    {
        auto pad = map.getChild (0);
        const int padNote = pad[ids::note];
        auto srcId = model.addMidiSource();
        auto src   = model.getSourceById (srcId);
        model.addNote (src, padNote, 0.0, 0.25, 0.8f);
        REQUIRE (ProjectModel::getNotes (src).getNumChildren() == 1);

        model.removePad (pad);
        CHECK (map.getNumChildren() == n0 - 1);
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 1);   // note survives
    }

    SECTION ("reorder moves a pad and is undoable")
    {
        const juce::String firstName = map.getChild (0)[ids::name].toString();
        model.undo.beginNewTransaction ("move");
        model.movePad (map, 0, 1);
        CHECK (map.getChild (1)[ids::name].toString() == firstName);
        model.undo.undo();
        CHECK (map.getChild (0)[ids::name].toString() == firstName);
    }

    SECTION ("out-of-range reorders are ignored rather than corrupting the map")
    {
        const juce::String firstName = map.getChild (0)[ids::name].toString();
        model.movePad (map, -1, 0);
        model.movePad (map, 0, 999);
        model.movePad (map, 0, 0);
        CHECK (map.getNumChildren() == n0);
        CHECK (map.getChild (0)[ids::name].toString() == firstName);
    }

    SECTION ("pad note and name are clamped / settable")
    {
        auto pad = map.getChild (0);
        model.setPadNote (pad, 999);
        CHECK ((int) pad[ids::note] == 127);
        model.setPadNote (pad, -4);
        CHECK ((int) pad[ids::note] == 0);
        model.setPadName (pad, "Rim");
        CHECK (pad[ids::name].toString() == "Rim");
    }
}

TEST_CASE ("Trimming a note's start keeps its end fixed")
{
    const double start = 1.0, len = 2.0;      // note spans [1.0, 3.0)
    const double end = start + len;

    auto endAfter = [&] (double delta)
    {
        const double s = music::trimStartTo (start, len, delta);
        return s + (end - s);                  // the caller's derived length
    };

    SECTION ("the end never moves, whatever the drag")
    {
        for (double d : { -5.0, -0.5, 0.0, 0.5, 1.5, 5.0 })
            CHECK (endAfter (d) == Approx (end));
    }

    SECTION ("dragging right shortens from the front")
    {
        CHECK (music::trimStartTo (start, len, 0.5) == Approx (1.5));
    }

    SECTION ("dragging left lengthens from the front")
    {
        CHECK (music::trimStartTo (start, len, -0.5) == Approx (0.5));
    }

    SECTION ("the start can never pass its own end")
    {
        const double s = music::trimStartTo (start, len, 99.0);
        CHECK (s < end);
        CHECK (end - s >= Approx (0.02));       // at least the minimum length
    }

    SECTION ("never goes negative")
    {
        CHECK (music::trimStartTo (start, len, -99.0) == Approx (0.0));
        CHECK (music::trimStartTo (0.0, 1.0, -99.0) == Approx (0.0));
    }
}

TEST_CASE ("Legato closes gaps and shortens overlaps")
{
    using music::TimedSpan;

    SECTION ("a detached line becomes joined")
    {
        std::vector<TimedSpan> spans { { 0.0, 0.1 }, { 1.0, 0.1 }, { 2.0, 0.1 } };
        music::applyLegato (spans);
        CHECK (spans[0].length == Approx (1.0));   // stretched to meet the next
        CHECK (spans[1].length == Approx (1.0));
        CHECK (spans[2].length == Approx (0.1));   // last note keeps its length
    }

    SECTION ("overlapping notes are pulled back, not only extended")
    {
        std::vector<TimedSpan> spans { { 0.0, 3.0 }, { 1.0, 3.0 } };
        music::applyLegato (spans);
        CHECK (spans[0].length == Approx (1.0));
    }

    SECTION ("simultaneous notes keep a minimum length rather than collapsing")
    {
        std::vector<TimedSpan> spans { { 0.0, 1.0 }, { 0.0, 1.0 } };
        music::applyLegato (spans);
        CHECK (spans[0].length >= 0.02);
    }
}

TEST_CASE ("Velocity shaping maths")
{
    SECTION ("ramp hits both ends exactly and is monotonic between them")
    {
        CHECK (music::rampAt (0, 5, 0.2, 1.0) == Approx (0.2));
        CHECK (music::rampAt (4, 5, 0.2, 1.0) == Approx (1.0));
        double prev = -1.0;
        for (int i = 0; i < 5; ++i)
        {
            const double v = music::rampAt (i, 5, 0.2, 1.0);
            CHECK (v > prev);
            prev = v;
        }
    }

    SECTION ("a single item takes the destination value, not a divide by zero")
    {
        CHECK (music::rampAt (0, 1, 0.2, 1.0) == Approx (1.0));
        CHECK (music::rampAt (0, 0, 0.2, 1.0) == Approx (1.0));
    }

    SECTION ("compress 0 flattens to the mean, 1 leaves values alone")
    {
        CHECK (music::compressToward (0.9, 0.5, 0.0) == Approx (0.5));
        CHECK (music::compressToward (0.1, 0.5, 0.0) == Approx (0.5));
        CHECK (music::compressToward (0.9, 0.5, 1.0) == Approx (0.9));
    }

    SECTION ("compress halves the distance at 0.5 and preserves ordering")
    {
        CHECK (music::compressToward (0.9, 0.5, 0.5) == Approx (0.7));
        CHECK (music::compressToward (0.1, 0.5, 0.5) == Approx (0.3));
        CHECK (music::compressToward (0.9, 0.5, 0.5) > music::compressToward (0.1, 0.5, 0.5));
    }
}

TEST_CASE ("Split and glue notes")
{
    ProjectModel model;
    auto srcId = model.addMidiSource();
    auto src   = model.getSourceById (srcId);
    REQUIRE (src.isValid());

    SECTION ("split inside a note yields two halves that sum to the original")
    {
        auto n = model.addNote (src, 60, 1.0, 2.0, 0.75f);
        auto right = model.splitNote (n, 1.5);
        REQUIRE (right.isValid());

        CHECK (model.noteStartSeconds (n) == Approx (1.0));
        CHECK (model.noteLengthSeconds (n) == Approx (0.5));
        CHECK (model.noteStartSeconds (right) == Approx (1.5));
        CHECK (model.noteLengthSeconds (right) == Approx (1.5));
        CHECK ((int) right[ids::note] == 60);
        CHECK ((float) right[ids::velocity] == Approx (0.75f));
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 2);
    }

    SECTION ("split at or outside the edges does nothing")
    {
        auto n = model.addNote (src, 60, 1.0, 2.0, 0.75f);
        CHECK_FALSE (model.splitNote (n, 1.0).isValid());    // at the start
        CHECK_FALSE (model.splitNote (n, 3.0).isValid());    // at the end
        CHECK_FALSE (model.splitNote (n, 0.5).isValid());    // before
        CHECK_FALSE (model.splitNote (n, 5.0).isValid());    // after
        CHECK (model.noteLengthSeconds (n) == Approx (2.0)); // untouched
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 1);
    }

    SECTION ("split is undoable back to one note")
    {
        auto n = model.addNote (src, 60, 0.0, 1.0, 0.5f);
        model.undo.beginNewTransaction ("split");
        model.splitNote (n, 0.25);
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 2);
        model.undo.undo();
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 1);
        CHECK (model.noteLengthSeconds (n) == Approx (1.0));
    }

    SECTION ("glue merges same-pitch notes across gaps; the earliest survives")
    {
        auto a = model.addNote (src, 60, 0.0, 0.5, 0.9f);
        auto b = model.addNote (src, 60, 2.0, 0.5, 0.3f);
        auto c = model.addNote (src, 64, 1.0, 0.5, 0.6f);   // different pitch

        model.glueNotes ({ a, b, c });

        CHECK (ProjectModel::getNotes (src).getNumChildren() == 2);
        CHECK (model.noteStartSeconds (a) == Approx (0.0));
        CHECK (model.noteLengthSeconds (a) == Approx (2.5));   // spans to b's end
        CHECK ((float) a[ids::velocity] == Approx (0.9f));      // earliest wins
        CHECK (model.noteLengthSeconds (c) == Approx (0.5));    // lone pitch untouched
        CHECK_FALSE (b.getParent().isValid());                  // merged away
    }

    SECTION ("glue keeps the longest end even when a middle note reaches past a later one")
    {
        auto a = model.addNote (src, 60, 0.0, 5.0, 0.5f);   // long: ends at 5
        auto b = model.addNote (src, 60, 1.0, 0.5, 0.5f);   // inside a
        model.glueNotes ({ a, b });
        CHECK (model.noteLengthSeconds (a) == Approx (5.0));  // NOT truncated to b's end
    }

    SECTION ("glue never combines same-pitch notes owned by different Sources")
    {
        auto other = model.getSourceById (model.addMidiSource());
        auto a = model.addNote (src,   60, 0.0, 0.5, 0.8f);
        auto b = model.addNote (other, 60, 2.0, 0.5, 0.6f);

        model.glueNotes ({ a, b });

        CHECK (ProjectModel::getNotes (src).getNumChildren() == 1);
        CHECK (ProjectModel::getNotes (other).getNumChildren() == 1);
        CHECK (model.noteLengthSeconds (a) == Approx (0.5));
        CHECK (model.noteLengthSeconds (b) == Approx (0.5));
    }

    SECTION ("glue keeps same-pitch notes on different MIDI channels distinct")
    {
        auto a = model.addNote (src, 60, 0.0, 0.5, 0.8f);
        auto b = model.addNote (src, 60, 2.0, 0.5, 0.6f);
        model.setNoteChannel (a, 2);
        model.setNoteChannel (b, 3);

        model.glueNotes ({ a, b });

        CHECK (ProjectModel::getNotes (src).getNumChildren() == 2);
        CHECK (model.noteLengthSeconds (a) == Approx (0.5));
        CHECK (model.noteLengthSeconds (b) == Approx (0.5));
    }
}

TEST_CASE ("Punch clearing for replace-mode recording")
{
    ProjectModel model;
    auto srcId = model.addMidiSource();
    auto src   = model.getSourceById (srcId);

    SECTION ("notes starting inside the range are removed, outside untouched")
    {
        model.addNote (src, 60, 0.0, 0.5, 0.8f);   // before
        auto in1 = model.addNote (src, 62, 1.0, 0.5, 0.8f);   // inside
        auto in2 = model.addNote (src, 64, 1.9, 0.5, 0.8f);   // inside (sustains past end)
        model.addNote (src, 65, 3.0, 0.5, 0.8f);   // after

        model.clearNotesInRange (src, 1.0, 2.0);
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 2);
        CHECK_FALSE (in1.getParent().isValid());
        CHECK_FALSE (in2.getParent().isValid());
    }

    SECTION ("a note sustaining INTO the range is truncated at the punch-in, not deleted")
    {
        auto held = model.addNote (src, 60, 0.5, 2.0, 0.8f);   // spans [0.5, 2.5)
        model.clearNotesInRange (src, 1.0, 2.0);
        CHECK (held.getParent().isValid());
        CHECK (model.noteStartSeconds (held) == Approx (0.5));
        CHECK (model.noteLengthSeconds (held) == Approx (0.5));   // now ends at 1.0
    }

    SECTION ("a note ending exactly at the range start is untouched")
    {
        auto n = model.addNote (src, 60, 0.5, 0.5, 0.8f);      // ends at 1.0
        model.clearNotesInRange (src, 1.0, 2.0);
        CHECK (model.noteLengthSeconds (n) == Approx (0.5));
    }

    SECTION ("an empty or inverted range clears nothing")
    {
        model.addNote (src, 60, 1.0, 0.5, 0.8f);
        model.clearNotesInRange (src, 2.0, 2.0);
        model.clearNotesInRange (src, 3.0, 1.0);
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 1);
    }

    SECTION ("lane points inside the range go, outside stay; other lanes untouched")
    {
        auto laneA = model.getOrCreateControllerLane (src, "cc1");
        auto laneB = model.getOrCreateControllerLane (src, "cc74");
        model.addAutomationPoint (laneA, 0.5, 0.2f);
        model.addAutomationPoint (laneA, 1.5, 0.5f);   // inside
        model.addAutomationPoint (laneA, 2.5, 0.8f);
        model.addAutomationPoint (laneB, 1.5, 0.9f);   // inside, but lane B is not cleared

        model.clearLanePointsInRange (laneA, 1.0, 2.0);
        CHECK (laneA.getNumChildren() == 2);
        CHECK (laneB.getNumChildren() == 1);
    }

    SECTION ("undo restores everything the punch removed")
    {
        model.addNote (src, 60, 1.0, 0.5, 0.8f);
        model.addNote (src, 62, 1.2, 0.5, 0.8f);
        model.undo.beginNewTransaction ("punch");
        model.clearNotesInRange (src, 0.0, 5.0);
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 0);
        model.undo.undo();
        CHECK (ProjectModel::getNotes (src).getNumChildren() == 2);
    }
}

TEST_CASE ("Recorded MIDI take pairing preserves retriggers and controller extent",
           "[model][midi][recording]")
{
    struct Event
    {
        double time;
        juce::MidiMessage msg;
        juce::int64 captureSample = 0;
    };

    SECTION ("a same-key retrigger closes the old voice instead of losing it")
    {
        const std::vector<Event> events {
            { 10.0, juce::MidiMessage::noteOn  (1, 60, 0.7f) },
            { 10.4, juce::MidiMessage::noteOn  (1, 60, 0.9f) },
            { 11.0, juce::MidiMessage::noteOff (1, 60) }
        };
        const auto take = midi_take::build (events.begin(), events.end(), 10.0, 11.0);
        REQUIRE (take.notes.size() == 2);
        CHECK (take.notes[0].start == Approx (0.0));
        CHECK (take.notes[0].length == Approx (0.4));
        CHECK (take.notes[0].velocity == Approx (0.7f).margin (1.0f / 127.0f));
        CHECK (take.notes[1].start == Approx (0.4));
        CHECK (take.notes[1].length == Approx (0.6));
        CHECK (take.notes[1].velocity == Approx (0.9f).margin (1.0f / 127.0f));
        CHECK (take.contentEnd == Approx (1.0));
    }

    SECTION ("the same pitch held on separate channels remains independent")
    {
        const std::vector<Event> events {
            { 2.0, juce::MidiMessage::noteOn  (2, 64, 0.6f) },
            { 2.1, juce::MidiMessage::noteOn  (3, 64, 0.8f) },
            { 2.5, juce::MidiMessage::noteOff (2, 64) },
            { 2.8, juce::MidiMessage::noteOff (3, 64) }
        };
        const auto take = midi_take::build (events.begin(), events.end(), 2.0, 3.0);
        REQUIRE (take.notes.size() == 2);
        CHECK (take.notes[0].channel == 2);
        CHECK (take.notes[0].length == Approx (0.5));
        CHECK (take.notes[1].channel == 3);
        CHECK (take.notes[1].length == Approx (0.7));
    }

    SECTION ("controller-only capture reaches its last event")
    {
        const std::vector<Event> events {
            { 4.25, juce::MidiMessage::controllerEvent (1, 1, 32) },
            { 6.0,  juce::MidiMessage::controllerEvent (1, 1, 96) }
        };
        const auto take = midi_take::build (events.begin(), events.end(), 4.0, 6.5);
        REQUIRE (take.notes.empty());
        REQUIRE (take.points.size() == 2);
        CHECK (take.points[0].time == Approx (0.25));
        CHECK (take.points[1].time == Approx (2.0));
        CHECK (take.points[1].paramRef == "cc1");
        CHECK (take.contentEnd == Approx (2.0001));
    }

    SECTION ("loop passes retain their separate timeline windows")
    {
        const std::vector<Event> events {
            { 2.75, juce::MidiMessage::noteOn  (1, 60, 0.8f) },
            { 3.50, juce::MidiMessage::noteOff (1, 60) },
            { 0.25, juce::MidiMessage::noteOn  (1, 64, 0.8f) },
            { 0.75, juce::MidiMessage::noteOff (1, 64) }
        };
        const auto split = midi_take::passes (events, 2.5, 1.0, true, 0.0, 4.0);
        REQUIRE (split.size() == 2);
        CHECK (split[0].begin == 0);
        CHECK (split[0].end == 2);
        CHECK (split[0].timelineStart == Approx (2.5));
        CHECK (split[0].timelineEnd == Approx (4.0));
        CHECK (split[1].begin == 2);
        CHECK (split[1].end == 4);
        CHECK (split[1].timelineStart == Approx (0.0));
        CHECK (split[1].timelineEnd == Approx (1.0));

        const auto unsplit = midi_take::passes (
            events, 2.5, 1.0, false, 0.0, 4.0);
        REQUIRE (unsplit.size() == 1);
        CHECK (unsplit[0].begin == 0);
        CHECK (unsplit[0].end == events.size());
    }

    SECTION ("short loops still split when the playhead wraps")
    {
        const std::vector<Event> events {
            { 0.19, juce::MidiMessage::noteOn  (1, 60, 0.8f) },
            { 0.02, juce::MidiMessage::noteOff (1, 60) }
        };
        const auto split = midi_take::passes (events, 0.18, 0.03, true, 0.0, 0.2);
        REQUIRE (split.size() == 2);
        CHECK (split[0].timelineEnd == Approx (0.2));
        CHECK (split[1].timelineStart == Approx (0.0));
    }

    SECTION ("audio loop markers expose an empty first MIDI pass")
    {
        const std::vector<Event> events {
            { 0.25, juce::MidiMessage::noteOn  (1, 67, 0.8f), 120 },
            { 0.50, juce::MidiMessage::noteOff (1, 67),       140 }
        };
        const std::vector<juce::int64> boundaries { 100 };
        const auto split = midi_take::passes (
            events, 2.5, 0.75, true, 0.0, 4.0, boundaries);
        REQUIRE (split.size() == 2);
        CHECK (split[0].begin == 0);
        CHECK (split[0].end == 0);
        CHECK (split[0].timelineStart == Approx (2.5));
        CHECK (split[0].timelineEnd == Approx (4.0));
        CHECK (split[1].begin == 0);
        CHECK (split[1].end == 2);
        CHECK (split[1].timelineStart == Approx (0.0));
        CHECK (split[1].timelineEnd == Approx (0.75));
    }

    SECTION ("a held note continues from the start of the next loop pass")
    {
        const std::vector<Event> events {
            { 3.50, juce::MidiMessage::noteOn  (3, 60, 0.7f),  50 },
            { 0.50, juce::MidiMessage::noteOff (3, 60),       120 }
        };
        const std::vector<juce::int64> boundaries { 100 };
        const auto split = midi_take::passes (
            events, 2.5, 0.75, true, 0.0, 4.0, boundaries);
        REQUIRE (split.size() == 2);

        std::vector<midi_take::ActiveNote> carried;
        const auto first = midi_take::build (
            events.begin() + (long) split[0].begin,
            events.begin() + (long) split[0].end,
            split[0].timelineStart, split[0].timelineEnd, {}, &carried);
        REQUIRE (first.notes.size() == 1);
        CHECK (first.notes[0].start == Approx (1.0));
        CHECK (first.notes[0].length == Approx (0.5));
        REQUIRE (carried.size() == 1);
        CHECK (carried[0].channel == 3);

        std::vector<midi_take::ActiveNote> stillHeld;
        const auto second = midi_take::build (
            events.begin() + (long) split[1].begin,
            events.begin() + (long) split[1].end,
            split[1].timelineStart, split[1].timelineEnd, carried, &stillHeld);
        REQUIRE (second.notes.size() == 1);
        CHECK (second.notes[0].start == Approx (0.0));
        CHECK (second.notes[0].length == Approx (0.5));
        CHECK (second.notes[0].channel == 3);
        CHECK (stillHeld.empty());
    }

    SECTION ("step-chord tracking ignores duplicate transitions and owns channels")
    {
        midi_take::StepChordState chord;
        CHECK (chord.empty());
        CHECK (chord.press (2, 60));
        CHECK_FALSE (chord.empty());
        CHECK_FALSE (chord.press (2, 60));
        CHECK (chord.press (3, 60));
        CHECK_FALSE (chord.release (2, 60));
        CHECK_FALSE (chord.release (2, 60));
        CHECK (chord.release (3, 60));
        CHECK (chord.empty());
    }
}

TEST_CASE ("Groove templates: extract feel, then quantize onto it")
{
    const double step = 0.25;   // 16ths at 120bpm
    music::QuantizeOptions hard;   // strength 1, no swing/humanize

    SECTION ("a straight performance extracts a flat groove")
    {
        const std::vector<double> times { 0.0, 0.25, 0.5, 0.75 };
        auto g = music::extractGroove (times, step, 4);
        REQUIRE (g.valid());
        for (double o : g.offsets)
            CHECK (o == Approx (0.0).margin (1e-9));
    }

    SECTION ("a shuffle extracts late off-beats and leaves down-beats alone")
    {
        // Off-beats played 30% of a step late.
        const std::vector<double> times {
            0.0, 0.25 + 0.075, 0.5, 0.75 + 0.075,
            1.0, 1.25 + 0.075, 1.5, 1.75 + 0.075 };
        auto g = music::extractGroove (times, step, 4);
        REQUIRE (g.valid());
        CHECK (g.offsets[0] == Approx (0.0).margin (1e-9));
        CHECK (g.offsets[1] == Approx (0.3).margin (1e-6));
        CHECK (g.offsets[2] == Approx (0.0).margin (1e-9));
        CHECK (g.offsets[3] == Approx (0.3).margin (1e-6));
    }

    SECTION ("applying an extracted groove reproduces the source timing")
    {
        const std::vector<double> src { 0.0, 0.25 + 0.05, 0.5 - 0.02, 0.75 + 0.05 };
        auto g = music::extractGroove (src, step, 4);
        // Sloppy copies of the same pattern land back on the learned feel.
        for (int i = 0; i < 4; ++i)
        {
            const double messy = i * step + (i % 2 ? 0.02 : -0.03);
            const double out = music::quantizeTime (messy, step, g, hard, i);
            CHECK (out == Approx (src[(size_t) i]).margin (1e-6));
        }
    }

    SECTION ("slots nobody played stay on the grid")
    {
        const std::vector<double> times { 0.0, 0.5 };   // only slots 0 and 2
        auto g = music::extractGroove (times, step, 4);
        CHECK (g.offsets[1] == Approx (0.0));
        CHECK (g.offsets[3] == Approx (0.0));
    }

    SECTION ("an outlier cannot fold a slot past its neighbour")
    {
        const std::vector<double> times { 0.25 + 5.0 };   // absurdly late
        auto g = music::extractGroove (times, step, 4);
        for (double o : g.offsets)
        {
            CHECK (o >= -0.5);
            CHECK (o <= 0.5);
        }
    }

    SECTION ("strength applies to a groove target the same as to the grid")
    {
        music::GrooveTemplate g; g.cycle = 2; g.offsets = { 0.0, 0.4 };
        music::QuantizeOptions half; half.strength = 0.5;
        // A note exactly on slot 1 should move HALF way to the groove target.
        const double out = music::quantizeTime (step, step, g, half, 0);
        CHECK (out == Approx (step + 0.4 * step * 0.5));
    }

    SECTION ("an invalid groove falls back to plain quantize")
    {
        music::GrooveTemplate none;
        CHECK (music::quantizeTime (0.26, step, none, hard, 0) == Approx (0.25));
    }

    SECTION ("negative times are handled without a negative slot index")
    {
        auto g = music::extractGroove ({ -0.24, 0.26 }, step, 4);
        CHECK (g.valid());
        CHECK (music::quantizeTime (-0.24, step, g, hard, 0) >= 0.0);
    }
}

TEST_CASE ("Project groove templates persist normalized timing and grid metadata")
{
    ProjectModel model;
    music::GrooveTemplate feel;
    feel.cycle = 4;
    feel.offsets = { 0.0, 0.28, -0.06, 0.31 };

    auto first = model.addGrooveTemplate ("Loose break", 0.25, feel);
    REQUIRE (first.isValid());
    CHECK (model.grooves().getNumChildren() == 1);
    CHECK (first[ids::name].toString() == "Loose break");
    CHECK (ProjectModel::grooveStepBeats (first) == Approx (0.25));
    const auto restored = ProjectModel::grooveTemplate (first);
    REQUIRE (restored.valid());
    CHECK (restored.cycle == 4);
    CHECK (restored.offsets == feel.offsets);

    auto second = model.addGrooveTemplate ("Loose break", 0.5, feel);
    REQUIRE (second.isValid());
    CHECK (second[ids::name].toString() == "Loose break 2");
    CHECK (ProjectModel::grooveStepBeats (second) == Approx (0.5));

    model.removeGrooveTemplate (first);
    CHECK (model.grooves().getNumChildren() == 1);
    REQUIRE (model.undo.undo());
    CHECK (model.grooves().getNumChildren() == 2);

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-grooves", ".dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    REQUIRE (loaded.grooves().getNumChildren() == 2);
    auto loadedFirst = loaded.grooves().getChild (0);
    CHECK (loadedFirst[ids::name].toString() == "Loose break");
    CHECK (ProjectModel::grooveTemplate (loadedFirst).offsets == feel.offsets);
    file.deleteFile();
}

TEST_CASE ("Note probability and ratchets", "[model][midi]")
{
    ProjectModel model;
    auto srcId = model.addMidiSource();
    auto src   = model.getSourceById (srcId);
    auto note  = model.addNote (src, 60, 0.0, 0.5, 0.8f);

    SECTION ("defaults are the plain, pre-feature behaviour")
    {
        // An untouched note has neither property, so old projects and every
        // note anyone has already drawn keep playing exactly as before.
        REQUIRE (! note.hasProperty (ids::probability));
        REQUIRE (! note.hasProperty (ids::ratchet));
        REQUIRE (ProjectModel::getNoteProbability (note) == Approx (1.0));
        REQUIRE (ProjectModel::getNoteRatchet (note) == 1);
    }

    SECTION ("setters clamp to their legal range")
    {
        model.setNoteProbability (note, 1.7);
        REQUIRE (ProjectModel::getNoteProbability (note) == Approx (1.0));
        model.setNoteProbability (note, -0.4);
        REQUIRE (ProjectModel::getNoteProbability (note) == Approx (0.0));
        model.setNoteProbability (note, 0.35);
        REQUIRE (ProjectModel::getNoteProbability (note) == Approx (0.35));

        model.setNoteRatchet (note, 0);
        REQUIRE (ProjectModel::getNoteRatchet (note) == 1);
        model.setNoteRatchet (note, 99);
        REQUIRE (ProjectModel::getNoteRatchet (note) == 8);
        model.setNoteRatchet (note, 4);
        REQUIRE (ProjectModel::getNoteRatchet (note) == 4);
    }

    SECTION ("both edits are undoable")
    {
        model.undo.beginNewTransaction ("prob");
        model.setNoteProbability (note, 0.5);
        model.setNoteRatchet (note, 3);
        REQUIRE (model.undo.undo());
        REQUIRE (ProjectModel::getNoteProbability (note) == Approx (1.0));
        REQUIRE (ProjectModel::getNoteRatchet (note) == 1);
    }
}

TEST_CASE ("Conditional MIDI notes are deterministic, undoable, and persistent",
           "[model][midi][conditions]")
{
    ProjectModel model;
    auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    auto note = model.addNoteBeats (source, 60, 0.0, 0.25, 0.8f);

    CHECK (ProjectModel::getNoteCondition (note) == music::NoteCondition::always);
    CHECK (ProjectModel::getNoteConditionCycle (note) == 2);
    CHECK_FALSE (model.getFillMode());

    model.undo.beginNewTransaction ("condition");
    model.setNoteCondition (note, music::NoteCondition::oneIn, 99);
    model.setFillMode (true);
    CHECK (ProjectModel::getNoteCondition (note) == music::NoteCondition::oneIn);
    CHECK (ProjectModel::getNoteConditionCycle (note) == 8);
    CHECK (model.getFillMode());
    REQUIRE (model.undo.undo());
    CHECK (ProjectModel::getNoteCondition (note) == music::NoteCondition::always);
    CHECK_FALSE (model.getFillMode());

    model.setNoteCondition (note, music::NoteCondition::notPrevious);
    auto duplicate = model.duplicateNote (source, note, 0.5);
    CHECK (ProjectModel::getNoteCondition (duplicate) == music::NoteCondition::notPrevious);

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-conditions", ".dishsoap");
    model.setFillMode (true);
    REQUIRE (model.saveTo (file));
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    CHECK (loaded.getFillMode());
    CHECK (ProjectModel::getNoteCondition (
        ProjectModel::getNotes (loaded.getSourceById (sourceId)).getChild (0))
        == music::NoteCondition::notPrevious);
    file.deleteFile();
}

TEST_CASE ("Conditional MIDI trigger math", "[model][math][conditions]")
{
    using C = music::NoteCondition;
    CHECK (music::conditionAllows (C::always, 2, 99, false, false));
    CHECK_FALSE (music::conditionAllows (C::fill, 2, 0, false, false));
    CHECK (music::conditionAllows (C::fill, 2, 0, true, false));
    CHECK (music::conditionAllows (C::notFill, 2, 0, false, false));
    CHECK_FALSE (music::conditionAllows (C::notFill, 2, 0, true, false));
    CHECK (music::conditionAllows (C::previous, 2, 0, false, true));
    CHECK_FALSE (music::conditionAllows (C::previous, 2, 0, false, false));
    CHECK (music::conditionAllows (C::notPrevious, 2, 0, false, false));
    CHECK_FALSE (music::conditionAllows (C::notPrevious, 2, 0, false, true));
    for (int pass = 0; pass < 12; ++pass)
        CHECK (music::conditionAllows (C::oneIn, 3, pass, false, false)
               == (pass % 3 == 0));
}

TEST_CASE ("noteFires decides deterministically", "[model][math]")
{
    SECTION ("the boundaries are absolute, never a coin flip")
    {
        for (int i = 0; i < 40; ++i)
        {
            REQUIRE (music::noteFires (music::kProbabilitySeed, i, i % 4, 1.0));
            REQUIRE (! music::noteFires (music::kProbabilitySeed, i, i % 4, 0.0));
        }
    }

    SECTION ("asking twice gives the same answer")
    {
        // The whole point of rolling deterministically: playing a part twice
        // without editing it must sound the same both times.
        for (int i = 0; i < 40; ++i)
            REQUIRE (music::noteFires (music::kProbabilitySeed, i, 0, 0.5)
                     == music::noteFires (music::kProbabilitySeed, i, 0, 0.5));
    }

    SECTION ("different repetitions of a loop roll differently")
    {
        // A 50% hat should vary ACROSS a looping clip's passes - if every
        // repetition agreed, probability would just be a mute switch.
        int agreements = 0;
        for (int i = 0; i < 60; ++i)
            if (music::noteFires (music::kProbabilitySeed, i, 0, 0.5)
                == music::noteFires (music::kProbabilitySeed, i, 1, 0.5))
                ++agreements;
        REQUIRE (agreements < 55);
    }

    SECTION ("the hit rate tracks the probability")
    {
        auto rate = [] (double p)
        {
            int hits = 0;
            for (int i = 0; i < 2000; ++i)
                if (music::noteFires (music::kProbabilitySeed, i, i % 8, p)) ++hits;
            return (double) hits / 2000.0;
        };

        REQUIRE (rate (0.25) == Approx (0.25).margin (0.06));
        REQUIRE (rate (0.5)  == Approx (0.5).margin (0.06));
        REQUIRE (rate (0.9)  == Approx (0.9).margin (0.06));
    }
}

TEST_CASE ("Swung grid", "[model][math]")
{
    const double step = 0.25;   // 1/16 at 120 bpm

    SECTION ("no swing is the plain grid")
    {
        REQUIRE (music::swungSlotTime (3, step, 0.0) == Approx (0.75));
        REQUIRE (music::snapToSwungGrid (0.26, step, 0.0) == Approx (0.25));
        REQUIRE (music::snapToSwungGrid (0.49, step, 0.0, true) == Approx (0.25));
    }

    SECTION ("swing pushes only the off-beat slots late")
    {
        // Even slots are anchors; odd slots are the ones that shuffle.
        REQUIRE (music::swungSlotTime (0, step, 1.0) == Approx (0.0));
        REQUIRE (music::swungSlotTime (2, step, 1.0) == Approx (0.5));
        // At swing 1 the offset is step/3, which turns an even pair into 2:1.
        REQUIRE (music::swungSlotTime (1, step, 1.0) == Approx (0.25 + step / 3.0));
        REQUIRE (music::swungSlotTime (1, step, 0.5) == Approx (0.25 + step / 6.0));
    }

    SECTION ("snapping lands on swung slots, and agrees with the slot maths")
    {
        // Whatever time you click, the snap must be a slot that swungSlotTime
        // can also produce - otherwise drawing and hit-testing would disagree.
        for (int i = 0; i < 200; ++i)
        {
            const double t = i * 0.011;
            const double snappedT = music::snapToSwungGrid (t, step, 0.6);
            bool matchesSomeSlot = false;
            for (int slot = 0; slot < 40; ++slot)
                if (std::abs (music::swungSlotTime (slot, step, 0.6) - snappedT) < 1.0e-9)
                { matchesSomeSlot = true; break; }
            REQUIRE (matchesSomeSlot);
        }
    }

    SECTION ("snapping picks the NEAREST swung slot")
    {
        const double sw = 0.6;
        const double offBeat = music::swungSlotTime (1, step, sw);
        REQUIRE (music::snapToSwungGrid (offBeat + 0.01, step, sw) == Approx (offBeat));
        REQUIRE (music::snapToSwungGrid (offBeat - 0.01, step, sw) == Approx (offBeat));
    }

    SECTION ("floor mode never returns a slot later than the time asked about")
    {
        for (int i = 0; i < 200; ++i)
        {
            const double t = i * 0.011;
            REQUIRE (music::snapToSwungGrid (t, step, 0.6, true) <= t + 1.0e-9);
        }
    }
}

TEST_CASE ("Euclidean rhythms", "[model][math]")
{
    auto count = [] (const std::vector<bool>& p)
    {
        int n = 0;
        for (bool b : p) if (b) ++n;
        return n;
    };

    SECTION ("you get exactly the number of hits you asked for")
    {
        for (int steps = 1; steps <= 32; ++steps)
            for (int pulses = 0; pulses <= steps; ++pulses)
                REQUIRE (count (music::euclideanPattern (steps, pulses)) == pulses);
    }

    SECTION ("degenerate inputs do not explode")
    {
        REQUIRE (music::euclideanPattern (0, 4).empty());
        REQUIRE (count (music::euclideanPattern (16, -3)) == 0);
        REQUIRE (count (music::euclideanPattern (16, 99)) == 16);   // clamped to full
    }

    SECTION ("the well-known patterns come out right")
    {
        // (16,4) is four on the floor.
        const auto four = music::euclideanPattern (16, 4);
        for (int i = 0; i < 16; ++i)
            REQUIRE (four[(size_t) i] == (i % 4 == 0));

        // (8,3) is the tresillo: hits on 1, the "and" of 2, and 4.
        const auto tresillo = music::euclideanPattern (8, 3);
        const bool expected[] = { true, false, false, true, false, false, true, false };
        for (int i = 0; i < 8; ++i)
            REQUIRE (tresillo[(size_t) i] == expected[i]);
    }

    SECTION ("the first slot always carries a hit")
    {
        for (int pulses = 1; pulses <= 16; ++pulses)
            REQUIRE (music::euclideanPattern (16, pulses)[0]);
    }

    SECTION ("rotation moves the pattern without changing it")
    {
        const auto base = music::euclideanPattern (16, 5);
        for (int rot = -20; rot <= 20; ++rot)
        {
            const auto turned = music::euclideanPattern (16, 5, rot);
            REQUIRE (count (turned) == count (base));
            for (int i = 0; i < 16; ++i)
                REQUIRE (turned[(size_t) (((i + rot) % 16 + 16) % 16)] == base[(size_t) i]);
        }
    }
}

TEST_CASE ("Full-kit drum generators stay deterministic and inside the pattern", "[model][math]")
{
    using V = music::DrumVoice;

    SECTION ("four-on-the-floor has the expected core pulse")
    {
        const auto hits = music::drumGroove (0, 16, 1);
        auto has = [&] (V voice, int slot)
        {
            return std::any_of (hits.begin(), hits.end(), [=] (const music::DrumHit& h)
                { return h.voice == voice && h.slot == slot; });
        };
        for (int slot : { 0, 4, 8, 12 }) CHECK (has (V::kick, slot));
        CHECK (has (V::snare, 4));
        CHECK (has (V::snare, 12));
        CHECK (has (V::openHat, 14));
    }

    SECTION ("multiple bars repeat without escaping their requested span")
    {
        const auto one = music::drumGroove (3, 16, 1);
        const auto two = music::drumGroove (3, 16, 2);
        CHECK (two.size() == one.size() * 2);
        for (const auto& h : two)
        {
            CHECK (h.slot >= 0);
            CHECK (h.slot < 32);
            CHECK (h.velocity > 0.0f);
            CHECK (h.velocity <= 1.0f);
        }
    }

    SECTION ("coarse and triplet-like grids merge duplicate scaled hits")
    {
        for (int steps : { 3, 6, 8, 12, 24 })
        {
            const auto hits = music::drumGroove (4, steps, 1);
            for (size_t i = 0; i < hits.size(); ++i)
            {
                CHECK (hits[i].slot >= 0);
                CHECK (hits[i].slot < steps);
                for (size_t j = i + 1; j < hits.size(); ++j)
                    CHECK_FALSE ((hits[i].slot == hits[j].slot
                                  && hits[i].voice == hits[j].voice));
            }
        }
    }

    SECTION ("fills occupy the back half and end with a deliberate accent")
    {
        for (int style = 0; style < 4; ++style)
        {
            const auto hits = music::drumFill (style, 16);
            REQUIRE_FALSE (hits.empty());
            for (const auto& h : hits)
            {
                CHECK (h.slot >= 8);
                CHECK (h.slot < 16);
            }
            CHECK (std::any_of (hits.begin(), hits.end(), [] (const music::DrumHit& h)
                { return h.slot == 15 && h.velocity >= 0.95f; }));
        }
    }
}

TEST_CASE ("Per-note MIDI channel", "[model][midi]")
{
    ProjectModel model;
    auto src  = model.getSourceById (model.addMidiSource());
    auto note = model.addNote (src, 60, 0.0, 0.5, 0.8f);

    SECTION ("absent means channel 1, so nothing existing changes meaning")
    {
        REQUIRE (! note.hasProperty (ids::channel));
        REQUIRE (ProjectModel::getNoteChannel (note) == 1);
    }

    SECTION ("set and clamped to the 16 real channels")
    {
        model.setNoteChannel (note, 10);
        REQUIRE (ProjectModel::getNoteChannel (note) == 10);
        model.setNoteChannel (note, 0);
        REQUIRE (ProjectModel::getNoteChannel (note) == 1);
        model.setNoteChannel (note, 99);
        REQUIRE (ProjectModel::getNoteChannel (note) == 16);
    }

    SECTION ("undoable, and survives a save/load round trip")
    {
        model.undo.beginNewTransaction ("chan");
        model.setNoteChannel (note, 7);
        REQUIRE (model.undo.undo());
        REQUIRE (ProjectModel::getNoteChannel (note) == 1);

        model.setNoteChannel (note, 7);
        const auto xml = model.state.toXmlString();
        auto reloaded = juce::ValueTree::fromXml (xml);
        REQUIRE (reloaded.isValid());
        auto rSrc = reloaded.getChildWithName (ids::ClipSources).getChild (0);
        REQUIRE (ProjectModel::getNoteChannel (ProjectModel::getNotes (rSrc).getChild (0)) == 7);
    }
}

TEST_CASE ("Glue MIDI clips", "[model][timeline]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Keys");

    auto srcA = model.getSourceById (model.addMidiSource());
    model.addNote (srcA, 60, 0.0, 0.5, 0.9f);
    auto clipA = model.addClip (track, srcA[ids::id].toString(), 0.0, 2.0, "A");

    auto srcB = model.getSourceById (model.addMidiSource());
    model.addNote (srcB, 67, 0.25, 0.5, 0.6f);
    auto clipB = model.addClip (track, srcB[ids::id].toString(), 4.0, 2.0, "B");

    juce::Array<juce::ValueTree> sel { clipA, clipB };

    SECTION ("one clip spanning the whole selection, with both parts in place")
    {
        auto glued = model.glueClips (sel);
        REQUIRE (glued.isValid());
        REQUIRE (model.clipStartSeconds (glued) == Approx (0.0));
        REQUIRE (model.clipLengthSeconds (glued) == Approx (6.0));   // 0 .. 4+2
        REQUIRE (track.getChildWithName (ids::Clips).getNumChildren() == 1);

        auto notes = ProjectModel::getNotes (model.getSourceById (glued[ids::contentRef]));
        REQUIRE (notes.getNumChildren() == 2);

        // The gap between the originals is preserved as silence: B's note was
        // 0.25 s into a clip starting at 4.0, so it lands at 4.25.
        std::map<int, double> byPitch;
        for (auto n : notes)
            byPitch[(int) n[ids::note]] = model.noteStartSeconds (n);
        REQUIRE (byPitch[60] == Approx (0.0));
        REQUIRE (byPitch[67] == Approx (4.25));
    }

    SECTION ("per-note fields survive the glue")
    {
        auto n = ProjectModel::getNotes (srcA).getChild (0);
        model.setNoteChannel (n, 5);
        model.setNoteProbability (n, 0.5);
        model.setNoteRatchet (n, 3);
        model.setNoteCondition (n, music::NoteCondition::oneIn, 4);

        auto glued = model.glueClips (sel);
        REQUIRE (glued.isValid());
        for (auto gn : ProjectModel::getNotes (model.getSourceById (glued[ids::contentRef])))
            if ((int) gn[ids::note] == 60)
            {
                REQUIRE (ProjectModel::getNoteChannel (gn) == 5);
                REQUIRE (ProjectModel::getNoteProbability (gn) == Approx (0.5));
                REQUIRE (ProjectModel::getNoteRatchet (gn) == 3);
                REQUIRE (ProjectModel::getNoteCondition (gn) == music::NoteCondition::oneIn);
                REQUIRE (ProjectModel::getNoteConditionCycle (gn) == 4);
            }
    }

    SECTION ("tempo changes do not shift notes inside the glued source")
    {
        model.addTempoPoint (4.0, 60.0);
        auto glued = model.glueClips (sel);
        REQUIRE (glued.isValid());
        CHECK ((double) glued[ids::start] == Approx (0.0));
        CHECK ((double) glued[ids::length] == Approx (12.0));

        std::map<int, double> byPitch;
        for (auto note : ProjectModel::getNotes (model.getSourceById (glued[ids::contentRef])))
            byPitch[(int) note[ids::note]] = (double) note[ids::start];
        CHECK (byPitch[60] == Approx (0.0));
        CHECK (byPitch[67] == Approx (8.5));
    }

    SECTION ("loop repetitions and drum variations are flattened without missing notes")
    {
        auto variation = model.addDrumVariation (srcA, 0);
        model.addNoteBeats (variation, 72, 1.0, 0.5, 0.7f);
        clipA.setProperty (ids::loopLength, 2.0, nullptr);
        model.setDrumPatternChain (clipA, { 0, 1 });
        auto controller = model.getOrCreateControllerLane (srcA, "cc1");
        model.addAutomationPoint (controller, 0.5, 0.5f);   // one quarter at 120 BPM

        auto glued = model.glueClips (sel);
        REQUIRE (glued.isValid());
        auto gluedSource = model.getSourceById (glued[ids::contentRef]);
        std::multimap<int, double> byPitch;
        for (auto note : ProjectModel::getNotes (gluedSource))
            byPitch.emplace ((int) note[ids::note], (double) note[ids::start]);

        REQUIRE (byPitch.count (60) == 2);
        auto repeated = byPitch.equal_range (60);
        CHECK (repeated.first->second == Approx (0.0));
        CHECK (std::next (repeated.first)->second == Approx (2.0));
        REQUIRE (byPitch.count (72) == 1);
        CHECK (byPitch.find (72)->second == Approx (3.0));

        const auto gluedController = ProjectModel::getControllerLane (gluedSource, "cc1");
        REQUIRE (gluedController.getNumChildren() == 2);
        CHECK ((double) gluedController.getChild (0)[ids::time] == Approx (1.0));
        CHECK ((double) gluedController.getChild (1)[ids::time] == Approx (3.0));
    }

    SECTION ("content trimmed out of a clip stays silent")
    {
        // A note past clip A's window was inaudible before the glue and must
        // not be resurrected by it.
        model.addNote (srcA, 72, 3.0, 0.5, 0.9f);   // clip A is only 2 s long
        auto glued = model.glueClips (sel);
        REQUIRE (glued.isValid());
        for (auto gn : ProjectModel::getNotes (model.getSourceById (glued[ids::contentRef])))
            REQUIRE ((int) gn[ids::note] != 72);
    }

    SECTION ("refuses selections it cannot glue correctly")
    {
        REQUIRE (! model.glueClips ({ clipA }).isValid());              // needs two
        REQUIRE (! model.glueClips ({}).isValid());

        auto other = model.addMidiTrack ("Bass");
        auto srcC  = model.getSourceById (model.addMidiSource());
        auto clipC = model.addClip (other, srcC[ids::id].toString(), 0.0, 1.0, "C");
        REQUIRE (! model.glueClips ({ clipA, clipC }).isValid());       // two tracks

        auto audioTrack = model.addAudioTrack ("Drums");
        auto audioClip  = model.addClip (audioTrack, model.addMidiSource(), 0.0, 1.0, "x");
        audioClip.setProperty (ids::contentRef, "nope", nullptr);
        REQUIRE (! model.glueClips ({ audioClip, clipA }).isValid());   // bad source
    }

    SECTION ("undoable in one step")
    {
        model.undo.beginNewTransaction ("Glue");
        REQUIRE (model.glueClips (sel).isValid());
        REQUIRE (model.undo.undo());
        REQUIRE (track.getChildWithName (ids::Clips).getNumChildren() == 2);
    }
}

TEST_CASE ("Marker colour", "[model][timeline]")
{
    ProjectModel model;
    auto m = model.addMarker (4.0, "Chorus");

    SECTION ("absent by default, so old projects look unchanged")
    {
        REQUIRE (! ProjectModel::hasMarkerColour (m));
    }

    SECTION ("set, read back, cleared")
    {
        model.setMarkerColourArgb (m, (int) 0xff4a7fd4);
        REQUIRE (ProjectModel::hasMarkerColour (m));
        REQUIRE ((juce::uint32) (int) m[ids::colour] == 0xff4a7fd4);

        model.clearMarkerColour (m);
        REQUIRE (! ProjectModel::hasMarkerColour (m));
    }

    SECTION ("undoable")
    {
        model.setMarkerColourArgb (m, (int) 0xffd2534f);
        REQUIRE (model.undo.undo());
        REQUIRE (! ProjectModel::hasMarkerColour (m));
    }
}

TEST_CASE ("Track input high-pass", "[model][mixer]")
{
    ProjectModel model;
    auto track = model.addAudioTrack ("Vox");

    SECTION ("off by default")
    {
        REQUIRE (! track.hasProperty (ids::hpHz));
        REQUIRE (ProjectModel::getTrackHighPassHz (track) == Approx (0.0f));
    }

    SECTION ("off and the lowest cutoff stay distinguishable")
    {
        // 0 must NOT clamp up into the 20..400 band, or "no filter" and
        // "a 20 Hz filter" would become the same setting.
        model.setTrackHighPassHz (track, 0.0f);
        REQUIRE (ProjectModel::getTrackHighPassHz (track) == Approx (0.0f));
        model.setTrackHighPassHz (track, 20.0f);
        REQUIRE (ProjectModel::getTrackHighPassHz (track) == Approx (20.0f));
    }

    SECTION ("clamped to the usable band")
    {
        model.setTrackHighPassHz (track, 5.0f);
        REQUIRE (ProjectModel::getTrackHighPassHz (track) == Approx (20.0f));
        model.setTrackHighPassHz (track, 9000.0f);
        REQUIRE (ProjectModel::getTrackHighPassHz (track) == Approx (400.0f));
    }

    SECTION ("undoable")
    {
        model.undo.beginNewTransaction ("hp");
        model.setTrackHighPassHz (track, 80.0f);
        REQUIRE (model.undo.undo());
        REQUIRE (ProjectModel::getTrackHighPassHz (track) == Approx (0.0f));
    }
}

TEST_CASE ("Relink missing audio", "[model][media]")
{
    ProjectModel model;

    // Two audio Sources pointing at paths that do not exist, one of which we
    // will "find" in a temp folder by name.
    juce::TemporaryFile temp;
    auto dir = temp.getFile().getSiblingFile ("relinkTest");
    auto sub = dir.getChildFile ("drums");
    REQUIRE (sub.createDirectory());
    auto found = sub.getChildFile ("kick.wav");
    REQUIRE (found.replaceWithText ("not really audio, just present"));

    auto sources = model.state.getChildWithName (ids::ClipSources);
    auto mk = [&] (const juce::String& id, const juce::String& path)
    {
        juce::ValueTree src (ids::Source);
        src.setProperty (ids::id, id, nullptr);
        src.setProperty (ids::type, "audio", nullptr);
        src.setProperty (ids::file, path, nullptr);
        sources.addChild (src, -1, nullptr);
        return src;
    };
    auto a = mk ("srcA", "/gone/away/kick.wav");
    auto b = mk ("srcB", "/gone/away/snare.wav");

    REQUIRE (model.missingAudioFiles().size() == 2);

    SECTION ("matches by name, recursively, and repoints only what it finds")
    {
        const auto relinked = model.relinkMissingAudio (dir);
        REQUIRE (relinked.size() == 1);
        REQUIRE (relinked[0] == "srcA");
        REQUIRE (a[ids::file].toString() == found.getFullPathName());
        REQUIRE (b[ids::file].toString() == "/gone/away/snare.wav");   // untouched
        REQUIRE (model.missingAudioFiles().size() == 1);
    }

    SECTION ("a healthy source is never touched")
    {
        // Point B at a file that exists; a relink pass must leave it alone even
        // though a same-named file could exist in the search folder.
        auto healthy = sub.getChildFile ("snare.wav");
        REQUIRE (healthy.replaceWithText ("x"));
        b.setProperty (ids::file, healthy.getFullPathName(), nullptr);

        const auto relinked = model.relinkMissingAudio (dir);
        REQUIRE (relinked.size() == 1);                       // only A
        REQUIRE (b[ids::file].toString() == healthy.getFullPathName());
    }

    SECTION ("bad folder relinks nothing")
    {
        REQUIRE (model.relinkMissingAudio (juce::File ("/no/such/dir")).isEmpty());
    }

    SECTION ("undoable")
    {
        REQUIRE (model.relinkMissingAudio (dir).size() == 1);
        REQUIRE (model.undo.undo());
        REQUIRE (a[ids::file].toString() == "/gone/away/kick.wav");
    }

    dir.deleteRecursively();
}

TEST_CASE ("Remove track cleans up everything that pointed at it", "[model][tracks]")
{
    ProjectModel model;
    auto a   = model.addAudioTrack ("A");
    auto b   = model.addAudioTrack ("B");
    auto bus = model.addBusTrack ("Bus");

    SECTION ("a track routed INTO the removed one falls back to master")
    {
        model.setTrackOutput (a, bus[ids::id].toString());
        model.setTrackOutput (b, bus[ids::id].toString());
        REQUIRE (ProjectModel::getTrackOutput (a) == bus[ids::id].toString());

        model.removeTrack (bus);
        // Left routed at a ghost bus, these tracks would be silently
        // inaudible - the worst possible outcome of deleting something else.
        REQUIRE (ProjectModel::getTrackOutput (a).isEmpty());
        REQUIRE (ProjectModel::getTrackOutput (b).isEmpty());
    }

    SECTION ("sends aimed at the removed track go with it")
    {
        auto ret = model.addReturnTrack ("Verb");
        model.addSend (a, ret[ids::id].toString());
        REQUIRE (ProjectModel::getSends (a).getNumChildren() == 1);

        model.removeTrack (ret);
        REQUIRE (ProjectModel::getSends (a).getNumChildren() == 0);
    }

    SECTION ("its clips go, and orphaned Sources are collected")
    {
        auto srcId = model.addMidiSource();
        auto midi  = model.addMidiTrack ("Keys");
        model.addClip (midi, srcId, 0.0, 2.0, "clip");
        const int sourcesBefore = model.sources().getNumChildren();

        model.removeTrack (midi);
        REQUIRE (model.sources().getNumChildren() == sourcesBefore - 1);
    }

    SECTION ("a Source still used elsewhere is NOT collected")
    {
        auto srcId = model.addMidiSource();
        auto one   = model.addMidiTrack ("One");
        auto two   = model.addMidiTrack ("Two");
        model.addClip (one, srcId, 0.0, 2.0, "a");
        model.addClip (two, srcId, 0.0, 2.0, "b");   // a linked clone

        model.removeTrack (one);
        REQUIRE (model.getSourceById (srcId).isValid());
    }

    SECTION ("refuses to remove the last track")
    {
        while (model.tracks().getNumChildren() > 1)
            model.removeTrack (model.tracks().getChild (0));
        REQUIRE (model.tracks().getNumChildren() == 1);

        model.removeTrack (model.tracks().getChild (0));
        REQUIRE (model.tracks().getNumChildren() == 1);   // still there
    }

    SECTION ("undoable in one step")
    {
        const int before = model.tracks().getNumChildren();
        model.undo.beginNewTransaction ("Delete track");
        model.removeTrack (b);
        REQUIRE (model.tracks().getNumChildren() == before - 1);
        REQUIRE (model.undo.undo());
        REQUIRE (model.tracks().getNumChildren() == before);
    }
}

TEST_CASE ("Folder tracks form a nested visual hierarchy without changing routing",
           "[model][tracks][folder]")
{
    ProjectModel model;
    auto outer = model.addFolderTrack ("Band");
    auto inner = model.addFolderTrack ("Drums");
    auto bus   = model.addBusTrack ("Drum Bus");
    auto kick  = model.addAudioTrack ("Kick");
    auto hats  = model.addMidiTrack ("Hats");

    const auto outerId = outer[ids::id].toString();
    const auto innerId = inner[ids::id].toString();
    const auto busId   = bus[ids::id].toString();
    model.setTrackOutput (kick, busId);

    REQUIRE (inner[ids::kind].toString() == "folder");
    REQUIRE (model.setTrackFolder (inner, outerId));
    REQUIRE (model.setTrackFolder (kick, innerId));
    REQUIRE (model.setTrackFolder (hats, innerId));
    CHECK (ProjectModel::getTrackFolder (inner) == outerId);
    CHECK (ProjectModel::getTrackFolder (kick) == innerId);
    CHECK (ProjectModel::getTrackOutput (kick) == busId);   // organisation is not routing

    SECTION ("cycles and non-folder parents are refused")
    {
        CHECK_FALSE (model.canSetTrackFolder (outer, innerId));
        CHECK_FALSE (model.setTrackFolder (outer, innerId));
        CHECK_FALSE (model.setTrackFolder (kick, busId));
        CHECK (ProjectModel::getTrackFolder (outer).isEmpty());
        CHECK (ProjectModel::getTrackFolder (kick) == innerId);

        REQUIRE (model.setTrackFolder (kick, {}));
        CHECK (ProjectModel::getTrackFolder (kick).isEmpty());
        CHECK (ProjectModel::getTrackOutput (kick) == busId);
    }

    SECTION ("deleting a folder promotes its children one level and is undoable")
    {
        model.undo.clearUndoHistory();
        model.undo.beginNewTransaction ("Delete folder");
        model.removeTrack (inner);

        CHECK_FALSE (model.getTrackById (innerId).isValid());
        CHECK (ProjectModel::getTrackFolder (kick) == outerId);
        CHECK (ProjectModel::getTrackFolder (hats) == outerId);
        CHECK (ProjectModel::getTrackOutput (kick) == busId);

        REQUIRE (model.undo.undo());
        CHECK (model.getTrackById (innerId).isValid());
        CHECK (ProjectModel::getTrackFolder (kick) == innerId);
        CHECK (ProjectModel::getTrackFolder (hats) == innerId);
        CHECK (ProjectModel::getTrackOutput (kick) == busId);
    }

    SECTION ("kind and membership survive save and load")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-folders", ".dishsoap");
        REQUIRE (model.saveTo (file));

        ProjectModel loaded;
        REQUIRE (loaded.loadFrom (file));
        auto loadedOuter = loaded.getTrackById (outerId);
        auto loadedInner = loaded.getTrackById (innerId);
        auto loadedKick  = loaded.getTrackById (kick[ids::id].toString());
        REQUIRE (loadedOuter.isValid());
        REQUIRE (loadedInner.isValid());
        REQUIRE (loadedKick.isValid());
        CHECK (loadedOuter[ids::kind].toString() == "folder");
        CHECK (ProjectModel::getTrackFolder (loadedInner) == outerId);
        CHECK (ProjectModel::getTrackFolder (loadedKick) == innerId);
        CHECK (ProjectModel::getTrackOutput (loadedKick) == busId);
        file.deleteFile();
    }
}

TEST_CASE ("Per-track delay is signed, bounded, persistent and undoable",
           "[model][tracks][delay]")
{
    ProjectModel model;
    auto audio = model.addAudioTrack ("Pocket");
    auto midi = model.addMidiTrack ("Ahead");
    auto bus = model.addBusTrack ("Bus");

    CHECK (ProjectModel::getTrackDelayMs (audio) == Approx (0.0f));
    CHECK_FALSE (audio.hasProperty (ids::trackDelayMs));

    model.setTrackDelayMs (audio, 12.5f);
    model.setTrackDelayMs (midi, -250.0f);
    model.setTrackDelayMs (bus, 40.0f);   // pass-through graph nodes are not offset directly
    CHECK (ProjectModel::getTrackDelayMs (audio) == Approx (12.5f));
    CHECK (ProjectModel::getTrackDelayMs (midi) == Approx (-200.0f));
    CHECK (ProjectModel::getTrackDelayMs (bus) == Approx (0.0f));

    SECTION ("zero uses the backwards-compatible absent representation")
    {
        model.setTrackDelayMs (audio, 0.0f);
        CHECK_FALSE (audio.hasProperty (ids::trackDelayMs));
        CHECK (ProjectModel::getTrackDelayMs (audio) == Approx (0.0f));
    }

    SECTION ("one gesture undoes and redoes")
    {
        model.undo.clearUndoHistory();
        model.undo.beginNewTransaction ("Track delay");
        model.setTrackDelayMs (audio, -18.0f);
        REQUIRE (model.undo.undo());
        CHECK (ProjectModel::getTrackDelayMs (audio) == Approx (12.5f));
        REQUIRE (model.undo.redo());
        CHECK (ProjectModel::getTrackDelayMs (audio) == Approx (-18.0f));
    }

    SECTION ("save and load retain positive and negative offsets")
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-track-delay", ".dishsoap");
        REQUIRE (model.saveTo (file));
        ProjectModel loaded;
        REQUIRE (loaded.loadFrom (file));
        CHECK (ProjectModel::getTrackDelayMs (
                   loaded.getTrackById (audio[ids::id].toString())) == Approx (12.5f));
        CHECK (ProjectModel::getTrackDelayMs (
                   loaded.getTrackById (midi[ids::id].toString())) == Approx (-200.0f));
        file.deleteFile();
    }
}

TEST_CASE ("Bounce placement replaces only selected clips on a clean adjacent track",
           "[model][bounce]")
{
    ProjectModel model;
    auto sourceTrack = model.tracks().getChild (0);
    model.setTrackColour (sourceTrack, 0xff4a7fd4u);
    const auto sourceId = model.addAudioSource (juce::File ("/tmp/dishsoap-source.wav"));
    auto first = model.addClip (sourceTrack, sourceId, 1.0, 1.0, "first");
    auto middle = model.addClip (sourceTrack, sourceId, 2.5, 0.5, "middle");
    // Deliberately overlap the selected span: bounce removes object selection,
    // never everything that happens to sound during the rendered time range.
    auto untouched = model.addClip (sourceTrack, sourceId, 1.75, 0.25, "untouched");
    model.addAudioTrack ("Following track");
    model.undo.clearUndoHistory();

    juce::Array<juce::ValueTree> selection { first, middle };
    model.undo.beginNewTransaction ("Bounce selection in place");
    auto bounced = model.replaceClipsWithBounce (
        selection, juce::File ("/tmp/dishsoap-bounce.wav"), 1.0, 3.25, 0.125);

    REQUIRE (bounced.isValid());
    auto bouncedTrack = model.trackForClip (bounced);
    CHECK (bouncedTrack[ids::kind].toString() == "audio");
    CHECK (model.tracks().indexOf (bouncedTrack) == 1);
    CHECK ((juce::uint32) (int) bouncedTrack[ids::colour] == 0xff4a7fd4u);
    CHECK (model.clipStartSeconds (bounced) == Approx (1.0));
    CHECK (model.clipLengthSeconds (bounced) == Approx (3.25));
    CHECK (model.clipOffsetSeconds (bounced) == Approx (0.125));
    CHECK (model.trackForClip (untouched) == sourceTrack);
    CHECK (sourceTrack.getChildWithName (ids::Clips).getNumChildren() == 1);

    // One undo removes the generated track/source and restores both originals;
    // the unselected overlapping/nearby material never moved.
    REQUIRE (model.undo.undo());
    CHECK (model.tracks().getNumChildren() == 2);
    CHECK (sourceTrack.getChildWithName (ids::Clips).getNumChildren() == 3);
    CHECK (model.clipStartSeconds (untouched) == Approx (1.75));
}

TEST_CASE ("Track freeze persists originals and reversibly restores the live chain",
           "[model][freeze]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Freeze me");
    const auto sourceId = model.addMidiSource();
    auto originalClip = model.addClip (track, sourceId, 1.0, 2.0, "part");
    const auto takeSourceId = model.addMidiSource();
    auto alternateTake = model.addClip (track, takeSourceId, 1.0, 2.0, "alternate");
    model.stashAsTake (alternateTake, "freeze-takes");
    auto originalPlugin = model.addPlugin (
        track, "<instrument/>", "Original instrument", pluginslot::instrument);
    model.setTrackTrimDb (track, 5.0f);
    model.setTrackPolarity (track, true);
    model.setTrackHighPassHz (track, 120.0f);
    model.setTrackGainDb (track, -3.0f); // stays live; it is not part of the print
    auto gainLane = model.getOrCreateLane (track, ids::gainDb);
    model.addAutomationPoint (gainLane, 0.0, -6.0f);
    model.undo.clearUndoHistory();

    model.undo.beginNewTransaction ("Freeze track");
    auto frozenClip = model.freezeTrackWithAudio (
        track, juce::File ("/tmp/dishsoap-freeze.wav"), 4.5, 0.125);
    REQUIRE (frozenClip.isValid());
    CHECK (ProjectModel::isTrackFrozen (track));
    CHECK (track[ids::kind].toString() == "audio");
    CHECK (track.getChildWithName (ids::Clips).getNumChildren() == 1);
    CHECK (model.clipOffsetSeconds (frozenClip) == Approx (0.125));
    CHECK_FALSE (ProjectModel::getPlugins (track).isValid());
    CHECK (ProjectModel::getTrackTrimDb (track) == Approx (0.0f));
    CHECK_FALSE (ProjectModel::getTrackPolarity (track));
    CHECK (ProjectModel::getTrackHighPassHz (track) == Approx (0.0f));
    CHECK (ProjectModel::getTrackGainDb (track) == Approx (-3.0f));
    CHECK (ProjectModel::getLane (track, ids::gainDb).getNumChildren() == 1);
    CHECK (model.getSourceById (sourceId).isValid()); // dormant clip protects its Source
    CHECK (model.getSourceById (takeSourceId).isValid());
    CHECK_FALSE (track.getChildWithName (ids::Takes).isValid());

    REQUIRE (model.undo.undo());
    CHECK_FALSE (ProjectModel::isTrackFrozen (track));
    CHECK (track[ids::kind].toString() == "midi");
    CHECK (track.getChildWithName (ids::Clips).getNumChildren() == 1);
    REQUIRE (model.undo.redo());
    CHECK (ProjectModel::isTrackFrozen (track));

    // A post-freeze insert remains after the original chain when restored.
    auto postPlugin = model.addPlugin (track, "<post/>", "Post-freeze EQ");
    const auto postId = postPlugin[ids::id].toString();
    const auto originalId = originalPlugin[ids::id].toString();

    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-freeze-persistence", ".dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    auto loadedTrack = loaded.tracks().getChildWithProperty (ids::name, "Freeze me");
    REQUIRE (ProjectModel::isTrackFrozen (loadedTrack));

    loaded.undo.clearUndoHistory();
    loaded.undo.beginNewTransaction ("Unfreeze track");
    REQUIRE (loaded.unfreezeTrack (loadedTrack));
    CHECK_FALSE (ProjectModel::isTrackFrozen (loadedTrack));
    CHECK (loadedTrack[ids::kind].toString() == "midi");
    REQUIRE (loadedTrack.getChildWithName (ids::Clips).getNumChildren() == 1);
    CHECK (loadedTrack.getChildWithName (ids::Clips).getChild (0)[ids::id]
           == originalClip[ids::id]);
    REQUIRE (loadedTrack.getChildWithName (ids::Takes).getNumChildren() == 1);
    CHECK (loaded.getSourceById (takeSourceId).isValid());
    CHECK (ProjectModel::getTrackTrimDb (loadedTrack) == Approx (5.0f));
    CHECK (ProjectModel::getTrackPolarity (loadedTrack));
    CHECK (ProjectModel::getTrackHighPassHz (loadedTrack) == Approx (120.0f));
    auto restoredPlugins = ProjectModel::getPlugins (loadedTrack);
    REQUIRE (restoredPlugins.getNumChildren() == 2);
    CHECK (restoredPlugins.getChild (0)[ids::id].toString() == originalId);
    CHECK (restoredPlugins.getChild (1)[ids::id].toString() == postId);
    CHECK (loaded.getSourceById (sourceId).isValid());

    // Unfreeze itself is one transaction and can return to the saved frozen state.
    REQUIRE (loaded.undo.undo());
    CHECK (ProjectModel::isTrackFrozen (loadedTrack));
    CHECK (loadedTrack[ids::kind].toString() == "audio");
    file.deleteFile();
}

TEST_CASE ("Channel-strip presets", "[model][mixer]")
{
    ProjectModel model;
    auto src = model.addAudioTrack ("Vox");
    model.setTrackGainDb (src, -4.5f);
    model.setTrackPan (src, 0.3f);
    model.setTrackPanMode (src, ProjectModel::TrackPanMode::dual);
    model.setTrackPanLeft (src, -0.6f);
    model.setTrackPanRight (src, 0.8f);
    model.setTrackTrimDb (src, 6.0f);
    model.setTrackPolarity (src, true);
    model.setTrackHighPassHz (src, 80.0f);

    // A stand-in plugin node with a state blob, so the copy path is exercised.
    auto chain = juce::ValueTree (ids::Plugins);
    auto node  = juce::ValueTree (ids::Plugin);
    node.setProperty (ids::id, "node-1", nullptr);
    node.setProperty (ids::name, "Compressor", nullptr);
    node.setProperty (ids::blob, "AAAA", nullptr);
    chain.addChild (node, -1, nullptr);
    src.addChild (chain, -1, nullptr);

    const auto strip = ProjectModel::captureStripState (src);

    SECTION ("captures the sound, not the arrangement")
    {
        REQUIRE ((float) strip[ids::gainDb]   == Approx (-4.5f));
        REQUIRE ((float) strip[ids::pan]      == Approx (0.3f));
        REQUIRE (strip[ids::panMode].toString() == "dual");
        REQUIRE ((float) strip[ids::panLeft]  == Approx (-0.6f));
        REQUIRE ((float) strip[ids::panRight] == Approx (0.8f));
        REQUIRE ((float) strip[ids::trimDb]   == Approx (6.0f));
        REQUIRE ((bool)  strip[ids::polarity] == true);
        REQUIRE ((float) strip[ids::hpHz]     == Approx (80.0f));
        REQUIRE (strip.getChildWithName (ids::Plugins).getNumChildren() == 1);

        // Name and colour are the track's identity in THIS project - a recalled
        // strip must not rename the track it lands on.
        REQUIRE (! strip.hasProperty (ids::name));
        REQUIRE (! strip.hasProperty (ids::colour));
    }

    SECTION ("applies onto another track, including the plugin state blob")
    {
        auto dest = model.addAudioTrack ("Gtr");
        model.applyStripState (dest, strip);

        REQUIRE (ProjectModel::getTrackGainDb (dest) == Approx (-4.5f));
        REQUIRE (ProjectModel::getTrackPanMode (dest) == ProjectModel::TrackPanMode::dual);
        REQUIRE (ProjectModel::getTrackPanLeft (dest) == Approx (-0.6f));
        REQUIRE (ProjectModel::getTrackPanRight (dest) == Approx (0.8f));
        REQUIRE (ProjectModel::getTrackHighPassHz (dest) == Approx (80.0f));
        REQUIRE (ProjectModel::getTrackPolarity (dest));
        auto destChain = ProjectModel::getPlugins (dest);
        REQUIRE (destChain.getNumChildren() == 1);
        REQUIRE (destChain.getChild (0)[ids::blob].toString() == "AAAA");
        REQUIRE (dest[ids::name].toString() == "Gtr");   // identity untouched
    }

    SECTION ("plugin node ids are regenerated, never shared")
    {
        auto dest = model.addAudioTrack ("Gtr");
        model.applyStripState (dest, strip);
        const auto destId = ProjectModel::getPlugins (dest).getChild (0)[ids::id].toString();
        REQUIRE (destId.isNotEmpty());
        // Two tracks sharing a plugin node id would be handed one instance.
        REQUIRE (destId != "node-1");
    }

    SECTION ("values the preset omits reset to defaults rather than lingering")
    {
        auto dest = model.addAudioTrack ("Gtr");
        model.setTrackGainDb (dest, -20.0f);
        model.setTrackHighPassHz (dest, 250.0f);

        juce::ValueTree bare ("StripPreset");   // an empty strip = a clean strip
        model.applyStripState (dest, bare);
        REQUIRE (ProjectModel::getTrackGainDb (dest) == Approx (0.0f));
        REQUIRE (ProjectModel::getTrackPanMode (dest) == ProjectModel::TrackPanMode::balance);
        REQUIRE (ProjectModel::getTrackPanLeft (dest) == Approx (-1.0f));
        REQUIRE (ProjectModel::getTrackPanRight (dest) == Approx (1.0f));
        REQUIRE (ProjectModel::getTrackHighPassHz (dest) == Approx (0.0f));
    }

    SECTION ("undoable in one step")
    {
        auto dest = model.addAudioTrack ("Gtr");
        model.setTrackGainDb (dest, -20.0f);
        model.applyStripState (dest, strip);
        REQUIRE (model.undo.undo());
        REQUIRE (ProjectModel::getTrackGainDb (dest) == Approx (-20.0f));
    }
}

TEST_CASE ("clearClipRange punches a hole without moving anything else", "[model][record]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("T");
    auto srcId = model.addMidiSource();

    auto clipAt = [&] (double start, double len)
    {
        return model.addClip (track, srcId, start, len, "c");
    };

    SECTION ("a clip wholly inside the range is removed")
    {
        clipAt (2.0, 1.0);
        model.clearClipRange (track, 1.0, 5.0);
        REQUIRE (track.getChildWithName (ids::Clips).getNumChildren() == 0);
    }

    SECTION ("clips outside the range are untouched")
    {
        auto before = clipAt (0.0, 1.0);
        auto after  = clipAt (6.0, 1.0);
        model.clearClipRange (track, 2.0, 5.0);
        REQUIRE (track.getChildWithName (ids::Clips).getNumChildren() == 2);
        REQUIRE (model.clipStartSeconds (before) == Approx (0.0));
        REQUIRE (model.clipStartSeconds (after)  == Approx (6.0));   // no ripple
    }

    SECTION ("a clip overlapping the start is trimmed back to it")
    {
        auto c = clipAt (0.0, 4.0);
        model.clearClipRange (track, 3.0, 6.0);
        REQUIRE (model.clipStartSeconds (c) == Approx (0.0));
        REQUIRE (model.clipLengthSeconds (c) == Approx (3.0));
    }

    SECTION ("a clip overlapping the end starts later, content offset following")
    {
        auto c = clipAt (4.0, 4.0);          // 4..8
        model.clearClipRange (track, 2.0, 6.0);
        REQUIRE (model.clipStartSeconds (c) == Approx (6.0));
        REQUIRE (model.clipLengthSeconds (c) == Approx (2.0));
        // The audio must not slide under the clip: skipping 2 s of timeline
        // means skipping 2 s of content.
        REQUIRE (model.clipOffsetSeconds (c) == Approx (2.0));
    }

    SECTION ("a clip spanning the whole range survives as two pieces")
    {
        clipAt (0.0, 10.0);
        model.clearClipRange (track, 4.0, 6.0);
        auto clips = track.getChildWithName (ids::Clips);
        REQUIRE (clips.getNumChildren() == 2);

        double firstEnd = 0.0, secondStart = 1.0e9;
        for (auto c : clips)
        {
            firstEnd    = juce::jmax (firstEnd, 0.0);
            const double st = model.clipStartSeconds (c);
            if (st < 4.0) firstEnd = st + model.clipLengthSeconds (c);
            else          secondStart = juce::jmin (secondStart, st);
        }
        REQUIRE (firstEnd == Approx (4.0));
        REQUIRE (secondStart == Approx (6.0));
    }

    SECTION ("an empty or inverted range does nothing")
    {
        clipAt (0.0, 4.0);
        model.clearClipRange (track, 5.0, 5.0);
        model.clearClipRange (track, 6.0, 2.0);
        REQUIRE (track.getChildWithName (ids::Clips).getNumChildren() == 1);
    }
}

TEST_CASE ("Solo-safe flag", "[model][mixer]")
{
    ProjectModel model;
    auto ret = model.addReturnTrack ("Verb");

    SECTION ("off by default")
    {
        REQUIRE (! ProjectModel::getTrackSoloSafe (ret));
    }

    SECTION ("set, read back, undoable")
    {
        model.undo.beginNewTransaction ("safe");
        model.setTrackSoloSafe (ret, true);
        REQUIRE (ProjectModel::getTrackSoloSafe (ret));
        REQUIRE (model.undo.undo());
        REQUIRE (! ProjectModel::getTrackSoloSafe (ret));
    }

    SECTION ("independent of solo itself")
    {
        model.setTrackSoloSafe (ret, true);
        REQUIRE (! ProjectModel::getTrackSolo (ret));   // safe is not solo
    }
}

TEST_CASE ("Fuzzy search scoring", "[model][search]")
{
    using namespace dishsoap::search;

    SECTION ("finds what people actually type")
    {
        // The whole point: half-remembered names, typed as initials or with
        // letters dropped, still find the thing.
        REQUIRE (fuzzyMatches ("tapedly", "Tape Delay"));
        REQUIRE (fuzzyMatches ("td",      "Tape Delay"));
        REQUIRE (fuzzyMatches ("cmdplt",  "Command palette"));
        REQUIRE (fuzzyMatches ("kick",    "kick_01.wav"));
    }

    SECTION ("letters must appear in order")
    {
        REQUIRE (! fuzzyMatches ("yaled", "Tape Delay"));
        REQUIRE (! fuzzyMatches ("xyz",   "Tape Delay"));
    }

    SECTION ("an empty query matches everything")
    {
        REQUIRE (fuzzyMatches ("", "anything"));
    }

    SECTION ("word starts beat letters buried mid-word")
    {
        // "td" as initials of two words should rank above a single word that
        // merely contains a t and a d.
        REQUIRE (fuzzyScore ("td", "Tape Delay") > fuzzyScore ("td", "Toad"));
    }

    SECTION ("consecutive runs beat scattered letters")
    {
        REQUIRE (fuzzyScore ("delay", "Delay") > fuzzyScore ("delay", "Doubled Ensemble Lazy Air Yield"));
    }

    SECTION ("shorter names win ties")
    {
        REQUIRE (fuzzyScore ("delay", "Delay") > fuzzyScore ("delay", "Delay Feedback Loop"));
    }

    SECTION ("case is ignored both ways")
    {
        REQUIRE (fuzzyMatches ("TAPE", "tape delay"));
        REQUIRE (fuzzyMatches ("tape", "TAPE DELAY"));
    }
}

TEST_CASE ("Arrangement sections", "[model][timeline]")
{
    ProjectModel model;

    SECTION ("a section is a marker with a length; a plain marker has none")
    {
        auto point = model.addMarker (4.0, "Cue");
        auto sec   = model.addSection (8.0, 16.0, "Chorus");

        REQUIRE (! ProjectModel::isSection (point));
        REQUIRE (ProjectModel::isSection (sec));
        REQUIRE (model.markerTimeSeconds (sec) == Approx (8.0));
        REQUIRE (model.markerLengthSeconds (sec) == Approx (16.0));
        // Same node type, same list: sections live with markers on purpose.
        REQUIRE (model.markers().getNumChildren() == 2);
    }

    SECTION ("length is stored musically, so it follows the tempo like the start")
    {
        model.setBpm (120.0);
        auto sec = model.addSection (4.0, 8.0, "Verse");
        REQUIRE (model.markerLengthSeconds (sec) == Approx (8.0));

        // Half the tempo: everything musical takes twice as long, including
        // the section's span - a section that stretched at its start but not
        // its end would drift out of the bars it names.
        model.setBpm (60.0);
        REQUIRE (model.markerTimeSeconds (sec)   == Approx (8.0));
        REQUIRE (model.markerLengthSeconds (sec) == Approx (16.0));
    }

    SECTION ("span is editable and clamped non-negative")
    {
        auto sec = model.addSection (0.0, 4.0, "A");
        model.setMarkerLengthSeconds (sec, 10.0);
        REQUIRE (model.markerLengthSeconds (sec) == Approx (10.0));
        model.setMarkerLengthSeconds (sec, -5.0);
        REQUIRE (model.markerLengthSeconds (sec) == Approx (0.0));
        REQUIRE (! ProjectModel::isSection (sec));   // zero length = a point again
    }

    SECTION ("old projects need no migration: a length-less marker just works")
    {
        auto m = model.addMarker (2.0, "Old");
        REQUIRE (! m.hasProperty (ids::length));
        REQUIRE (model.markerLengthSeconds (m) == Approx (0.0));
    }
}

// A drum PATTERN is "one bar, repeated", not "whatever the clip happens to be",
// so the loop unit has to be settable directly rather than only captured from
// the clip's current length.
TEST_CASE ("Pattern length sets the clip's repeat unit")
{
    ProjectModel m;
    auto track = m.addMidiTrack ("Drums");
    const auto src = m.addMidiSource();
    auto clip = m.addClip (track, src, 0.0, 8.0, "Beat");

    SECTION ("setting it shorter than the clip leaves the clip alone")
    {
        m.setClipLoopLengthSeconds (clip, 2.0);
        CHECK (m.clipLoopLengthSeconds (clip) == Approx (2.0));
        CHECK (m.clipLengthSeconds (clip) == Approx (8.0));
        CHECK (ProjectModel::getClipLooping (clip));
    }

    SECTION ("a pattern longer than the clip extends the clip")
    {
        // A pattern you cannot hear once through is not a pattern.
        m.setClipLoopLengthSeconds (clip, 16.0);
        CHECK (m.clipLoopLengthSeconds (clip) == Approx (16.0));
        CHECK (m.clipLengthSeconds (clip) == Approx (16.0));
    }

    SECTION ("zero turns looping off without touching the length")
    {
        m.setClipLoopLengthSeconds (clip, 2.0);
        m.setClipLoopLengthSeconds (clip, 0.0);
        CHECK_FALSE (ProjectModel::getClipLooping (clip));
        CHECK (m.clipLengthSeconds (clip) == Approx (8.0));
    }
}

TEST_CASE ("Drum pattern variations are source content with clip-local chains")
{
    ProjectModel m;
    auto track = m.addMidiTrack ("Drums");
    const auto sourceId = m.addMidiSource();
    auto source = m.getSourceById (sourceId);
    auto clip = m.addClip (track, sourceId, 0.0, 8.0, "Beat");
    m.addNote (source, 36, 0.0, 0.1, 0.8f);

    CHECK (ProjectModel::getDrumVariationCount (source) == 1);
    CHECK (m.getDrumPatternChain (clip) == std::vector<int> { 0 });

    auto variationB = m.addDrumVariation (source, 0);
    REQUIRE (variationB.isValid());
    CHECK (ProjectModel::getDrumVariationCount (source) == 2);
    REQUIRE (ProjectModel::getNotes (variationB).getNumChildren() == 1);

    // The duplicate is independent: changing B does not rewrite legacy A.
    m.addNote (variationB, 38, 0.5, 0.1, 1.0f);
    CHECK (ProjectModel::getNotes (source).getNumChildren() == 1);
    CHECK (ProjectModel::getNotes (variationB).getNumChildren() == 2);

    m.setDrumPatternChain (clip, { 0, 1, 0, 1 });
    CHECK (m.getDrumPatternChain (clip) == std::vector<int> { 0, 1, 0, 1 });
    m.setDrumPatternEdit (clip, 1);
    CHECK (m.getDrumPatternEdit (clip) == 1);

    SECTION ("clones can sequence the shared variation bank differently")
    {
        auto clone = m.duplicateClipClone (clip);
        m.setDrumPatternChain (clone, { 1, 1, 0 });
        CHECK (m.getDrumPatternChain (clip) == std::vector<int> { 0, 1, 0, 1 });
        CHECK (m.getDrumPatternChain (clone) == std::vector<int> { 1, 1, 0 });
    }

    SECTION ("removing a variation repairs all references")
    {
        auto variationC = m.addDrumVariation (source, 1);
        REQUIRE (variationC.isValid());
        m.setDrumPatternChain (clip, { 0, 2, 1, 2 });
        m.setDrumPatternEdit (clip, 2);
        auto slot = m.addLauncherSlot (clip, track[ids::id].toString(), 2);
        REQUIRE (slot.isValid());
        CHECK (m.getDrumPatternChain (slot) == std::vector<int> { 0, 2, 1, 2 });
        CHECK (m.getDrumPatternEdit (slot) == 2);

        m.removeDrumVariation (source, 1);   // B goes; former C becomes B
        CHECK (ProjectModel::getDrumVariationCount (source) == 2);
        CHECK (m.getDrumPatternChain (clip) == std::vector<int> { 0, 1, 1 });
        CHECK (m.getDrumPatternEdit (clip) == 1);
        CHECK (m.getDrumPatternChain (slot) == std::vector<int> { 0, 1, 1 });
        CHECK (m.getDrumPatternEdit (slot) == 1);
    }

    SECTION ("malformed chains degrade safely")
    {
        clip.setProperty (ids::patternChain, "9,-1,banana,1", nullptr);
        CHECK (m.getDrumPatternChain (clip) == std::vector<int> { 1 });
        m.setDrumPatternChain (clip, {});
        CHECK (m.getDrumPatternChain (clip) == std::vector<int> { 0 });
        CHECK_FALSE (clip.hasProperty (ids::patternChain));
    }
}

// A VCA controls other tracks' faders. The model rule worth pinning is that a
// VCA cannot be assigned to a VCA - a chain of them would need cycle detection
// to be safe, and nothing wants one.
TEST_CASE ("VCA assignment")
{
    ProjectModel m;
    auto vca   = m.addVcaTrack ("Drums VCA");
    auto other = m.addVcaTrack ("Other VCA");
    auto kick  = m.addAudioTrack ("Kick");

    const auto vcaId = vca[ids::id].toString();

    m.setTrackVca (kick, vcaId);
    CHECK (ProjectModel::getTrackVca (kick) == vcaId);

    SECTION ("clearing it")
    {
        m.setTrackVca (kick, {});
        CHECK (ProjectModel::getTrackVca (kick).isEmpty());
    }

    SECTION ("a VCA cannot be assigned to a VCA")
    {
        m.setTrackVca (other, vcaId);
        CHECK (ProjectModel::getTrackVca (other).isEmpty());
    }

    SECTION ("a folder cannot become a gain controller")
    {
        auto folder = m.addFolderTrack ("Visual group");
        m.setTrackVca (kick, folder[ids::id].toString());
        CHECK (ProjectModel::getTrackVca (kick) == vcaId);
    }

    SECTION ("a VCA is a track, so it carries automation lanes like any other")
    {
        auto lane = m.getOrCreateLane (vca, ids::gainDb);
        REQUIRE (lane.isValid());
        m.addAutomationPoint (lane, 0.0, 0.0f);
        m.addAutomationPoint (lane, 4.0, -12.0f);
        CHECK (lane.getNumChildren() == 2);
    }
}

// Automation modes are per track. The one that must be exactly right is the
// default: a project that has never heard of this feature has to behave as it
// always did, which means Read, and means nothing extra on disk.
TEST_CASE ("Per-track automation mode")
{
    ProjectModel m;
    auto track = m.addAudioTrack ("Vox");
    using AM = ProjectModel::AutoMode;

    CHECK (ProjectModel::getTrackAutoMode (track) == AM::read);
    CHECK_FALSE (track.hasProperty (ids::autoMode));

    m.setTrackAutoMode (track, AM::latch);
    CHECK (ProjectModel::getTrackAutoMode (track) == AM::latch);
    CHECK (ProjectModel::autoModeName (AM::latch) == juce::String ("Latch"));

    SECTION ("trim is named, persisted, and uses a separate lane")
    {
        m.setTrackAutoMode (track, AM::trim);
        CHECK (ProjectModel::getTrackAutoMode (track) == AM::trim);
        CHECK (ProjectModel::autoModeName (AM::trim) == juce::String ("Trim"));

        auto base = m.getOrCreateLane (track, ids::gainDb);
        auto trim = m.getOrCreateLane (
            track, ProjectModel::trimParamRef (ids::gainDb.toString()));
        CHECK (base != trim);
        CHECK (trim[ids::paramRef].toString() == "trim_gainDb");
        CHECK (ProjectModel::isTrimParamRef (trim[ids::paramRef].toString()));

        m.addAutomationPoint (base, 0.0, -3.0f);
        m.addAutomationPoint (trim, 0.0, 1.5f);
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getNonexistentChildFile ("dishsoap-trim-mode", ".dishsoap");
        REQUIRE (m.saveTo (file));
        ProjectModel loaded;
        REQUIRE (loaded.loadFrom (file));
        auto restored = loaded.getTrackById (track[ids::id].toString());
        CHECK (ProjectModel::getTrackAutoMode (restored) == AM::trim);
        CHECK ((float) ProjectModel::getLane (restored, juce::String ("gainDb"))
                           .getChild (0)[ids::value]
               == Approx (-3.0f));
        CHECK ((float) ProjectModel::getLane (restored, juce::String ("trim_gainDb"))
                           .getChild (0)[ids::value]
               == Approx (1.5f));
        file.deleteFile();
    }

    SECTION ("back to read removes the property rather than storing it")
    {
        m.setTrackAutoMode (track, AM::read);
        CHECK (ProjectModel::getTrackAutoMode (track) == AM::read);
        CHECK_FALSE (track.hasProperty (ids::autoMode));
    }

    SECTION ("an unknown value degrades to read, not to a crash")
    {
        track.setProperty (ids::autoMode, "sideways", nullptr);
        CHECK (ProjectModel::getTrackAutoMode (track) == AM::read);
    }
}

TEST_CASE ("Plugin browser fuzzy search ranks useful shorthand")
{
    const auto exact = pluginBrowserFuzzyScore ("Dish Soap Keys", "Dish Soap", "Instrument", "dish");
    const auto acronym = pluginBrowserFuzzyScore ("Dish Soap Keys", "Dish Soap", "Instrument", "dsk");
    const auto vendor = pluginBrowserFuzzyScore ("Compressor", "Dish Soap", "Dynamics", "soap");
    const auto miss = pluginBrowserFuzzyScore ("Compressor", "Dish Soap", "Dynamics", "guitar");

    CHECK (exact > acronym);
    CHECK (acronym > 0);
    CHECK (vendor > 0);
    CHECK (miss < 0);
    CHECK (pluginBrowserFuzzyScore ("Anything", "Anyone", "Effect", "") == 1);
}

TEST_CASE ("Filesystem audio drops filter safely and preserve order")
{
    auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getNonexistentChildFile ("dishsoap-file-drop", {}, true);
    REQUIRE (folder.createDirectory());
    const auto second = folder.getChildFile ("02 Snare.FLAC");
    const auto first = folder.getChildFile ("01 Kick.wav");
    const auto text = folder.getChildFile ("notes.txt");
    REQUIRE (second.create());
    REQUIRE (first.create());
    REQUIRE (text.create());

    juce::StringArray paths { second.getFullPathName(), text.getFullPathName(),
                              first.getFullPathName(), second.getFullPathName(),
                              folder.getFullPathName(), folder.getChildFile ("missing.wav").getFullPathName() };
    const auto accepted = audio_file_drop::acceptedFiles (paths);
    REQUIRE (accepted.size() == 2);
    CHECK (accepted[0] == second.getFullPathName());
    CHECK (accepted[1] == first.getFullPathName());

    folder.deleteRecursively();
}

TEST_CASE ("Rejected audio imports discard only unreferenced sources")
{
    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getNonexistentChildFile ("dishsoap-rejected-import", ".wav");
    REQUIRE (file.create());
    ProjectModel model;

    const auto orphan = model.addAudioSource (file);
    REQUIRE (model.getSourceById (orphan).isValid());
    model.discardUnusedAudioSource (orphan);
    CHECK_FALSE (model.getSourceById (orphan).isValid());

    const auto referenced = model.addAudioSource (file);
    auto track = model.addAudioTrack ("Audio");
    model.addClip (track, referenced, 0.0, 1.0, "Kept");
    model.discardUnusedAudioSource (referenced);
    CHECK (model.getSourceById (referenced).isValid());

    file.deleteFile();
}

TEST_CASE ("Failed media collection preserves the original source path")
{
    auto source = juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getNonexistentChildFile ("dishsoap-collection-source", ".wav");
    auto notADirectory = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getNonexistentChildFile ("dishsoap-collection-blocker", ".tmp");
    REQUIRE (source.create());
    REQUIRE (notADirectory.create());

    ProjectModel model;
    const auto sourceId = model.addAudioSource (source);
    model.collectMediaInto (notADirectory);
    CHECK (model.getSourceById (sourceId)[ids::file].toString() == source.getFullPathName());

    source.deleteFile();
    notADirectory.deleteFile();
}

TEST_CASE ("Dedicated time range is directional edge-safe and independent")
{
    TimeRangeSelection range;
    CHECK_FALSE (range.isValid());
    range.setFromDrag (8.0, 3.0);
    CHECK (range.start == Approx (3.0));
    CHECK (range.end == Approx (8.0));
    CHECK (range.contains (5.0));
    CHECK (range.edgeNear (3.01, 0.02) == 1);
    CHECK (range.edgeNear (7.99, 0.02) == 2);

    range.moveEdge (1, 9.0);
    CHECK (range.end - range.start == Approx (0.02));
    range.moveEdge (2, 12.0);
    CHECK (range.length() == Approx (4.02));
    range.clear();
    CHECK_FALSE (range.isValid());
}

TEST_CASE ("Arrangement magnets prefer nearby transients without defeating the grid")
{
    using namespace arrangement_snap;
    const std::vector<Candidate> magnets {
        { 0.965, Kind::clipEdge }, { 1.015, Kind::transient }, { 1.40, Kind::transient }
    };

    auto result = choose (1.020, 1.000, 0.080, magnets);
    CHECK (result.time == Approx (1.015));
    CHECK (result.kind == Kind::transient);

    SECTION ("a distant landmark cannot pull an edit away from its grid candidate")
    {
        result = choose (1.020, 1.000, 0.003, magnets);
        CHECK (result.time == Approx (1.000));
        CHECK (result.kind == Kind::grid);
    }

    SECTION ("an exact tie uses the most informative visible landmark")
    {
        result = choose (1.020, 1.000, 0.080,
                         { { 1.000, Kind::clipEdge }, { 1.000, Kind::transient } });
        CHECK (result.kind == Kind::transient);
    }

    SECTION ("Alt-style bypass returns the unclamped raw gesture")
    {
        result = choose (1.020, 1.000, 0.080, magnets, false);
        CHECK (result.time == Approx (1.020));
        CHECK (result.kind == Kind::none);
    }

    SECTION ("an internal transient anchor maps back to the clip start")
    {
        CHECK (startForSnappedAnchor (4.0, 0.375) == Approx (3.625));
        CHECK (startForSnappedAnchor (0.1, 0.375) == Approx (0.0));
    }
}

TEST_CASE ("Multi-clip MIDI mapping preserves song position and unique source ownership")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Keys");
    const auto firstSourceId = model.addMidiSource();
    const auto secondSourceId = model.addMidiSource();
    auto first = model.addClip (track, firstSourceId, 2.0, 4.0, "Verse");
    auto second = model.addClip (track, secondSourceId, 6.0, 4.0, "Chorus");
    auto linked = model.duplicateClipClone (first);
    model.moveClip (linked, 10.0);

    juce::Array<juce::ValueTree> requested { second, linked };
    const auto editable = midi_multiclip::uniqueEditableClips (model, first, requested);
    REQUIRE (editable.size() == 2);
    CHECK (editable[0] == first);
    CHECK (editable[1] == second);

    const double secondSourceTime = 1.25;
    const double editorTime = midi_multiclip::toEditorTime (
        model, first, second, secondSourceTime);
    CHECK (model.midiSourceSecondsToSongSeconds (first, editorTime)
           == Approx (model.midiSourceSecondsToSongSeconds (second, secondSourceTime)));
    CHECK (midi_multiclip::fromEditorTime (model, first, second, editorTime)
           == Approx (secondSourceTime));

    auto firstSource = model.getSourceById (firstSourceId);
    auto secondSource = model.getSourceById (secondSourceId);
    auto firstNote = model.addNote (firstSource, 60, 0.5, 0.25, 0.8f);
    auto secondNote = model.addNote (secondSource, 67, 1.25, 0.5, 0.7f);
    const double firstEditorBefore = midi_multiclip::toEditorTime (
        model, first, first, model.noteStartSeconds (firstNote));
    const double secondEditorBefore = midi_multiclip::toEditorTime (
        model, first, second, model.noteStartSeconds (secondNote));

    model.undo.beginNewTransaction ("Move multi-clip notes");
    for (const auto& pair : { std::pair { firstNote, first }, std::pair { secondNote, second } })
    {
        const double before = midi_multiclip::toEditorTime (
            model, first, pair.second, model.noteStartSeconds (pair.first));
        model.moveNote (pair.first, (int) pair.first[ids::note] + 1,
                        midi_multiclip::fromEditorTime (
                            model, first, pair.second, before + 0.25));
    }
    CHECK (midi_multiclip::toEditorTime (
               model, first, first, model.noteStartSeconds (firstNote))
           == Approx (firstEditorBefore + 0.25));
    CHECK (midi_multiclip::toEditorTime (
               model, first, second, model.noteStartSeconds (secondNote))
           == Approx (secondEditorBefore + 0.25));
    CHECK ((int) firstNote[ids::note] == 61);
    CHECK ((int) secondNote[ids::note] == 68);
    CHECK (firstNote.getParent().getParent() == firstSource);
    CHECK (secondNote.getParent().getParent() == secondSource);
    REQUIRE (model.undo.undo());
    CHECK ((int) firstNote[ids::note] == 60);
    CHECK ((int) secondNote[ids::note] == 67);

    model.addTempoPoint (8.0, 90.0);
    const double acrossTempo = midi_multiclip::toEditorTime (model, first, second, 2.0);
    CHECK (midi_multiclip::fromEditorTime (model, first, second, acrossTempo)
           == Approx (2.0));
}

TEST_CASE ("Dumpster MIDI slots remain editable in the piano roll")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Dumpster keys");
    const auto sourceId = model.addMidiSource();
    auto slot = model.addLauncherSlotRaw (
        track[ids::id].toString(), 0, sourceId, "Session phrase", 2.0);

    const auto editable = midi_multiclip::uniqueEditableClips (model, slot, {});
    REQUIRE (editable.size() == 1);
    CHECK (editable[0] == slot);
    CHECK (model.trackForClip (editable[0]) == track);

    auto source = model.getSourceById (sourceId);
    auto note = model.addNote (source, 64, 0.25, 0.5, 0.8f);
    REQUIRE (note.isValid());
    CHECK (ProjectModel::getNotes (source).indexOf (note) == 0);

    // Even if a future display or hit-test regression hides this Source's
    // notes, the pencil guard still finds the real note instead of stacking
    // another one at the same pitch and start.
    CHECK (midi_multiclip::findNoteAtSourceStart (
               model, source, 64, 0.25) == note);
    CHECK (midi_multiclip::findNoteAtSourceStart (
               model, source, 64, 0.25000001) == note);
    CHECK_FALSE (midi_multiclip::findNoteAtSourceStart (
                     model, source, 65, 0.25).isValid());
    CHECK_FALSE (midi_multiclip::findNoteAtSourceStart (
                     model, source, 64, 0.5).isValid());
}

TEST_CASE ("Partial MIDI sources repair their editable containers and round-trip",
           "[model][midi][persistence][repair]")
{
    ProjectModel model;
    auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    auto track = model.addMidiTrack ("Repair MIDI");
    model.addClip (track, sourceId, 0.0, 2.0, "Repair clip");
    source.removeChild (ProjectModel::getNotes (source), nullptr);
    source.removeChild (ProjectModel::getControllers (source), nullptr);

    // The edit API is also a safe repair boundary: it must never return a note
    // that was left detached from the project tree.
    model.undo.beginNewTransaction ("Repair and add note");
    auto note = model.addNoteBeats (source, 65, 1.5, 0.5, 0.75f);
    REQUIRE (note.isValid());
    REQUIRE (ProjectModel::getNotes (source).isValid());
    CHECK (ProjectModel::getNotes (source).indexOf (note) == 0);
    REQUIRE (model.undo.undo());
    CHECK_FALSE (ProjectModel::getNotes (source).isValid());
    REQUIRE (model.undo.redo());
    REQUIRE (ProjectModel::getNotes (source).isValid());
    CHECK (ProjectModel::getNotes (source).getNumChildren() == 1);

    // Leave both the controller container and one drum variation's note list
    // absent on disk; load-time normalization restores structure without
    // changing the surviving note.
    auto pattern = model.addDrumVariation (source, 0);
    REQUIRE (pattern.isValid());
    pattern.removeChild (ProjectModel::getNotes (pattern), nullptr);
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-midi-structure-repair", ".dishsoap");
    REQUIRE (model.saveTo (file));

    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    const auto repaired = loaded.getSourceById (sourceId);
    REQUIRE (repaired.isValid());
    REQUIRE (ProjectModel::getNotes (repaired).isValid());
    REQUIRE (ProjectModel::getControllers (repaired).isValid());
    CHECK (ProjectModel::getNotes (repaired).getNumChildren() == 1);
    REQUIRE (ProjectModel::getDrumVariation (repaired, 1).isValid());
    CHECK (ProjectModel::getNotes (
               ProjectModel::getDrumVariation (repaired, 1)).isValid());

    // ValueTree handles survive a document replacement but no longer belong
    // to the current project. Editing through one must fail visibly instead of
    // changing detached data that disappears on the next save.
    auto staleSource = repaired;
    auto staleClip = loaded.tracks().getChildWithProperty (ids::name, "Repair MIDI")
                           .getChildWithName (ids::Clips).getChild (0);
    REQUIRE (staleClip.isValid());
    auto staleLane = loaded.getOrCreateControllerLane (staleSource, "cc1");
    REQUIRE (staleLane.isValid());
    auto stalePoint = loaded.addControllerPointBeats (staleLane, 0.0, 0.1f);
    loaded.addControllerPointBeats (staleLane, 0.5, 0.5f);
    loaded.addControllerPointBeats (staleLane, 1.0, 0.9f);
    REQUIRE (stalePoint.isValid());
    auto staleNote = ProjectModel::getNotes (staleSource).getChild (0);
    auto staleExpression = loaded.addNoteExpressionPoint (
        staleNote, "pressure", 0.25, 0.5f);
    REQUIRE (staleExpression.isValid());
    auto staleClipPoint = loaded.addClipAutomationPoint (
        staleClip, ids::gainDb.toString(), 0.5, -3.0f);
    REQUIRE (staleClipPoint.isValid());
    auto staleTrack = staleClip.getParent().getParent();
    auto staleTrackLane = loaded.getOrCreateLane (staleTrack, ids::gainDb);
    REQUIRE (staleTrackLane.isValid());
    const int staleNoteCount = ProjectModel::getNotes (staleSource).getNumChildren();
    const auto staleSourceBefore = staleSource.toXmlString();
    const auto staleClipBefore = staleClip.toXmlString();
    REQUIRE (loaded.loadFrom (file));
    CHECK_FALSE (staleSource.isAChildOf (loaded.state));
    CHECK_FALSE (loaded.addNoteBeats (staleSource, 72, 0.0, 1.0, 0.8f).isValid());
    CHECK_FALSE (loaded.duplicateNoteBeats (
                     staleSource, ProjectModel::getNotes (staleSource).getChild (0), 2.0)
                     .isValid());
    CHECK_FALSE (loaded.getOrCreateControllerLane (staleSource, "cc7").isValid());
    CHECK_FALSE (loaded.addAutomationPoint (staleLane, 0.5, 0.5f).isValid());
    CHECK_FALSE (loaded.getOrCreateLane (staleTrack, ids::pan).isValid());
    CHECK_FALSE (loaded.getOrCreateClipLane (staleClip, ids::pan.toString()).isValid());
    CHECK_FALSE (loaded.addClipAutomationPoint (
                     staleClip, ids::gainDb.toString(), 1.0, -6.0f).isValid());
    CHECK_FALSE (loaded.addControllerPointBeats (staleLane, 0.5, 0.5f).isValid());
    loaded.moveAutomationPoint (stalePoint, 2.0, 1.0f);
    loaded.setAutomationPointCurve (stalePoint, 1.0f);
    loaded.writeAutomationPoint (staleLane, 0.5, 0.5f, 0.25);
    loaded.clearLanePointsInRange (staleLane, 0.0, 2.0);
    CHECK (loaded.thinControllerLane (staleLane, 1.0f) == 0);
    loaded.removeAutomationPoint (stalePoint);
    loaded.moveClipAutomationPoint (staleClip, staleClipPoint, 1.0, -12.0f);
    loaded.clearClipAutomationLane (staleClip, ids::gainDb.toString());
    loaded.moveNoteBeats (staleNote, 80, 8.0);
    loaded.resizeNoteBeats (staleNote, 4.0);
    loaded.setNoteVelocity (staleNote, 0.1f);
    loaded.setNoteChannel (staleNote, 12);
    loaded.setNoteProbability (staleNote, 0.25);
    loaded.setNoteRatchet (staleNote, 4);
    loaded.setNoteCondition (staleNote, music::NoteCondition::fill);
    CHECK_FALSE (loaded.splitNote (staleNote, 1.6).isValid());
    loaded.moveNoteExpressionPoint (staleExpression, 0.1, 1.0f);
    loaded.removeNoteExpressionPoint (staleExpression);
    loaded.clearNoteExpression (staleNote, "pressure");
    loaded.removeNote (staleNote);
    CHECK_FALSE (loaded.addDrumVariation (staleSource, 0).isValid());
    loaded.removeDrumVariation (staleSource, 1);
    loaded.setDrumPatternChain (staleClip, { 1 });
    loaded.setDrumPatternEdit (staleClip, 1);
    loaded.setMidiClipSourceLengthSeconds (staleClip, 8.0, &loaded.undo);
    loaded.setMidiClipSourceLoopLengthSeconds (staleClip, 4.0);
    CHECK (ProjectModel::getNotes (staleSource).getNumChildren() == staleNoteCount);
    CHECK (staleSource.toXmlString() == staleSourceBefore);
    CHECK (staleClip.toXmlString() == staleClipBefore);

    auto currentSource = loaded.getSourceById (sourceId);
    auto currentNote = loaded.addNoteBeats (currentSource, 72, 0.0, 1.0, 0.8f);
    CHECK (currentNote.isValid());
    CHECK (ProjectModel::getNotes (currentSource).getNumChildren() == 2);
    file.deleteFile();
}

TEST_CASE ("MIDI load repair rejects phantom events and clamps surviving data",
           "[model][midi][persistence][repair]")
{
    ProjectModel model;
    const auto sourceId = model.addMidiSource();
    auto source = model.getSourceById (sourceId);
    auto note = model.addNoteBeats (source, 64, 1.0, 0.5, 0.8f);
    REQUIRE (note.isValid());

    // Simulate a partial/hand-edited file. Only a real, complete Note may
    // become audible after reload; stray children and zero-length fragments
    // must not turn into default notes at time zero.
    note.setProperty (ids::note, 200, nullptr);
    note.setProperty (ids::start, -2.0, nullptr);
    note.setProperty (ids::velocity, 2.0, nullptr);
    juce::ValueTree incomplete (ids::Note);
    incomplete.setProperty (ids::start, 4.0, nullptr);
    incomplete.setProperty (ids::length, 1.0, nullptr);
    ProjectModel::getNotes (source).appendChild (incomplete, nullptr);
    juce::ValueTree zeroLength (ids::Note);
    zeroLength.setProperty (ids::note, 72, nullptr);
    zeroLength.setProperty (ids::start, 4.0, nullptr);
    zeroLength.setProperty (ids::length, 0.0, nullptr);
    ProjectModel::getNotes (source).appendChild (zeroLength, nullptr);
    ProjectModel::getNotes (source).appendChild (juce::ValueTree (ids::Point), nullptr);

    auto expression = model.addNoteExpressionPoint (note, "pressure", 0.25, 0.5f);
    REQUIRE (expression.isValid());
    expression.getParent().appendChild (juce::ValueTree (ids::Point), nullptr);
    juce::ValueTree earlierExpression (ids::Point);
    earlierExpression.setProperty (ids::time, 0.1, nullptr);
    earlierExpression.setProperty (ids::value, 0.25f, nullptr);
    expression.getParent().appendChild (earlierExpression, nullptr);
    ProjectModel::getNoteExpressions (note).appendChild (
        juce::ValueTree (ids::Point), nullptr);

    auto controller = model.getOrCreateControllerLane (source, "cc74");
    model.addControllerPointBeats (controller, 0.5, 0.75f);
    juce::ValueTree incompleteController (ids::Point);
    incompleteController.setProperty (ids::time, 0.75, nullptr);
    controller.appendChild (incompleteController, nullptr);
    juce::ValueTree earlierController (ids::Point);
    earlierController.setProperty (ids::time, 0.25, nullptr);
    earlierController.setProperty (ids::value, 0.25f, nullptr);
    controller.appendChild (earlierController, nullptr);
    ProjectModel::getControllers (source).appendChild (
        juce::ValueTree (ids::Point), nullptr);

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-midi-event-repair", ".dishsoap");
    REQUIRE (model.saveTo (file));
    ProjectModel loaded;
    REQUIRE (loaded.loadFrom (file));
    auto repaired = loaded.getSourceById (sourceId);
    auto repairedNotes = ProjectModel::getNotes (repaired);
    REQUIRE (repairedNotes.getNumChildren() == 1);
    auto repairedNote = repairedNotes.getChild (0);
    CHECK ((int) repairedNote[ids::note] == 127);
    CHECK ((double) repairedNote[ids::start] == Approx (0.0));
    CHECK ((double) repairedNote[ids::length] == Approx (0.5));
    CHECK ((double) repairedNote[ids::velocity] == Approx (1.0));
    auto repairedExpression = ProjectModel::getNoteExpressionLane (repairedNote, "pressure");
    REQUIRE (repairedExpression.getNumChildren() == 2);
    CHECK (ProjectModel::getNoteExpressions (repairedNote).getNumChildren() == 1);
    CHECK ((double) repairedExpression.getChild (0)[ids::time] == Approx (0.1));
    CHECK ((double) repairedExpression.getChild (1)[ids::time] == Approx (0.25));
    auto repairedController = ProjectModel::getControllerLane (repaired, "cc74");
    REQUIRE (repairedController.getNumChildren() == 2);
    CHECK (ProjectModel::getControllers (repaired).getNumChildren() == 1);
    CHECK ((double) repairedController.getChild (0)[ids::time] == Approx (0.25));
    CHECK ((double) repairedController.getChild (1)[ids::time] == Approx (0.5));
    file.deleteFile();
}

TEST_CASE ("MIDI logical filters and scalar transforms are bounded and deterministic")
{
    using namespace midi_transform;

    Filter filter;
    filter.pitchLow = 72;
    filter.pitchHigh = 48;       // reversed user input is accepted
    filter.velocityLow = 110;
    filter.velocityHigh = 40;
    filter.channel = 3;
    filter.songStartMin = 8.0;
    filter.songStartMax = 4.0;
    filter.lengthStepsMin = 4.0;
    filter.lengthStepsMax = 1.0;
    filter.normalise();
    CHECK (filter.pitchLow == 48);
    CHECK (filter.pitchHigh == 72);
    CHECK (filter.velocityLow == 40);
    CHECK (filter.velocityHigh == 110);
    CHECK (filter.songStartMin == Approx (4.0));
    CHECK (filter.songStartMax == Approx (8.0));
    CHECK (filter.lengthStepsMin == Approx (1.0));
    CHECK (filter.lengthStepsMax == Approx (4.0));

    const NoteFacts note { 60, 96, 3, 6.0, 2.0, 0.5 };
    CHECK (matches (filter, note));
    auto outside = note;
    outside.pitch = 73;
    CHECK_FALSE (matches (filter, outside));
    outside = note;
    outside.velocity = 20;
    CHECK_FALSE (matches (filter, outside));
    outside = note;
    outside.channel = 4;
    CHECK_FALSE (matches (filter, outside));
    outside = note;
    outside.songStart = 9.0;
    CHECK_FALSE (matches (filter, outside));
    outside = note;
    outside.lengthSteps = 0.5;
    CHECK_FALSE (matches (filter, outside));

    CHECK (applyScalar (Action::transpose, note, 12.0, 0.25).pitch == 72);
    CHECK (applyScalar (Action::transpose, note, 90.0, 0.25).pitch == 127);
    CHECK (applyScalar (Action::addVelocity, note, -20.0, 0.25).velocity == 76);
    CHECK (applyScalar (Action::setVelocity, note, 200.0, 0.25).velocity == 127);
    CHECK (applyScalar (Action::scaleVelocityPercent, note, 50.0, 0.25).velocity == 48);
    CHECK (applyScalar (Action::setLengthSteps, note, 3.0, 0.25).lengthSeconds
           == Approx (0.75));
    CHECK (applyScalar (Action::setLengthSteps, note, 0.0, 0.25).lengthSeconds
           == Approx (0.01));
    CHECK (applyScalar (Action::setChannel, note, 20.0, 0.25).channel == 16);
    CHECK (applyScalar (Action::mirrorPitch, note, 64.0, 0.25).pitch == 68);
    CHECK (quantizedStart (1.13, 0.25) == Approx (1.25));
    CHECK (quantizedStart (-0.13, 0.25) == Approx (-0.25));
    CHECK (reversedStart (2.0, 1.0, 5.0) == Approx (4.0));
    CHECK (reversedStart (3.0, 1.0, 5.0) == Approx (3.0));
}

TEST_CASE ("Project chord track stores tempo-safe regions and resolves harmony")
{
    using namespace chord_track;

    CHECK (displayName (0, Quality::major, 0) == "C");
    CHECK (displayName (0, Quality::major7, 1) == "Cmaj7/E");
    CHECK (displayName (9, Quality::minor7, 0) == "Am7");
    CHECK (pitchClasses (7, Quality::dominant7)
           == std::vector<int> { 7, 11, 2, 5 });
    CHECK (nearestPitch (61, 0, Quality::major) == 60);
    CHECK (nearestPitch (66, 0, Quality::major) == 67);
    CHECK (clampedMoveStart (-2.0, 1.0, 0.0, -1.0) == Approx (0.0));
    CHECK (clampedMoveStart (5.0, 2.0, 1.0, 6.0) == Approx (4.0));

    const auto cMajor = detect ({ 60, 64, 67, 72 });
    REQUIRE (cMajor.valid);
    CHECK (cMajor.root == 0);
    CHECK (cMajor.quality == Quality::major);
    CHECK (cMajor.confidence == Approx (1.0));
    const auto aMinor7 = detect ({ 45, 48, 52, 55 });
    REQUIRE (aMinor7.valid);
    CHECK (aMinor7.root == 9);
    CHECK (aMinor7.quality == Quality::minor7);

    ProjectModel model;
    auto first = model.addChord (0.0, 4.0, 0, "major");
    REQUIRE (first.isValid());
    CHECK (model.chords().getNumChildren() == 1);
    CHECK (model.chordStartSeconds (first) == Approx (0.0));
    CHECK (model.chordLengthSeconds (first) == Approx (4.0));
    CHECK (model.chordAtSeconds (3.99) == first);
    CHECK_FALSE (model.chordAtSeconds (4.0).isValid());

    // Inserting inside a region trims it, keeping one unambiguous harmony.
    auto second = model.addChord (2.0, 2.0, 7, "7", 1);
    REQUIRE (second.isValid());
    CHECK (model.chordLengthSeconds (first) == Approx (2.0));
    CHECK (model.chordAtSeconds (1.0) == first);
    CHECK (model.chordAtSeconds (2.0) == second);
    CHECK ((int) second[ids::inversion] == 1);

    // Writing new harmony on an existing boundary replaces it instead of
    // leaving two contradictory regions at the same song position.
    auto replacement = model.addChord (2.0, 1.0, 2, "minor");
    CHECK_FALSE (second.getParent().isValid());
    CHECK (model.chordAtSeconds (2.0) == replacement);
    second = replacement;

    model.undo.beginNewTransaction ("Edit chord");
    model.setChordDefinition (second, 9, "min7", 9, "Turnaround");
    CHECK ((int) second[ids::root] == 9);
    CHECK (second[ids::quality].toString() == "min7");
    CHECK ((int) second[ids::inversion] == 3); // clamped to the four-note chord
    CHECK (second[ids::name].toString() == "Turnaround");

    // Stored beat positions remain musical when a later tempo map re-times song seconds.
    CHECK ((double) second[ids::time] == Approx (4.0));
    model.addTempoPoint (2.0, 60.0);
    CHECK (model.chordStartSeconds (second)
           == Approx (model.beatsToSeconds (4.0)));

    model.undo.beginNewTransaction ("Move chord");
    model.setChordSpanSeconds (second, 5.0, 1.5);
    CHECK (model.chords().getChild (model.chords().getNumChildren() - 1) == second);
    CHECK (model.chordStartSeconds (second) == Approx (5.0));
    CHECK (model.chordLengthSeconds (second) == Approx (1.5));
    REQUIRE (model.undo.undo());
    CHECK (model.chordStartSeconds (second)
           == Approx (model.beatsToSeconds (4.0)));

    ProjectModel editModel;
    auto spanning = editModel.addChord (0.0, 4.0, 0, "major");
    auto later = editModel.addChord (6.0, 2.0, 7, "major");
    editModel.insertTime (2.0, 1.0);
    CHECK (editModel.chordStartSeconds (spanning) == Approx (0.0));
    CHECK (editModel.chordLengthSeconds (spanning) == Approx (5.0));
    CHECK (editModel.chordStartSeconds (later) == Approx (7.0));

    // A cut trims a crossing chord, deletes an enclosed one, and closes the
    // project-level lane by the same duration as audio and MIDI clips.
    auto removed = editModel.addChord (5.25, 0.5, 2, "minor");
    editModel.removeTime (4.0, 6.0);
    CHECK (editModel.chordLengthSeconds (spanning) == Approx (4.0));
    CHECK_FALSE (removed.getParent().isValid());
    CHECK (editModel.chordStartSeconds (later) == Approx (5.0));
}

TEST_CASE ("Browser saved searches and manual collections round-trip safely")
{
    using namespace browser;

    SavedItem search;
    search.id = "search-1";
    search.name = "Dark & punchy";
    search.kind = SavedKind::smartSearch;
    search.mode = 0;
    search.folder = "/Library/Samples & Loops";
    search.query = "kick 909";
    search.tag = "dark";
    search.recursive = true;

    SavedItem collection;
    collection.id = "collection-1";
    collection.name = "Current set";
    collection.kind = SavedKind::collection;
    collection.mode = 0;
    collection.files.addArray ({ "/Samples/Kick.wav", "/Samples/Snare.wav",
                                 "/Samples/Kick.wav" });

    const auto xml = serialise ({ search, collection });
    CHECK (xml.contains ("BROWSER_SAVED_ITEMS"));
    const auto restored = deserialise (xml);
    REQUIRE (restored.size() == 2);
    CHECK (restored[0].name == search.name);
    CHECK (restored[0].folder == search.folder);
    CHECK (restored[0].query == search.query);
    CHECK (restored[0].tag == search.tag);
    CHECK (restored[0].recursive);
    CHECK (restored[1].kind == SavedKind::collection);
    REQUIRE (restored[1].files.size() == 2);
    CHECK (restored[1].files[0] == "/Samples/Kick.wav");
    CHECK (restored[1].files[1] == "/Samples/Snare.wav");
    CHECK (findById (restored, "search-1") == &restored[0]);
    CHECK (findById (restored, "missing") == nullptr);
}

TEST_CASE ("Browser saved-item parser rejects malformed and duplicate records")
{
    using namespace browser;

    CHECK (deserialise ("not xml").empty());
    CHECK (deserialise ("<BROWSER_SAVED_ITEMS protocol=\"999\"/>").empty());

    const juce::String xml =
        "<BROWSER_SAVED_ITEMS protocol=\"1\">"
        "<ITEM id=\"same\" name=\"First\" kind=\"smart\" mode=\"0\" folder=\"/A\"/>"
        "<ITEM id=\"same\" name=\"Duplicate\" kind=\"smart\" mode=\"0\" folder=\"/B\"/>"
        "<ITEM id=\"bad-mode\" name=\"Bad\" kind=\"smart\" mode=\"4\" folder=\"/C\"/>"
        "<ITEM id=\"no-folder\" name=\"Bad\" kind=\"smart\" mode=\"0\"/>"
        "<ITEM id=\"manual\" name=\"Manual\" kind=\"collection\" mode=\"1\">"
        "<FILE path=\"/Preset/A.dishsoappreset\"/><FILE path=\"/Preset/A.dishsoappreset\"/>"
        "</ITEM></BROWSER_SAVED_ITEMS>";
    const auto restored = deserialise (xml);
    REQUIRE (restored.size() == 2);
    CHECK (restored[0].name == "First");
    CHECK (restored[1].name == "Manual");
    REQUIRE (restored[1].files.size() == 1);
}

TEST_CASE ("Launcher follow actions are bounded, undoable project data", "[model][launcher]")
{
    ProjectModel model;
    const auto track = model.addMidiTrack ("Performance");
    const auto source = model.addMidiSource();
    auto slot = model.addLauncherSlotRaw (
        track[ids::id].toString(), 3, source, "Verse", 2.0);

    CHECK (ProjectModel::getLauncherFollowAction (slot) == LauncherFollowAction::none);
    CHECK (ProjectModel::getLauncherFollowLoops (slot) == 1);
    CHECK (ProjectModel::getLauncherFollowChance (slot) == Approx (1.0));
    CHECK (ProjectModel::getLauncherFollowTarget (slot) == -1);

    model.undo.beginNewTransaction ("Set follow action");
    model.setLauncherFollowAction (slot, LauncherFollowAction::target, 999, -0.5, -8);
    CHECK (ProjectModel::getLauncherFollowAction (slot) == LauncherFollowAction::target);
    CHECK (ProjectModel::getLauncherFollowLoops (slot) == 64);
    CHECK (ProjectModel::getLauncherFollowChance (slot) == Approx (0.0));
    CHECK (ProjectModel::getLauncherFollowTarget (slot) == 0);

    auto xml = model.state.createXml();
    REQUIRE (xml != nullptr);
    CHECK (xml->toString().contains ("followAction"));
    CHECK (xml->toString().contains ("followLoops"));
    CHECK (xml->toString().contains ("followChance"));
    CHECK (xml->toString().contains ("followTarget"));

    REQUIRE (model.undo.undo());
    CHECK (ProjectModel::getLauncherFollowAction (slot) == LauncherFollowAction::none);
    CHECK (ProjectModel::getLauncherFollowLoops (slot) == 1);
    CHECK (ProjectModel::getLauncherFollowChance (slot) == Approx (1.0));
    CHECK (ProjectModel::getLauncherFollowTarget (slot) == -1);

    slot.setProperty (ids::followAction, 999, nullptr);
    CHECK (ProjectModel::getLauncherFollowAction (slot) == LauncherFollowAction::target);
}

#include "FeedbackReport.h"

TEST_CASE ("Bug reports carry the version and system details, nothing personal", "[feedback]")
{
    dishsoap::feedback::SystemInfo info;
    info.appVersion = "0.1.0";
    info.packageKind = "AppImage";
    info.operatingSystem = "Ubuntu 24.04.1 LTS (kernel 6.8.0-45-generic)";
    info.cpuArchitecture = "x86_64";
    info.audioBackend = "ALSA";
    info.sampleRate = 48000.0;
    info.bufferSize = 512;

    const auto text = dishsoap::feedback::describe (info);
    CHECK (text == "Dish Soap 0.1.0 (AppImage)\n"
                   "OS: Ubuntu 24.04.1 LTS (kernel 6.8.0-45-generic), x86_64\n"
                   "Audio: ALSA, 48000 Hz, 512 samples");

    // The form's field ids (.github/ISSUE_TEMPLATE/bug_report.yml) are filled
    // in, encoded, and the link stays well under browsers' URL limits.
    const auto url = dishsoap::feedback::bugReportUrl (info).toString (true);
    CHECK (url.startsWith ("https://github.com/Dish-Soap-Apps/DishSoapDaw/issues/new?"));
    CHECK (url.contains ("template=bug_report.yml"));
    CHECK (url.contains ("version=0.1.0"));
    CHECK (url.contains ("system=Dish%20Soap%200.1.0"));
    CHECK_FALSE (url.contains ("\n"));
    CHECK (url.length() < 1000);

    info.audioBackend = {};
    CHECK (dishsoap::feedback::describe (info).endsWith ("Audio: no device open"));
    CHECK (dishsoap::feedback::feedbackUrl().toString (false)
           == "https://github.com/Dish-Soap-Apps/DishSoapDaw/discussions");

    // Live values: a real OS name, and a known package kind.
    CHECK (dishsoap::feedback::operatingSystemName().isNotEmpty());
    CHECK (juce::StringArray { "AppImage", "release archive", "built from source" }
               .contains (dishsoap::feedback::packageKind (
                   juce::File::getSpecialLocation (juce::File::currentExecutableFile))));
}

TEST_CASE ("Stem export includes instruments that can play without clips", "[export]")
{
    // A Beats track that plays its own pattern has no clips. It was left out,
    // so the stems did not add up to the song.
    ProjectModel model;
    while (model.tracks().getNumChildren() > 0)
        model.tracks().removeChild (0, nullptr);
    const auto withClip = [] (juce::ValueTree track)
    {
        track.getOrCreateChildWithName (ids::Clips, nullptr).appendChild (juce::ValueTree (ids::Clip), nullptr);
        return track;
    };
    const auto withInstrument = [&model] (juce::ValueTree track)
    {
        model.addPlugin (track, "<instrument/>", "Instrument", pluginslot::instrument);
        return track;
    };
    withInstrument (model.addMidiTrack ("Beats pattern"));
    withInstrument (withClip (model.addMidiTrack ("Bass")));
    model.addMidiTrack ("No instrument");
    auto off = withInstrument (model.addMidiTrack ("Switched off"));
    model.setPluginEnabled (ProjectModel::getInstrument (off), false);
    auto effectOnly = model.addMidiTrack ("Effect only");
    model.addPlugin (effectOnly, "<effect/>", "Effect", pluginslot::audiofx);
    model.addBusTrack ("Bus");
    withInstrument (withClip (model.addMidiTrack ("Lead")));
    model.addReturnTrack ("Reverb");

    const auto names = [&model] (int group)
    {
        juce::StringArray result;
        for (const auto& choice : chooseStems (model.tracks(), group))
        {
            CHECK (model.tracks().getChild (choice.trackIndex) == choice.track);
            result.add (choice.track[ids::name].toString() + (choice.bus ? " [bus]" : "")
                        + (choice.onlyIfAudible ? " [if audible]" : ""));
        }
        return result.joinIntoString (", ");
    };
    // Tracks with clips keep their numbers; those without come after them.
    CHECK (names (0) == "Bass, Lead, Beats pattern [if audible]");
    CHECK (names (1) == "Bus [bus], Reverb [bus]");
    CHECK (names (2) == "Bass, Bus [bus], Lead, Reverb [bus], Beats pattern [if audible]");
}

TEST_CASE ("MIDI export preserves full authored note length for non-ratcheted notes", "[model][export][midi]")
{
    ProjectModel model;
    auto track = model.addMidiTrack ("Lead");
    const auto srcId = model.addMidiSource();
    auto src = model.getSourceById (srcId);
    // 1.0 quarter note (ratchet = 1) + 1.0 quarter note with ratchet = 2
    model.addNoteBeats (src, 60, 0.0, 1.0, 0.8f);
    auto ratcheted = model.addNoteBeats (src, 64, 2.0, 1.0, 0.8f);
    model.setNoteRatchet (ratcheted, 2);
    model.addClip (track, srcId, 0.0, model.beatsToSeconds (4.0), "Part");

    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getNonexistentChildFile ("dishsoap-midi-full-length", ".mid");
    REQUIRE (midiexport::writeProject (model, file));

    juce::FileInputStream in (file);
    REQUIRE (in.openedOk());
    juce::MidiFile mf;
    REQUIRE (mf.readFrom (in));
    const double ppq = (double) mf.getTimeFormat();
    REQUIRE (ppq > 0.0);

    double c4On = -1.0, c4Off = -1.0;
    int e4Count = 0;
    for (int t = 0; t < mf.getNumTracks(); ++t)
    {
        const auto* seq = mf.getTrack (t);
        for (int i = 0; i < seq->getNumEvents(); ++i)
        {
            const auto& msg = seq->getEventPointer (i)->message;
            const double beats = msg.getTimeStamp() / ppq;
            if (msg.isNoteOn() && msg.getNoteNumber() == 60) c4On = beats;
            if (msg.isNoteOff() && msg.getNoteNumber() == 60) c4Off = beats;
            if (msg.isNoteOn() && msg.getNoteNumber() == 64) ++e4Count;
        }
    }
    CHECK (c4On == Approx (0.0));
    CHECK (c4Off == Approx (1.0));   // exact 100%, NOT 0.9!
    CHECK (e4Count == 2);
    file.deleteFile();
}

TEST_CASE ("Audio clip tempo anchors use local tempo at clip start across tempo changes",
           "[model][tempo]")
{
    ProjectModel model;
    model.setBpm (120.0);
    model.addTempoPoint (4.0, 90.0);   // 90 BPM from beat 4 onward
    auto track = model.tracks().getChild (0);
    const auto srcId = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/local-tempo.wav"));
    const double afterChange = model.beatsToSeconds (6.0);

    auto clip = model.addClip (track, srcId, afterChange, 2.0, "Late clip");
    CHECK ((double) clip[ids::originalBpm] == Approx (90.0));

    model.setClipFollowTempo (clip, false);
    model.setClipFollowTempo (clip, true);
    CHECK ((double) clip[ids::originalBpm] == Approx (90.0));

    // Launcher slot without originalBpm falls back to local tempo when placed.
    auto slot = model.addLauncherSlot (clip, track[ids::id].toString(), 0);
    slot.removeProperty (ids::originalBpm, nullptr);
    auto placed = model.placeLauncherSlot (slot, track, afterChange, true);
    REQUIRE (placed.isValid());
    CHECK ((double) placed[ids::originalBpm] == Approx (90.0));
}

TEST_CASE ("Looped audio split keeps phase and disables looping on mid-cycle right halves",
           "[model][split][loop]")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto srcId = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/loop-split.wav"));
    // 6 s clip with a 2 s loop (3 cycles), followTempo off so source == output 1:1.
    auto clip = model.addClip (track, srcId, 0.0, 6.0, "Loop");
    model.setClipFollowTempo (clip, false);
    model.setClipLoopLengthSeconds (clip, 2.0);

    SECTION ("exact loop-boundary split preserves phase 0 and keeps looping")
    {
        auto right = model.splitClip (clip, 2.0);
        REQUIRE (right.isValid());
        CHECK (model.clipOffsetSeconds (right) == Approx (0.0));
        CHECK (model.clipLoopLengthSeconds (right) == Approx (2.0));
    }

    SECTION ("mid-cycle split folds audio phase and clears loopLength on right half")
    {
        auto right = model.splitClip (clip, 3.0);   // 1 s into 2nd cycle
        REQUIRE (right.isValid());
        CHECK (model.clipOffsetSeconds (right) == Approx (1.0));
        CHECK (model.clipLoopLengthSeconds (right) == Approx (0.0));
    }
}

TEST_CASE ("Auto-crossfade clears sole/boundary auto fades, preserves manual fades and clamps overlap",
           "[model][crossfade]")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto srcId = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/xfade.wav"));
    auto a = model.addClip (track, srcId, 0.0, 4.0, "A");
    auto b = model.addClip (track, srcId, 1.0, 0.5, "B");   // completely inside A!

    // Overlap exceeds B's length (3.0 s > 0.5 s): must clamp to 0.5 s.
    model.applyAutoCrossfades (track);
    CHECK (model.clipFadeOutSeconds (a) == Approx (0.5));
    CHECK (model.clipFadeInSeconds  (b) == Approx (0.5));

    // Removing B leaves A as sole clip: its stale autoFadeOut must clear.
    model.removeClip (b);
    model.applyAutoCrossfades (track);
    CHECK (model.clipFadeOutSeconds (a) == Approx (0.0));
    CHECK_FALSE ((bool) a.getProperty (ids::autoFadeOut, false));

    // Manual fade is NOT overwritten when a new clip overlaps.
    model.setClipFades (a, 0.0, 0.25, false);
    auto c = model.addClip (track, srcId, 3.0, 2.0, "C");
    model.applyAutoCrossfades (track);
    CHECK (model.clipFadeOutSeconds (a) == Approx (0.25));   // manual fade preserved
    CHECK (model.clipFadeInSeconds  (c) == Approx (1.0));    // auto fade applied to C
}

TEST_CASE ("insertTime and removeTime shift and cut Master track automation",
           "[model][automation][master]")
{
    ProjectModel model;
    model.setBpm (120.0);
    auto lane = model.getOrCreateLane (model.master(), ids::masterGainDb);
    model.addAutomationPoint (lane, 0.0, 0.0f);
    model.addAutomationPoint (lane, 2.0, -6.0f);
    model.addAutomationPoint (lane, 4.0, -12.0f);

    // Insert 1.0 s (2 beats) at t = 1.0 s -> points at 2.0 and 4.0 move to 3.0 and 5.0.
    model.insertTime (1.0, 1.0);
    REQUIRE (lane.getNumChildren() == 3);
    CHECK (model.pointTimeSeconds (lane.getChild (0)) == Approx (0.0));
    CHECK (model.pointTimeSeconds (lane.getChild (1)) == Approx (3.0));
    CHECK (model.pointTimeSeconds (lane.getChild (2)) == Approx (5.0));

    // Cut [1.0, 3.0) -> point at 5.0 moves back to 3.0, join at 1.0 has -6 dB.
    model.removeTime (1.0, 3.0);
    CHECK (model.pointTimeSeconds (lane.getChild (lane.getNumChildren() - 1)) == Approx (3.0));
}

TEST_CASE ("pasteClipboard skips VCA and Folder tracks and glueClips preserves score metadata",
           "[model][clipboard][glue][score]")
{
    ProjectModel model;
    auto midiTrack = model.addMidiTrack ("Keys");
    auto vca = model.addVcaTrack ("VCA");
    auto folder = model.addFolderTrack ("Folder");
    const auto srcId = model.addMidiSource();
    auto src = model.getSourceById (srcId);
    auto note = model.addNoteBeats (src, 60, 0.0, 1.0, 0.8f);
    note.setProperty (ids::scoreVoice, 1, nullptr);
    note.setProperty (ids::scoreStaff, 1, nullptr);
    note.setProperty (ids::scoreBeamGroup, 7, nullptr);
    note.setProperty (ids::scoreTuplets, "1:3:2", nullptr);
    note.setProperty (ids::scoreSlurs, "4", nullptr);
    note.setProperty (ids::scoreText, "dolce", nullptr);
    note.setProperty (ids::scoreTextPlacement, "above", nullptr);
    note.setProperty (ids::scoreArticulation, "staccato", nullptr);
    note.setProperty (ids::scoreDynamic, "pp", nullptr);

    auto c1 = model.addClip (midiTrack, srcId, 0.0, model.beatsToSeconds (2.0), "A");
    auto c2 = model.addClip (midiTrack, srcId, model.beatsToSeconds (2.0), model.beatsToSeconds (2.0), "B");

    // pasteClipboard must reject VCA and Folder tracks.
    model.copyClipsToClipboard ({ c1 });
    CHECK (model.pasteClipboard (vca, 0.0).isEmpty());
    CHECK (model.pasteClipboard (folder, 0.0).isEmpty());

    // glueClips preserves all 9 score notation properties.
    auto glued = model.glueClips ({ c1, c2 });
    REQUIRE (glued.isValid());
    auto gluedNotes = ProjectModel::getNotes (model.getSourceById (glued[ids::contentRef]));
    REQUIRE (gluedNotes.getNumChildren() == 2);
    auto first = gluedNotes.getChild (0);
    CHECK ((int) first[ids::scoreVoice] == 1);
    CHECK ((int) first[ids::scoreStaff] == 1);
    CHECK ((int) first[ids::scoreBeamGroup] == 7);
    CHECK (first[ids::scoreTuplets].toString() == "1:3:2");
    CHECK (first[ids::scoreSlurs].toString() == "4");
    CHECK (first[ids::scoreText].toString() == "dolce");
    CHECK (first[ids::scoreTextPlacement].toString() == "above");
    CHECK (first[ids::scoreArticulation].toString() == "staccato");
    CHECK (first[ids::scoreDynamic].toString() == "pp");
}

TEST_CASE ("compTakeRange and sliceAudioClipToNewTracks rebase clip automation and replaceClipRegion strips vocal edits",
           "[model][automation][takes][vocal]")
{
    ProjectModel model;
    auto track = model.tracks().getChild (0);
    const auto srcId = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/take-auto.wav"));
    auto clip = model.addClip (track, srcId, 1.0, 4.0, "Take");
    model.addClipAutomationPoint (clip, ids::gainDb.toString(), 2.0, -6.0f);

    // sliceAudioClipToNewTracks rebases automation point at local 2.0s to 0.0s in slice starting at +2.0s.
    std::vector<sliceplan::Segment> segs { { 0.0, 2.0, 36 }, { 2.0, 2.0, 37 } };
    auto sliced = model.sliceAudioClipToNewTracks (clip, segs);
    REQUIRE (sliced.size() == 2);
    auto secondSlice = sliced[1].getChildWithName (ids::Clips).getChild (0);
    auto lane = ProjectModel::getClipLane (secondSlice, ids::gainDb.toString());
    REQUIRE (lane.isValid());
    REQUIRE (lane.getNumChildren() == 1);
    CHECK (model.clipAutomationPointSeconds (secondSlice, lane.getChild (0)) == Approx (0.0));

    // replaceClipRegionWithRender strips stale VocalPitchEdits / VocalNoteStructure.
    auto vocalClip = model.addClip (track, srcId, 0.0, 2.0, "Vox");
    vocalClip.appendChild (juce::ValueTree (ids::VocalPitchEdits), nullptr);
    vocalClip.appendChild (juce::ValueTree (ids::VocalNoteStructure), nullptr);
    auto replaced = model.replaceClipRegionWithRender (
        vocalClip, juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/rendered-vox.wav"), 0.0, 2.0);
    REQUIRE (replaced.isValid());
    CHECK_FALSE (replaced.getChildWithName (ids::VocalPitchEdits).isValid());
    CHECK_FALSE (replaced.getChildWithName (ids::VocalNoteStructure).isValid());
}

TEST_CASE ("Track external MIDI output and hardware audio insert persist, clamp, and undo/redo",
           "[model][hardware-io]")
{
    ProjectModel model;
    auto audioTrack  = model.tracks().getChild (0);
    auto midiTrack   = model.addMidiTrack ("Hardware Synth");
    auto busTrack    = model.addBusTrack ("Drum Bus");
    auto vcaTrack    = model.addVcaTrack ("VCA");
    auto folderTrack = model.addFolderTrack ("Folder");

    // External MIDI output: MIDI tracks only, channel clamped 0..16, undoable, XML round-trip.
    model.undo.beginNewTransaction ("Set MIDI Out");
    model.setTrackMidiOutput (midiTrack, "hw-midi-port-1", 22);
    CHECK (ProjectModel::getTrackMidiOutDevice (midiTrack) == "hw-midi-port-1");
    CHECK (ProjectModel::getTrackMidiOutChannel (midiTrack) == 16);

    // Non-MIDI tracks ignore external MIDI output.
    model.setTrackMidiOutput (audioTrack, "hw-midi-port-1", 3);
    CHECK (ProjectModel::getTrackMidiOutDevice (audioTrack).isEmpty());

    REQUIRE (model.undo.undo());
    CHECK (ProjectModel::getTrackMidiOutDevice (midiTrack).isEmpty());
    CHECK (ProjectModel::getTrackMidiOutChannel (midiTrack) == 0);
    REQUIRE (model.undo.redo());
    CHECK (ProjectModel::getTrackMidiOutDevice (midiTrack) == "hw-midi-port-1");
    CHECK (ProjectModel::getTrackMidiOutChannel (midiTrack) == 16);

    // Hardware audio insert: audio/midi/bus/return supported; vca/folder ignored.
    ProjectModel::HardwareInsertConfig cfg;
    cfg.enabled = true;
    cfg.outChannel = 2;
    cfg.inChannel = 4;
    cfg.numChannels = 2;
    cfg.sendDb = 18.0f;       // clamps to +12 dB
    cfg.returnDb = -30.0f;    // clamps to -24 dB
    cfg.mix = 0.65f;
    cfg.latencySamples = 317;

    model.undo.beginNewTransaction ("Set Hardware Insert");
    model.setTrackHardwareInsert (audioTrack, cfg);
    model.setTrackHardwareInsert (busTrack, cfg);
    model.setTrackHardwareInsert (vcaTrack, cfg);
    model.setTrackHardwareInsert (folderTrack, cfg);

    const auto readAudio = ProjectModel::getTrackHardwareInsert (audioTrack);
    CHECK (readAudio.enabled);
    CHECK (readAudio.isActive());
    CHECK (readAudio.outChannel == 2);
    CHECK (readAudio.inChannel == 4);
    CHECK (readAudio.numChannels == 2);
    CHECK (readAudio.sendDb == Approx (12.0f));
    CHECK (readAudio.returnDb == Approx (-24.0f));
    CHECK (readAudio.mix == Approx (0.65f));
    CHECK (readAudio.latencySamples == 317);

    CHECK (ProjectModel::getTrackHardwareInsert (busTrack).isActive());
    CHECK_FALSE (ProjectModel::getTrackHardwareInsert (vcaTrack).isActive());
    CHECK_FALSE (ProjectModel::getTrackHardwareInsert (folderTrack).isActive());

    // Latency setter and enabled toggle work undoably.
    model.undo.beginNewTransaction ("Ping Latency");
    model.setTrackHardwareInsertLatency (audioTrack, 512);
    CHECK (ProjectModel::getTrackHardwareInsert (audioTrack).latencySamples == 512);
    REQUIRE (model.undo.undo());
    CHECK (ProjectModel::getTrackHardwareInsert (audioTrack).latencySamples == 317);

    // Save/load XML persistence round-trip.
    const auto tmpFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getNonexistentChildFile ("dishsoap-hw-io-test", ".xml");
    REQUIRE (model.saveTo (tmpFile));
    ProjectModel reloaded;
    REQUIRE (reloaded.loadFrom (tmpFile));
    tmpFile.deleteFile();

    const auto reloadedMidi  = reloaded.getTrackById (midiTrack[ids::id].toString());
    const auto reloadedAudio = reloaded.getTrackById (audioTrack[ids::id].toString());
    CHECK (ProjectModel::getTrackMidiOutDevice (reloadedMidi) == "hw-midi-port-1");
    CHECK (ProjectModel::getTrackMidiOutChannel (reloadedMidi) == 16);
    const auto reloadedHw = ProjectModel::getTrackHardwareInsert (reloadedAudio);
    CHECK (reloadedHw.isActive());
    CHECK (reloadedHw.outChannel == 2);
    CHECK (reloadedHw.inChannel == 4);
    CHECK (reloadedHw.mix == Approx (0.65f));
    CHECK (reloadedHw.latencySamples == 317);
}

TEST_CASE ("Phase-locked edit groups synchronize split, delete, warp, and quick-swipe comping across tracks",
           "[model][edit-group]")
{
    ProjectModel model;
    auto kick  = model.tracks().getChild (0);
    auto snare = model.addAudioTrack ("Snare");
    auto oh    = model.addAudioTrack ("Overheads");
    auto vox   = model.addAudioTrack ("Vocal");

    auto drums = model.addEditGroup ("Drums", true, true, true);
    REQUIRE (drums.isValid());
    const auto gid = drums[ids::id].toString();
    model.setTrackEditGroup (kick,  gid);
    model.setTrackEditGroup (snare, gid);
    model.setTrackEditGroup (oh,    gid);
    CHECK (model.tracksInEditGroup (gid).size() == 3);

    const auto srcKick  = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/drums-kick.wav"));
    const auto srcSnare = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/drums-snare.wav"));
    const auto srcOh    = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/drums-oh.wav"));
    const auto srcVox   = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/drums-vox.wav"));

    auto cKick  = model.addClip (kick,  srcKick,  1.0, 4.0, "Kick 1");
    auto cSnare = model.addClip (snare, srcSnare, 1.0, 4.0, "Snare 1");
    auto cOh    = model.addClip (oh,    srcOh,    1.0, 4.0, "OH 1");
    auto cVox   = model.addClip (vox,   srcVox,   1.0, 4.0, "Vox 1");

    // 1. Phase-locked split propagates across all 3 drum tracks in one undo step,
    //    leaving the ungrouped vocal track untouched.
    auto rightKick = model.splitClip (cKick, 3.0);
    REQUIRE (rightKick.isValid());
    CHECK (kick.getChildWithName  (ids::Clips).getNumChildren() == 2);
    CHECK (snare.getChildWithName (ids::Clips).getNumChildren() == 2);
    CHECK (oh.getChildWithName    (ids::Clips).getNumChildren() == 2);
    CHECK (vox.getChildWithName   (ids::Clips).getNumChildren() == 1);
    CHECK (model.clipStartSeconds (snare.getChildWithName (ids::Clips).getChild (1)) == Approx (3.0));
    CHECK (model.clipStartSeconds (oh.getChildWithName    (ids::Clips).getChild (1)) == Approx (3.0));

    REQUIRE (model.undo.undo());
    CHECK (kick.getChildWithName  (ids::Clips).getNumChildren() == 1);
    CHECK (snare.getChildWithName (ids::Clips).getNumChildren() == 1);
    CHECK (oh.getChildWithName    (ids::Clips).getNumChildren() == 1);

    // 2. Suspending the edit group isolates edits to the single track.
    model.undo.beginNewTransaction ("Suspend group");
    model.setEditGroupEnabled (drums, false);
    REQUIRE (model.splitClip (cKick, 2.5).isValid());
    CHECK (kick.getChildWithName  (ids::Clips).getNumChildren() == 2);
    CHECK (snare.getChildWithName (ids::Clips).getNumChildren() == 1);
    REQUIRE (model.undo.undo());
    model.undo.beginNewTransaction ("Resume group");
    model.setEditGroupEnabled (drums, true);

    // 3. Grouped delete removes all aligned drum clips while sparing the vocal clip.
    model.undo.beginNewTransaction ("Delete grouped clip");
    auto touched = model.removeClipWithEditGroup (cKick);
    CHECK (touched.size() == 3);
    CHECK (kick.getChildWithName  (ids::Clips).getNumChildren() == 0);
    CHECK (snare.getChildWithName (ids::Clips).getNumChildren() == 0);
    CHECK (oh.getChildWithName    (ids::Clips).getNumChildren() == 0);
    CHECK (vox.getChildWithName   (ids::Clips).getNumChildren() == 1);
    REQUIRE (model.undo.undo());
    CHECK (kick.getChildWithName  (ids::Clips).getNumChildren() == 1);
    CHECK (snare.getChildWithName (ids::Clips).getNumChildren() == 1);
    CHECK (oh.getChildWithName    (ids::Clips).getNumChildren() == 1);

    // 4. Phase-locked warp markers propagate with offset alignment across drum sources.
    cKick  = kick.getChildWithName  (ids::Clips).getChild (0);
    cSnare = snare.getChildWithName (ids::Clips).getChild (0);
    cOh    = oh.getChildWithName    (ids::Clips).getChild (0);
    model.trimClip (cSnare, 1.0, 4.0, 0.5);   // snare clip offset is +0.5 s vs kick's 0.0 s

    model.undo.beginNewTransaction ("Add grouped warp marker");
    REQUIRE (model.addWarpMarkerForClip (cKick, 1.25, 2.5, 120.0).isValid());
    const auto kickMarkers  = ProjectModel::getWarpMarkers (model.getSourceById (srcKick));
    const auto snareMarkers = ProjectModel::getWarpMarkers (model.getSourceById (srcSnare));
    const auto ohMarkers    = ProjectModel::getWarpMarkers (model.getSourceById (srcOh));
    REQUIRE (kickMarkers.size()  == 1);
    REQUIRE (snareMarkers.size() == 1);
    REQUIRE (ohMarkers.size()    == 1);
    CHECK (kickMarkers[0].sourceSeconds  == Approx (1.25));
    CHECK (snareMarkers[0].sourceSeconds == Approx (1.75));   // +0.5 s clip offset preserved!
    CHECK (ohMarkers[0].sourceSeconds    == Approx (1.25));
    CHECK (snareMarkers[0].beat          == Approx (2.5));

    model.undo.beginNewTransaction ("Move grouped warp marker");
    model.moveWarpMarkerForClip (cKick, 0, 1.35);
    CHECK (ProjectModel::getWarpMarkers (model.getSourceById (srcKick))[0].sourceSeconds  == Approx (1.35));
    CHECK (ProjectModel::getWarpMarkers (model.getSourceById (srcSnare))[0].sourceSeconds == Approx (1.85));
    CHECK (ProjectModel::getWarpMarkers (model.getSourceById (srcOh))[0].sourceSeconds    == Approx (1.35));

    model.undo.beginNewTransaction ("Remove grouped warp marker");
    model.removeWarpMarkerForClip (cKick, 0);
    CHECK (ProjectModel::getWarpMarkers (model.getSourceById (srcKick)).empty());
    CHECK (ProjectModel::getWarpMarkers (model.getSourceById (srcSnare)).empty());
    CHECK (ProjectModel::getWarpMarkers (model.getSourceById (srcOh)).empty());

    // 5. Phase-locked quick-swipe comping & full-take switching across all drum mics.
    const auto srcKick2  = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/drums-kick-t2.wav"));
    const auto srcSnare2 = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/drums-snare-t2.wav"));
    const auto srcOh2    = model.addAudioSource (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("dishsoap-test/drums-oh-t2.wav"));
    auto k2 = model.addClip (kick,  srcKick2,  1.0, 4.0, "Kick 2");
    auto s2 = model.addClip (snare, srcSnare2, 1.0, 4.0, "Snare 2");
    auto o2 = model.addClip (oh,    srcOh2,    1.0, 4.0, "OH 2");
    model.recordTakeStash (kick,  k2);
    model.recordTakeStash (snare, s2);
    model.recordTakeStash (oh,    o2);

    auto kickTake1 = ProjectModel::getTakes (kick).getChild (0);
    REQUIRE (kickTake1.isValid());
    REQUIRE (model.compTakeRange (kickTake1, 2.0, 3.5).isValid());

    // Every drum track now has 3 comp segments: [1.0,2.0) T2, [2.0,3.5) T1, [3.5,5.0) T2.
    CHECK (kick.getChildWithName  (ids::Clips).getNumChildren() == 3);
    CHECK (snare.getChildWithName (ids::Clips).getNumChildren() == 3);
    CHECK (oh.getChildWithName    (ids::Clips).getNumChildren() == 3);
    bool snareHasTake1Comp = false, ohHasTake1Comp = false;
    for (const auto c : snare.getChildWithName (ids::Clips))
        if (c[ids::contentRef].toString() == srcSnare
            && std::abs (model.clipStartSeconds (c) - 2.0) < 1.0e-4
            && std::abs (model.clipLengthSeconds (c) - 1.5) < 1.0e-4)
            snareHasTake1Comp = true;
    for (const auto c : oh.getChildWithName (ids::Clips))
        if (c[ids::contentRef].toString() == srcOh
            && std::abs (model.clipStartSeconds (c) - 2.0) < 1.0e-4
            && std::abs (model.clipLengthSeconds (c) - 1.5) < 1.0e-4)
            ohHasTake1Comp = true;
    CHECK (snareHasTake1Comp);
    CHECK (ohHasTake1Comp);

    // One undo reverts all 3 drum tracks together.
    REQUIRE (model.undo.undo());
    CHECK (kick.getChildWithName  (ids::Clips).getNumChildren() == 1);
    CHECK (snare.getChildWithName (ids::Clips).getNumChildren() == 1);
    CHECK (oh.getChildWithName    (ids::Clips).getNumChildren() == 1);

    // Full take promotion switches all 3 tracks to Take 1 together.
    kickTake1 = ProjectModel::getTakes (kick).getChild (0);
    model.activateTake (kickTake1);
    CHECK (kick.getChildWithName  (ids::Clips).getChild (0)[ids::contentRef].toString() == srcKick);
    CHECK (snare.getChildWithName (ids::Clips).getChild (0)[ids::contentRef].toString() == srcSnare);
    CHECK (oh.getChildWithName    (ids::Clips).getChild (0)[ids::contentRef].toString() == srcOh);

    // 6. XML persistence and group removal cleanly unassigns members (undoable).
    const auto tmpFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getNonexistentChildFile ("dishsoap-editgroup-test", ".xml");
    REQUIRE (model.saveTo (tmpFile));
    ProjectModel reloaded;
    REQUIRE (reloaded.loadFrom (tmpFile));
    tmpFile.deleteFile();
    CHECK (reloaded.editGroups().getNumChildren() == 1);
    CHECK (reloaded.tracksInEditGroup (gid).size() == 3);

    model.removeEditGroup (drums);
    CHECK (ProjectModel::getTrackEditGroup (kick).isEmpty());
    CHECK (ProjectModel::getTrackEditGroup (snare).isEmpty());
    CHECK (ProjectModel::getTrackEditGroup (oh).isEmpty());
    REQUIRE (model.undo.undo());
    CHECK (ProjectModel::getTrackEditGroup (kick) == gid);
    CHECK (model.tracksInEditGroup (gid).size() == 3);
}
