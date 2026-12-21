#include "TransportBar.h"
#include "theme/Tokens.h"
#include "theme/BrandArt.h"
#include "TextFit.h"

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;

    // The load readout holds any percentage ("999%") at one width, so the bar
    // doesn't shift as the load moves; dropouts lengthen it ("100% A12 D3").
    static int loadReadoutWidth (TextButton& readout, int height)
    {
        return text_fit::buttonWidth (readout, height, 0, "999%");
    }

    // The load readout's whole-percent figure.
    static int loadReadoutPercent (float load01)
    {
        return jlimit (0, 999, roundToInt (load01 * 100.0f));
    }

    // The load readout's text colour, from what it shows. A callback or disk
    // miss has already been heard, so it outranks load. applyColours() sets it
    // from the start too, so "0%" looks the same before and after the load
    // first moves, and a theme switch re-skins it.
    static Colour loadReadoutColour (float load01, int overruns, int diskDropouts, int diskProtection)
    {
        const int shownPct = loadReadoutPercent (load01);
        return overruns > 0 || diskDropouts > 0 ? c::rec
             : shownPct > 90                    ? c::rec
             : shownPct > 70 || diskProtection > 0 ? c::warning
                                                   : c::dim;
    }

    TransportBar::TransportBar()
    {

        // Transport — icon buttons: |◁ skip-back, ▶ play, ◼ stop, ▷| skip-fwd, ● record.
        addAndMakeVisible (skipBackButton);
        skipBackButton.setTitle ("Previous marker");   // icon-only: no visible text to name it
        skipBackButton.setTooltip ("Jump to the previous marker (or the start)");
        skipBackButton.onClick = [this] { if (onSkipBack) onSkipBack(); };

        addAndMakeVisible (playButton);
        playButton.setTitle ("Play or pause");   // icon-only: no visible text to name it
        playButton.setTooltip ("Play / pause from the playhead  (Space)");
        playButton.onClick = [this] { if (onPlay) onPlay(); };

        addAndMakeVisible (stopButton);
        stopButton.setTitle ("Stop");   // icon-only: no visible text to name it
        stopButton.setTooltip ("Stop and return the playhead to the start");
        stopButton.onClick = [this] { if (onStop) onStop(); };

        addAndMakeVisible (skipFwdButton);
        skipFwdButton.setTitle ("Next marker");   // icon-only: no visible text to name it
        skipFwdButton.setTooltip ("Jump to the next marker (or the end)");
        skipFwdButton.onClick = [this] { if (onSkipForward) onSkipForward(); };

        addAndMakeVisible (recButton);
        recButton.setTitle ("Record");   // icon-only: no visible text to name it
        recButton.setTooltip ("Record. Arm a track first (its R button), then hit Record to capture");
        recButton.onClick = [this] { if (onRecord) onRecord(); };

        addAndMakeVisible (metronomeButton);
        metronomeButton.setClickingTogglesState (true);
        metronomeButton.setTitle ("Metronome");   // icon-only: no visible text to name it
        metronomeButton.setTooltip ("Metronome on/off. Its sound, level and output are under the tempo readout.");
        metronomeButton.addMouseListener (this, false);
        metronomeButton.onClick = [this]
        {
            metroOn = metronomeButton.getToggleState();
            if (onMetronomeToggled) onMetronomeToggled (metroOn);
        };

        addAndMakeVisible (projectButton);
        projectButton.setTooltip ("Project: new, open, save and export");
        projectButton.onClick = [this]
        {
            auto menu = buildMenu (0);
            Component::SafePointer<TransportBar> safe (this);
            menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&projectButton),
                                [safe] (int r)
                                {
                                    if (safe != nullptr) safe->handleMenuResult (r);
                                });
        };

        addAndMakeVisible (undoButton);
        undoButton.setIcon (juce::Drawable::parseSVGPath ("M8 6.5L3.5 11 8 15.5M3.5 11H14a6 6 0 0 1 6 6v1"));
        undoButton.setTitle ("Undo");
        undoButton.onClick = [this] { if (onUndo) onUndo(); };
        addAndMakeVisible (redoButton);
        redoButton.setIcon (juce::Drawable::parseSVGPath ("M16 6.5l4.5 4.5-4.5 4.5M20.5 11H10a6 6 0 0 0-6 6v1"));
        redoButton.setTitle ("Redo");
        redoButton.onClick = [this] { if (onRedo) onRedo(); };
        refreshHistory();

        addAndMakeVisible (loopButton);
        loopButton.setClickingTogglesState (true);
        loopButton.setTooltip ("Loop / cycle the loop region (drag the ruler to set it)");
        loopButton.onClick = [this] { if (onLoopToggled) onLoopToggled (loopButton.getToggleState()); };

        addAndMakeVisible (arrangeButton);
        arrangeButton.setEnabled (false);   // lit only while a Dumpster clip plays
        arrangeButton.setTooltip ("Back to Arrangement: stop all Dumpster (session) clips "
                                  "and return every track to the timeline");
        arrangeButton.onClick = [this] { if (onBackToArrangement) onBackToArrangement(); };

        // Engine load. It lives beside the master meter because both answer
        // "is the thing I am hearing actually OK?" - one about level, one about
        // whether the callback is keeping up.
        addAndMakeVisible (cpuButton);
        cpuButton.setColour (TextButton::buttonColourId, Colours::transparentBlack);
        cpuButton.setTitle ("Audio performance");   // compact readout: title supplies its name
        setAudioDeviceDetails ("No audio device open.");
        cpuButton.onClick = [this] { if (onClearOverruns) onClearOverruns(); };

        addAndMakeVisible (timeLabel);
        timeLabel.setFont (theme::type::mono (15.0f));
        timeLabel.setJustificationType (Justification::centredLeft);
        timeLabel.setTitle ("Transport position");
        timeLabel.setMouseCursor (MouseCursor::PointingHandCursor);
        timeLabel.addMouseListener (this, false);   // click cycles; right-click chooses
        setBarsBeats (1, 1, 0);
        setTimeSeconds (0.0);

        // Project tempo, grouped with the transport (like other DAWs):
        // drag the field to nudge it, or double-click to type a value.
        addAndMakeVisible (bpmField);
        bpmField.configure (20.0, 300.0, 0.5 /*bpm per px*/, 1 /*decimals*/);
        bpmField.setFont (theme::type::mono (15.0f));
        bpmField.setJustificationType (Justification::centredLeft);
        bpmField.setTitle ("Tempo in beats per minute");
        bpmField.setTooltip ("Tempo. Press for tempo, tap, time signature and metronome options; drag to nudge.");
        // Typing a tempo happens in the popover a press opens, so a double-click
        // here no longer turns the readout into a text box.
        bpmField.setEditable (false, false, false);
        bpmField.addMouseListener (this, false);
        bpmField.onValue = [this] (double bpm) { if (onBpmChanged) onBpmChanged (bpm); };
        bpmField.onTextChange = [this]
        {
            bpmField.setValue (bpmField.getText().getDoubleValue());   // clamps + reformats
            if (onBpmChanged) onBpmChanged (bpmField.getValue());
        };
        setBpm (120.0);

        addAndMakeVisible (sigButton);
        sigButton.setTitle ("Time signature");
        sigButton.setTooltip ("Time signature. Press for tempo, tap, time signature and metronome options.");
        sigButton.setValue ("4/4");
        sigButton.onClick = [this] { showTempoPopover (sigButton); };

        // File / view / tool actions live in one menu so the bar stays clean.

        applyColours();
    }

    // One set of menu definitions, two presentations: the in-toolbar Menu
    // button pops them out as submenus, and on macOS the native menu bar shows
    // the same four as top-level menus. Building them in one place is what
    // stops the two drifting apart.
    //
    // Item ids are bucketed by menu (1xx File, 2xx Edit, 3xx Track, 5xx About,
    // 7xx recent projects) so the result handler stays readable.
    // Key hints are written the macOS way. Elsewhere JUCE's command modifier
    // is Ctrl, so Cmd reads Ctrl and Cmd+Ctrl is just Ctrl; modifiers follow
    // the usual Ctrl, Alt, Shift order there.
    static String platformKeys (const String& keys)
    {
       #if JUCE_MAC
        return keys;
       #else
        StringArray parts;
        parts.addTokens (keys, "+", {});
        if (parts.size() < 2)
            return keys;
        bool ctrl = false, alt = false, shift = false;
        for (int i = 0; i < parts.size() - 1; ++i)
        {
            ctrl  = ctrl  || parts[i] == "Cmd" || parts[i] == "Ctrl";
            alt   = alt   || parts[i] == "Alt" || parts[i] == "Option";
            shift = shift || parts[i] == "Shift";
        }
        return String (ctrl ? "Ctrl+" : "") + (alt ? "Alt+" : "") + (shift ? "Shift+" : "")
             + parts[parts.size() - 1];
       #endif
    }

    PopupMenu TransportBar::buildMenu (int which)
    {
        // Items with keyboard equivalents show the key hint on the right.
        auto itemWithKey = [] (PopupMenu& menu, int id, const String& text,
                               const String& key, bool enabled = true)
        {
            PopupMenu::Item item (text);
            item.itemID = id;
            item.isEnabled = enabled;
            item.shortcutKeyDescription = platformKeys (key);
            menu.addItem (item);
        };

        PopupMenu file;
        file.addItem (101, "New project");
        file.addItem (102, "Open");

        // Open Recent, built fresh every time the menu opens so it can never
        // show a stale list. Entries that have since moved are greyed rather
        // than hidden - a project you can SEE is a reminder of where it went.
        recentPaths = recentProjectsFn ? recentProjectsFn() : juce::StringArray();
        PopupMenu recent;
        for (int i = 0; i < recentPaths.size(); ++i)
        {
            const juce::File f (recentPaths[i]);
            recent.addItem (700 + i, f.getFileNameWithoutExtension(), f.existsAsFile());
        }
        if (recentPaths.isEmpty())
            recent.addItem (799, "Nothing yet", false);
        else
        {
            recent.addSeparator();
            recent.addItem (798, "Clear menu");
        }
        file.addSubMenu ("Open recent", recent);

        itemWithKey (file, 103, "Save", "Cmd+S");
        itemWithKey (file, 119, "Save as...", "Cmd+Shift+S");
        file.addSeparator();
        file.addItem (115, "Project metadata...");
        PopupMenu versions;
        versions.addItem (116, "Save current state as version...",
                          canSaveVersionFn && canSaveVersionFn());
        versions.addItem (117, "Open a saved version...",
                          canOpenVersionFn && canOpenVersionFn());
        file.addSubMenu ("Version snapshots", versions);
        file.addItem (104, "Load audio");
        file.addItem (124, "Chop audio file into samples...");
        file.addItem (107, "Archive unused project media...",
                      canArchiveUnusedMediaFn && canArchiveUnusedMediaFn());
        file.addItem (105, "Export audio");
        file.addItem (106, "Export MIDI");
        file.addItem (125, "Import DAWproject...");
        file.addItem (126, "Export DAWproject...");
        file.addSeparator();
        file.addItem (108, "Test tone", true, toneOn);
        file.addItem (109, "Punch record (in loop region)", true, punchOn);
        PopupMenu recMode;
        recMode.addItem (111, "New take (a new clip each time)", true, midiRecMode == 0);
        recMode.addItem (112, "Overdub (merge into the clip under the take)", true, midiRecMode == 1);
        recMode.addItem (113, "Replace (clear the span, then record into it)", true, midiRecMode == 2);
        file.addSubMenu ("MIDI record mode", recMode);
        PopupMenu audioRec;
        audioRec.addItem (121, "Take (stash what it covers, comp later)", true, audioRecMode == 0);
        audioRec.addItem (122, "Layer (keep both, no stashing)",          true, audioRecMode == 1);
        audioRec.addItem (123, "Replace (clear the recorded span first)", true, audioRecMode == 2);
        file.addSubMenu ("Audio record mode", audioRec);
        file.addItem (114, "Capture MIDI (last 60 s of playing)");
        file.addSeparator();
        file.addItem (118, "External sync...");
       #if ! JUCE_MAC
        // macOS has Quit in the application menu.
        file.addSeparator();
        itemWithKey (file, 120, "Quit", "Cmd+Q");
       #endif

        PopupMenu edit;
        const bool canU = canUndoFn && canUndoFn();
        const bool canR = canRedoFn && canRedoFn();
        const String uName = (canU && undoNameFn) ? undoNameFn() : String();
        const String rName = (canR && redoNameFn) ? redoNameFn() : String();
        itemWithKey (edit, 201, uName.isNotEmpty() ? "Undo " + uName : "Undo", "Cmd+Z", canU);
        itemWithKey (edit, 202, rName.isNotEmpty() ? "Redo " + rName : "Redo", "Shift+Cmd+Z", canR);
        edit.addSeparator();
        itemWithKey (edit, 210, "Command palette", "Cmd+K");
        itemWithKey (edit, 501, "Settings...", "Cmd+,");
        itemWithKey (edit, 211, "Full screen", "Cmd+Ctrl+F");
        itemWithKey (edit, 212, "Distraction-free", "Shift+Cmd+D");
        edit.addSubMenu ("Dock panels", buildDockPanelsMenu());
        edit.addItem (217, "Control surfaces & MIDI mappings...");
        edit.addItem (218, "Panic: silence all notes");
        edit.addSeparator();
        itemWithKey (edit, 207, "Zoom out",    "Cmd+-");
        itemWithKey (edit, 208, "Zoom in",     "Cmd+=");
        itemWithKey (edit, 209, "Zoom to fit", "Cmd+0");

        PopupMenu track;
        track.addItem (301, "Add audio track");
        track.addItem (302, "Add MIDI track");
        track.addItem (303, "Add bus");
        track.addItem (304, "Add return");
        track.addItem (305, "Add folder (organisation only)");

        PopupMenu about;   // shown as "Help"; Settings is in Edit
        about.addItem (506, "Guided tour");
        about.addItem (503, "Keyboard shortcuts");
        about.addItem (504, "Tuner");
        about.addItem (505, "Oscilloscope");
        about.addSeparator();
        // These open the project's GitHub pages in the browser; nothing is
        // sent from the app.
        about.addItem (507, "Report a bug...");
        about.addItem (508, "Send feedback...");
        about.addItem (509, "Copy system info");
        about.addSeparator();
        about.addItem (502, "About");

        switch (which)
        {
            case 0:  return file;
            case 1:  return edit;
            case 2:  return track;
            default: return about;
        }
    }

    PopupMenu TransportBar::buildDockPanelsMenu()
    {
        PopupMenu panels;
        const String names[] { "Mixer", "MIDI editor", "Dumpster" };
        bool anyDetached = false;
        for (int i = 0; i < 3; ++i)
        {
            const bool available = ! isDockPanelAvailableFn || isDockPanelAvailableFn (i);
            const bool detached = isDockPanelDetachedFn && isDockPanelDetachedFn (i);
            anyDetached = anyDetached || detached;
            panels.addItem (213 + i,
                            detached ? "Re-dock " + names[i] : "Detach " + names[i],
                            available, detached);
        }
        panels.addSeparator();
        panels.addItem (216, "Re-dock all", anyDetached);
        return panels;
    }

    void TransportBar::showMenuFor (juce::Component& target)
    {
        PopupMenu m;
        m.addSubMenu ("File",  buildMenu (0));
        m.addSubMenu ("Edit",  buildMenu (1));
        m.addSubMenu ("Track", buildMenu (2));
        m.addSubMenu ("Help",  buildMenu (3));
        // Open beside the target rather than over it: the target is an item on
        // the rail, and a menu dropping down from it would cover the workspace
        // buttons underneath.
        const auto anchor = target.getScreenBounds();
        m.showMenuAsync (PopupMenu::Options()
                             .withTargetScreenArea ({ anchor.getRight() + s::xs, anchor.getY(), 1, 1 })
                             .withParentComponent (target.getTopLevelComponent()),
                         [this] (int r) { handleMenuResult (r); });
    }

    void TransportBar::setEngineLoad (float load01, int overruns, int newDiskDropouts,
                                      int newDiskProtection)
    {
        // Only repaint when the DISPLAYED value would change: this is fed from
        // a 30 Hz timer, and a button that re-renders every tick for a number
        // that moved 0.2% is pure heat.
        const int shownPct = loadReadoutPercent (load01);
        const int wasPct   = loadReadoutPercent (cpuLoad);
        newDiskProtection = juce::jlimit (0, 3, newDiskProtection);
        if (shownPct == wasPct && overruns == cpuOverruns
            && newDiskDropouts == diskDropouts
            && newDiskProtection == diskProtection)
            return;

        cpuLoad = load01;
        cpuOverruns = overruns;
        diskDropouts = newDiskDropouts;
        diskProtection = newDiskProtection;

        String text = String (shownPct) + "%";
        if (overruns > 0)        text << " A" << overruns;
        if (diskDropouts > 0)    text << " D" << diskDropouts;
        if (diskProtection > 0)  text << " P" << diskProtection;
        cpuButton.setButtonText (text);
        if (cpuButton.isVisible()
            && loadReadoutWidth (cpuButton, cpuButton.getHeight()) != cpuButton.getWidth())
            resized();
        cpuButton.setColour (TextButton::textColourOffId,
                             loadReadoutColour (cpuLoad, cpuOverruns, diskDropouts, diskProtection));
    }

    void TransportBar::setAudioDeviceDetails (const String& details)
    {
        if (details == audioDeviceDetails)
            return;
        audioDeviceDetails = details;
        cpuButton.setTooltip (
            "Audio callback load. Turns amber past 70% and red past 90%. "
            "A counts engine overruns and D counts disk-stream cache misses. "
            "P1-P3 shows adaptive disk read-ahead protection after a recent miss. "
            "Click to reset A and D. Device xruns include driver and full-callback "
            "underruns/overruns and reset when the device restarts; they can overlap A.\n"
            + details);
        cpuButton.setDescription (details);
    }

    void TransportBar::handleMenuResult (int r)
    {
        switch (r)
        {
            case 101: if (onNewProject)   onNewProject();   break;
            case 102: if (onOpenProject)  onOpenProject();  break;
            case 103: if (onSaveProject)  onSaveProject();  break;
            case 120: if (onQuit)         onQuit();         break;
            case 119: if (onSaveProjectAs) onSaveProjectAs(); break;
            case 104: if (onLoadAudio)    onLoadAudio();    break;
            case 124: if (onChopAudioFile) onChopAudioFile(); break;
            case 105: if (onExport)       onExport();       break;
            case 106: if (onExportMidi)   onExportMidi();   break;
            case 125: if (onImportDawProject) onImportDawProject(); break;
            case 126: if (onExportDawProject) onExportDawProject(); break;
            case 107: if (onArchiveUnusedMedia) onArchiveUnusedMedia(); break;
            case 108: toneOn  = ! toneOn;  if (onTestToneToggled)  onTestToneToggled  (toneOn);  break;
            case 109: punchOn = ! punchOn; if (onPunchToggled)     onPunchToggled     (punchOn); break;
            case 111: case 112: case 113:
                midiRecMode = r - 111;
                if (onMidiRecordMode) onMidiRecordMode (midiRecMode);
                break;
            case 114: if (onCaptureMidi) onCaptureMidi(); break;
            case 115: if (onProjectMetadata) onProjectMetadata(); break;
            case 116: if (onSaveVersion) onSaveVersion(); break;
            case 117: if (onOpenVersion) onOpenVersion(); break;
            case 118: if (onMidiClockSettings) onMidiClockSettings(); break;
            case 121: case 122: case 123:
                audioRecMode = r - 121;
                if (onAudioRecordMode) onAudioRecordMode (audioRecMode);
                break;
            case 798: if (onOpenRecent) onOpenRecent ({}); break;   // clear the list

            case 201: if (onUndo) onUndo(); break;
            case 202: if (onRedo) onRedo(); break;
            case 207: if (onZoomOut) onZoomOut(); break;
            case 208: if (onZoomIn)  onZoomIn();  break;
            case 209: if (onZoomFit) onZoomFit(); break;
            case 210: if (onCommandPalette) onCommandPalette(); break;
            case 211: if (onFullScreen)     onFullScreen();     break;
            case 212: if (onDistractionFree) onDistractionFree(); break;
            case 213: case 214: case 215:
                if (onToggleDockPanel) onToggleDockPanel (r - 213);
                break;
            case 216: if (onRedockAllDockPanels) onRedockAllDockPanels(); break;
            case 217: if (onOpenMidiMappings) onOpenMidiMappings(); break;
            case 218: if (onPanic) onPanic(); break;

            case 301: if (onAddTrack) onAddTrack ("audio");  break;
            case 302: if (onAddTrack) onAddTrack ("midi");   break;
            case 303: if (onAddTrack) onAddTrack ("bus");    break;
            case 304: if (onAddTrack) onAddTrack ("return"); break;
            case 305: if (onAddTrack) onAddTrack ("folder"); break;

            case 501: if (onOpenSettings) onOpenSettings(); break;
            case 502: if (onOpenAbout)    onOpenAbout();    break;
            case 504: if (onOpenTuner)    onOpenTuner();    break;
            case 505: if (onOpenScope)    onOpenScope();    break;
            case 503: if (onShowShortcuts) onShowShortcuts(); break;
            case 506: if (onGuidedTour)     onGuidedTour();     break;
            case 507: if (onReportBug)      onReportBug();      break;
            case 508: if (onSendFeedback)   onSendFeedback();   break;
            case 509: if (onCopySystemInfo) onCopySystemInfo(); break;

            // 700+i = the i-th recent project, resolved against the list
            // this menu was BUILT from rather than a fresh read, which
            // could have shifted underneath the open menu.
            default:
                if (r >= 700 && r < 700 + recentPaths.size())
                    if (onOpenRecent) onOpenRecent (recentPaths[r - 700]);
                break;
        }
    }

    // Re-apply the colours we cache on child components, so a runtime theme
    // switch reskins the bar live (paint()-based chrome already re-pulls tokens).
    void TransportBar::applyColours()
    {
        playButton  .setColour (TextButton::buttonOnColourId, c::good);
        recButton   .setColour (TextButton::buttonOnColourId, c::rec);
        metronomeButton.setColour (TextButton::buttonOnColourId, c::accent);
        arrangeButton.setColour (TextButton::buttonOnColourId, c::accent);   // highlight when session active
        arrangeButton.setColour (TextButton::textColourOnId,   c::accentInk);
        timeLabel   .setColour (Label::textColourId,       c::text);
        bpmField    .setColour (Label::textColourId,       c::text);
        bpmField    .setColour (Label::backgroundColourId, Colours::transparentBlack);
        cpuButton.setColour (TextButton::textColourOffId,
                             loadReadoutColour (cpuLoad, cpuOverruns, diskDropouts, diskProtection));
    }

    void TransportBar::lookAndFeelChanged()
    {
        applyColours();
    }

    void TransportBar::mouseDown (const MouseEvent& e)
    {
        if (e.eventComponent == &metronomeButton && e.mods.isPopupMenu())
        {
            showMetronomeMenu (metronomeButton);
            return;
        }

        // The compact gesture cycles all units. The context menu is the precise
        // path for engineers who want one format (and an exact SMPTE rate).
        if (e.eventComponent == &timeLabel)
        {
            if (e.mods.isPopupMenu())
            {
                showClockMenu (timeLabel);
                return;
            }

            clockMode = static_cast<transport_time::Mode> (
                (static_cast<int> (clockMode) + 1) % 4);
            renderClock();
            repaint();   // the caption above the readout names the unit
        }
    }

    void TransportBar::mouseUp (const MouseEvent& e)
    {
        // A press on the tempo that was not a drag opens its options.
        if (e.eventComponent == &bpmField && ! e.mouseWasDraggedSinceMouseDown()
            && ! e.mods.isPopupMenu())
            showTempoPopover (bpmField);
    }

    void TransportBar::showMetronomeMenu (juce::Component& target)
    {
        {
            PopupMenu menu;
            menu.addItem (20, "Metronome enabled", true, metroOn);

            PopupMenu divisions;
            divisions.addItem (21, "Beat only (1x)", true, metroSubdivision == 1);
            divisions.addItem (22, "2 per beat", true, metroSubdivision == 2);
            divisions.addItem (23, "Triplets (3 per beat)", true, metroSubdivision == 3);
            divisions.addItem (24, "4 per beat", true, metroSubdivision == 4);
            menu.addSubMenu ("Subdivision", divisions);

            PopupMenu levels;
            const float levelValues[] { -24.0f, -18.0f, -12.0f, -6.0f, 0.0f, 6.0f };
            for (int i = 0; i < 6; ++i)
                levels.addItem (30 + i, String (levelValues[i], 0) + " dB", true,
                                std::abs (metroLevelDb - levelValues[i]) < 0.1f);
            menu.addSubMenu ("Click level", levels);

            PopupMenu outputs;
            outputs.addItem (40, "Main monitor output", true, ! metroToCue);
            outputs.addItem (41, "Dedicated cue output", true, metroToCue);
            menu.addSubMenu ("Output", outputs);

            auto safe = Component::SafePointer<TransportBar> (this);
            menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&target),
                [safe] (int result)
                {
                    if (safe == nullptr || result == 0) return;
                    if (result == 20)
                    {
                        safe->metroOn = ! safe->metroOn;
                        safe->metronomeButton.setToggleState (safe->metroOn,
                                                              dontSendNotification);
                        if (safe->onMetronomeToggled)
                            safe->onMetronomeToggled (safe->metroOn);
                    }
                    else if (result >= 21 && result <= 24)
                    {
                        safe->metroSubdivision = result - 20;
                        if (safe->onMetronomeSubdivision)
                            safe->onMetronomeSubdivision (safe->metroSubdivision);
                    }
                    else if (result >= 30 && result <= 35)
                    {
                        const float levelChoices[] { -24.0f, -18.0f, -12.0f, -6.0f, 0.0f, 6.0f };
                        safe->metroLevelDb = levelChoices[result - 30];
                        if (safe->onMetronomeLevel)
                            safe->onMetronomeLevel (safe->metroLevelDb);
                    }
                    else if (result == 40 || result == 41)
                    {
                        safe->metroToCue = result == 41;
                        if (safe->onMetronomeRoute)
                            safe->onMetronomeRoute (safe->metroToCue);
                    }
                    safe->setMetronomeOptions (safe->metroSubdivision,
                                               safe->metroLevelDb, safe->metroToCue);
                });
        }
    }

    void TransportBar::showClockMenu (juce::Component& target)
    {
        {
            {
                PopupMenu menu;
                menu.addSectionHeader ("Position display");
                menu.addItem (1, "Bars / beats", true,
                              clockMode == transport_time::Mode::barsBeats);
                menu.addItem (2, "Elapsed time", true,
                              clockMode == transport_time::Mode::elapsed);
                menu.addItem (3, "Samples", true,
                              clockMode == transport_time::Mode::samples);
                menu.addItem (4, "SMPTE timecode", true,
                              clockMode == transport_time::Mode::smpte);

                PopupMenu rates;
                rates.addItem (11, "24 fps", true,
                               timecodeRate == transport_time::FrameRate::fps24);
                rates.addItem (12, "25 fps", true,
                               timecodeRate == transport_time::FrameRate::fps25);
                rates.addItem (13, "29.97 fps drop-frame", true,
                               timecodeRate == transport_time::FrameRate::fps2997Drop);
                rates.addItem (14, "30 fps", true,
                               timecodeRate == transport_time::FrameRate::fps30);
                menu.addSubMenu ("SMPTE frame rate", rates);

                auto safe = Component::SafePointer<TransportBar> (this);
                menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&target),
                    [safe] (int result)
                    {
                        if (safe == nullptr || result == 0) return;
                        if (result >= 1 && result <= 4)
                            safe->clockMode = static_cast<transport_time::Mode> (result - 1);
                        else if (result >= 11 && result <= 14)
                        {
                            safe->timecodeRate = static_cast<transport_time::FrameRate> (result - 11);
                            safe->clockMode = transport_time::Mode::smpte;
                        }
                        safe->renderClock();
                        safe->repaint();
                    });
            }
        }
    }

    void TransportBar::setTimeSeconds (double t)
    {
        lastSeconds = t;
        renderClock();
    }

    void TransportBar::setSampleRate (double rate)
    {
        const double clamped = juce::jmax (1.0, rate);
        if (std::abs (lastSampleRate - clamped) > 0.01)
        {
            lastSampleRate = clamped;
            if (clockMode == transport_time::Mode::samples)
                renderClock();
        }
    }

    void TransportBar::setBarsBeats (int bar, int beat, int tick)
    {
        lastBar = bar; lastBeat = beat; lastTick = tick;
        renderClock();
    }

    void TransportBar::renderClock()
    {
        String value;
        switch (clockMode)
        {
            case transport_time::Mode::barsBeats:
                value = transport_time::barsBeats (lastBar, lastBeat, lastTick); break;
            case transport_time::Mode::elapsed:
                value = transport_time::elapsed (lastSeconds); break;
            case transport_time::Mode::samples:
                value = transport_time::samples (lastSeconds, lastSampleRate); break;
            case transport_time::Mode::smpte:
                value = transport_time::smpte (lastSeconds, timecodeRate); break;
        }

        timeLabel.setText (value, dontSendNotification);
        auto tooltip = transport_time::modeName (clockMode);
        if (clockMode == transport_time::Mode::samples)
            tooltip += " at " + String (lastSampleRate, 0) + " Hz";
        else if (clockMode == transport_time::Mode::smpte)
            tooltip += " - " + transport_time::frameRateName (timecodeRate);
        timeLabel.setTooltip (tooltip + ". Click to cycle; right-click to choose.");
    }

    void TransportBar::setTimeSig (int num, int den)
    {
        const String text = String (num) + "/" + String (den);
        if (text == sigButton.getValue())
            return;
        sigButton.setValue (text);
        sigButton.setTitle ("Time signature " + text);
        resized();   // "12/16" needs more room than "4/4"
    }

    void TransportBar::setLooping (bool on)
    {
        loopButton.setToggleState (on, dontSendNotification);
    }

    void TransportBar::setSessionActive (bool active)
    {
        arrangeButton.setEnabled (active);
        arrangeButton.setToggleState (active, dontSendNotification);   // accent highlight
        if (active != sessionActive)
        {
            // It only has a place in the bar while there is something to go back from.
            sessionActive = active;
            resized();
            repaint();
        }
    }

    void TransportBar::setMetronome (bool on)
    {
        metroOn = on;
        metronomeButton.setToggleState (on, dontSendNotification);   // keep button + state in sync
    }

    void TransportBar::setMetronomeOptions (int subdivision, float levelDb, bool toCue)
    {
        metroSubdivision = juce::jlimit (1, 4, subdivision);
        metroLevelDb = juce::jlimit (-36.0f, 6.0f, levelDb);
        metroToCue = toCue;
        metronomeButton.setTooltip (
            "Metronome: " + String (metroSubdivision) + " per beat, "
            + String (metroLevelDb, 0) + " dB, " + (metroToCue ? "cue output" : "main output")
            + ". Press to switch on or off; its options are under the tempo readout.");
    }

    void TransportBar::setCountIn (bool on)
    {
        countInOn = on;
    }

    void TransportBar::setMasterLevels (float left01, float right01)
    {
        meterL = juce::jlimit (0.0f, 1.0f, left01);
        meterR = juce::jlimit (0.0f, 1.0f, right01);

        // Peak-hold: jump up instantly, decay slowly. Called at ~30 Hz, so a
        // fixed 0.90 factor gives a ~0.5 s tail without needing a wall clock.
        constexpr float decay = 0.955f;
        holdL = juce::jmax (meterL, holdL * decay);
        holdR = juce::jmax (meterR, holdR * decay);

        if (! meterArea.isEmpty()) repaint (meterArea);
    }

    // Map a linear 0..1 amplitude to a 0..1 bar height on a dB scale (floor at
    // -48 dB) so quiet signals are still visible — a flat linear meter looks dead.
    static float meterHeight01 (float lin)
    {
        if (lin <= 0.0f) return 0.0f;
        const float db = 20.0f * std::log10 (lin);     // amplitude → dB
        return juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
    }

    void TransportBar::paintMeterColumn (Graphics& g, juce::Rectangle<float> col, float level, float hold)
    {
        g.setColour (c::surface3.withAlpha (0.5f));
        g.fillRoundedRectangle (col, 2.0f);

        const float h = meterHeight01 (level);
        if (h > 0.0f)
        {
            const Colour lit = level > 0.89f ? c::rec
                             : level > 0.60f ? c::accent2 : c::good;
            auto fill = col.withTop (col.getBottom() - col.getHeight() * h);
            g.setColour (lit);
            g.fillRoundedRectangle (fill, 2.0f);
        }

        // Peak-hold tick.
        if (hold > 0.0f)
        {
            const float hy = col.getBottom() - col.getHeight() * meterHeight01 (hold);
            g.setColour (hold > 0.89f ? c::rec : c::text.withAlpha (0.8f));
            g.fillRect (col.getX(), hy - 1.0f, col.getWidth(), 1.5f);
        }
    }

    void TransportBar::paintMasterMeter (Graphics& g, juce::Rectangle<int> area)
    {
        if (area.isEmpty()) return;
        auto a = area.toFloat().withSizeKeepingCentre ((float) area.getWidth(), 26.0f);

        constexpr float gutter = 4.0f;
        const float cw = (a.getWidth() - gutter) * 0.5f;
        paintMeterColumn (g, a.removeFromLeft (cw), meterL, holdL);
        a.removeFromLeft (gutter);
        paintMeterColumn (g, a, meterR, holdR);
    }

    void TransportBar::setRecording (bool isRecording)
    {
        recButton.setToggleState (isRecording, dontSendNotification);
    }

    void TransportBar::setBpm (double bpm)
    {
        bpmField.setValue (bpm);
    }

    void TransportBar::tapTempo()
    {
        const auto result = tapEstimator.tap (
            Time::getMillisecondCounterHiRes() * 0.001);
        const int generation = ++tapFeedbackGeneration;

        tapActive = true;
        tapLabel = result.tapCount == 1 ? String ("Tap again on the next beat")
                                        : String (result.tapCount) + " taps - keep tapping to refine";
        if (result.hasTempo)
        {
            bpmField.setValue (result.bpm);
            if (onTapTempo) onTapTempo (result.bpm, result.tapCount);
            else if (onBpmChanged) onBpmChanged (result.bpm);
        }

        // The same timeout as the estimator's slowest supported interval, with
        // a little breathing room. Generation guards older callbacks while a
        // newer tap sequence is still active.
        auto safe = Component::SafePointer<TransportBar> (this);
        Timer::callAfterDelay (3300, [safe, generation]
        {
            if (safe == nullptr || safe->tapFeedbackGeneration != generation) return;
            safe->tapEstimator.reset();
            safe->tapActive = false;
            safe->tapLabel = "Tap tempo";
        });
    }

    void TransportBar::setPlaying (bool isPlaying)
    {
        // The Play button lights up while rolling — state feedback without a
        // separate indicator.
        playButton.setToggleState (isPlaying, dontSendNotification);
    }

    void TransportBar::paint (Graphics& g)
    {
        auto r = getLocalBounds();

        // Flat themes: a subtle surface gradient. Frutiger Aero: glossy glass
        // chrome with a top sheen (theme::chrome routes both from one call).
        theme::chrome::bar (g, r.toFloat(), c::surface2);
        g.setColour (c::line);
        g.fillRect (r.removeFromBottom (1));

        // Equipment bays behind each functional cluster. Buttons remain distinct,
        // but the eye now parses transport / record / timing as three instruments.
        auto bay = [&] (const Component* first, const Component* last)
        {
            if (first == nullptr || last == nullptr || ! first->isVisible() || ! last->isVisible())
                return;
            auto b = first->getBounds().getUnion (last->getBounds()).toFloat().expanded (4.0f, 3.0f);
            g.setColour (c::bg.withAlpha (0.34f));
            g.fillRoundedRectangle (b, theme::radius::md);
            g.setColour (c::lineSoft);
            g.drawRoundedRectangle (b, theme::radius::md, 1.0f);
        };
        bay (skipBackButton.isVisible() ? static_cast<Component*> (&skipBackButton)
                                        : static_cast<Component*> (&playButton),
             &recButton);
        bay (&loopButton, arrangeButton.isVisible() ? static_cast<Component*> (&arrangeButton)
                                                    : static_cast<Component*> (&metronomeButton));

        // The readout group: one inset surround, a small caption over each value.
        if (! readoutBay.isEmpty())
        {
            const auto surround = readoutBay.toFloat();
            g.setColour (c::bg);
            g.fillRoundedRectangle (surround, theme::radius::md + 2.0f);
            g.setColour (c::line);
            g.drawRoundedRectangle (surround.reduced (0.5f), theme::radius::md + 2.0f, 1.0f);

            auto caption = [&] (const Component& cell, const String& text, bool separator)
            {
                if (! cell.isVisible())
                    return;
                g.setColour (c::faint);
                g.setFont (theme::type::ui (9.5f, true));
                g.drawText (text, cell.getX() + ReadoutButton::valueInset, readoutBay.getY() + 3,
                            cell.getWidth() - ReadoutButton::valueInset, 11,
                            Justification::centredLeft, false);
                if (separator)
                {
                    g.setColour (c::line);
                    g.fillRect (cell.getX() - 1, readoutBay.getY() + 1, 1, readoutBay.getHeight() - 2);
                }
            };
            const auto unit = clockMode == transport_time::Mode::barsBeats ? "BAR"
                            : clockMode == transport_time::Mode::elapsed   ? "TIME"
                            : clockMode == transport_time::Mode::samples   ? "SAMPLES"
                                                                           : "SMPTE";
            caption (timeLabel, unit, false);
            caption (bpmField, "BPM", true);
            caption (sigButton, "SIG", true);
        }

        paintMasterMeter (g, meterArea);

        // Cluster dividers: short crisp hairlines, inset top/bottom (matches the
        // DragHandle / panel-divider style used across the app).
        g.setColour (c::text.withAlpha (0.12f));
        for (int x : sepX)
            if (x > 0)
                g.fillRect ((float) x, (float) s::sm, 1.0f, (float) (getHeight() - 2 * s::sm));

        g.setGradientFill ({ c::accent2.withAlpha (0.55f), 0.0f, 0.0f,
                             c::accent.withAlpha (0.55f), (float) getWidth(), 0.0f, false });
        g.fillRect (0.0f, (float) getHeight() - 1.0f, (float) getWidth(), 1.0f);
    }

    void TransportBar::resized()
    {
        namespace mx = theme::metrics;
        auto r = getLocalBounds().reduced (s::md, s::sm);

        const int ic = mx::control;   // square icon buttons
        const int h = r.getHeight();

        // Everything fits a wide window. As the bar narrows the least needed
        // things go first: the marker skips, then the load readout, then the
        // time signature, and last the project name. Play, stop, record, loop,
        // the metronome, position, tempo and undo / redo always stay.
        struct Level { bool skip, cpu, sig, project; };
        static constexpr Level levels[] {
            { true,  true,  true,  true  },
            { false, true,  true,  true  },
            { false, false, true,  true  },
            { false, false, false, true  },
            { false, false, false, false }
        };
        // The load readout widens when dropouts lengthen its text, exactly when
        // it must stay readable; setEngineLoad lays out again then.
        const int loadW    = loadReadoutWidth (cpuButton, h);
        const int projectW = projectButton.preferredWidth();
        const int loopW    = loopButton.preferredWidth (h);
        const int arrangeW = sessionActive ? text_fit::buttonWidth (arrangeButton, h, 86) + s::xs : 0;
        const int sigW     = juce::jmax (52, (int) std::ceil (GlyphArrangement::getStringWidth (
                                                    theme::type::mono (15.0f), sigButton.getValue()))
                                             + 2 * ReadoutButton::valueInset);
        constexpr int timeW = 116, bpmW = 68, meterW = 56;

        auto widthFor = [&] (const Level& l)
        {
            int w = meterW + s::sm + (l.cpu ? loadW + s::sm : 0);                 // meter, load
            w += 2 * ic + s::xs + s::md;                                           // undo, redo
            if (l.project) w += projectW + 2 * s::sm;                              // project + divider
            w += (l.skip ? 5 : 3) * ic + (l.skip ? 4 : 2) * s::xs + 2 * s::sm;     // transport + divider
            w += loopW + s::xs + ic + arrangeW + 2 * s::sm;                        // loop, metronome
            w += timeW + bpmW + (l.sig ? sigW : 0);                                // readouts
            return w;
        };
        const Level* level = &levels[std::size (levels) - 1];
        for (const auto& candidate : levels)
            if (widthFor (candidate) <= r.getWidth())
            {
                level = &candidate;
                break;
            }

        auto show = [] (Component& component, bool visible)
        {
            component.setVisible (visible);
            if (! visible)
                component.setBounds ({});
        };

        show (projectButton, level->project);
        show (skipBackButton, level->skip);
        show (skipFwdButton, level->skip);
        show (playButton, true);
        show (stopButton, true);
        show (recButton, true);
        show (loopButton, true);
        show (metronomeButton, true);
        show (arrangeButton, sessionActive);
        show (timeLabel, true);
        show (bpmField, true);
        show (sigButton, level->sig);
        show (undoButton, true);
        show (redoButton, true);
        show (cpuButton, level->cpu);

        // Reserve the right-hand zone before placing left-hand clusters; this
        // guarantees they can never collide as the window narrows.
        meterArea = r.removeFromRight (meterW);
        r.removeFromRight (s::sm);
        if (cpuButton.isVisible())
        {
            cpuButton.setBounds (r.removeFromRight (loadW));
            r.removeFromRight (s::sm);
        }
        redoButton.setBounds (r.removeFromRight (ic));
        r.removeFromRight (s::xs);
        undoButton.setBounds (r.removeFromRight (ic));
        r.removeFromRight (s::md);

        // Place a component, then leave a gap to the right of it.
        auto place = [&] (juce::Component& comp, int w, int gap)
        {
            comp.setBounds (r.removeFromLeft (w));
            r.removeFromLeft (gap);
        };
        // A cluster divider: an s::sm gap, the hairline x, another s::sm gap.
        for (auto& x : sepX)
            x = 0;
        int sep = 0;
        auto divider = [&]
        {
            r.removeFromLeft (s::sm);
            if (sep < (int) std::size (sepX)) sepX[sep++] = r.getX();
            r.removeFromLeft (s::sm);
        };

        // Project.
        if (projectButton.isVisible())
        {
            projectButton.setBounds (r.removeFromLeft (projectW));
            divider();
        }

        // Transport (skip / play / stop / skip / record).
        if (skipBackButton.isVisible()) place (skipBackButton, ic, s::xs);
        place (playButton,     ic, s::xs);
        place (stopButton,     ic, s::xs);
        if (skipFwdButton.isVisible()) place (skipFwdButton, ic, s::xs);
        recButton.setBounds (r.removeFromLeft (ic));
        divider();

        // Loop, metronome and, while a Dumpster clip plays, the way back.
        place (loopButton, loopW, s::xs);
        metronomeButton.setBounds (r.removeFromLeft (ic));
        if (arrangeButton.isVisible())
        {
            r.removeFromLeft (s::xs);
            arrangeButton.setBounds (r.removeFromLeft (arrangeW - s::xs));
        }
        divider();

        // Position / tempo / signature, as one group. Each value sits under
        // its caption, so the controls start a little way down.
        const int groupW = timeW + bpmW + (sigButton.isVisible() ? sigW : 0);
        readoutBay = r.removeFromLeft (juce::jmin (groupW, r.getWidth()));
        auto cells = readoutBay;
        const int labelInset = ReadoutButton::valueInset - 5;   // a Label keeps 5 px of its own
        timeLabel.setBounds (cells.removeFromLeft (timeW).withTrimmedTop (ReadoutButton::valueTop)
                                 .withTrimmedLeft (labelInset));
        bpmField.setBounds (cells.removeFromLeft (bpmW).withTrimmedTop (ReadoutButton::valueTop)
                                .withTrimmedLeft (labelInset));
        if (sigButton.isVisible())
            sigButton.setBounds (cells.removeFromLeft (sigW));
    }

    // ── Tempo popover ───────────────────────────────────────────────────────
    // What a press on the tempo or the time signature opens: stepping or typing
    // the tempo, tapping it, choosing the signature, and the click's switch,
    // count-in, sound and output. It gathers what used to need a double-click
    // or a right-click into one place with full-size controls.
    class TempoPopover : public juce::Component,
                         private juce::Timer
    {
    public:
        explicit TempoPopover (TransportBar& owner) : bar (&owner)
        {
            namespace mx = theme::metrics;

            for (auto* button : { &slower, &faster })
                addAndMakeVisible (button);
            slower.setIcon (juce::Drawable::parseSVGPath ("M5 12h14"));
            slower.setTitle ("Slower");
            slower.setTooltip ("One beat per minute slower");
            slower.onClick = [this] { nudge (-1.0); };
            faster.setIcon (juce::Drawable::parseSVGPath ("M12 5v14M5 12h14"));
            faster.setTitle ("Faster");
            faster.setTooltip ("One beat per minute faster");
            faster.onClick = [this] { nudge (1.0); };

            addAndMakeVisible (tempo);
            tempo.setTitle ("Tempo in beats per minute");
            tempo.setFont (theme::type::mono (22.0f));
            tempo.setJustificationType (Justification::centred);
            tempo.setEditable (true, true, false);   // press to type
            tempo.setColour (Label::textColourId, c::text);
            tempo.onTextChange = [this]
            {
                if (bar == nullptr) return;
                bar->bpmField.setValue (tempo.getText().getDoubleValue());   // clamps
                if (bar->onBpmChanged) bar->onBpmChanged (bar->bpmField.getValue());
                refresh();
            };

            addAndMakeVisible (tap);
            tap.setTitle ("Tap tempo");
            tap.setTooltip ("Tap repeatedly to set the project tempo (Shift+T)");
            tap.onClick = [this] { if (bar != nullptr) bar->tapTempo(); refresh(); };

            static const std::pair<int, int> signatures[] { {4,4}, {3,4}, {2,4}, {6,8}, {5,4}, {7,8}, {12,8} };
            for (const auto& signature : signatures)
            {
                auto* chip = chips.add (new ShellTextButton (String (signature.first) + "/" + String (signature.second)));
                chip->setTitle ("Time signature " + chip->getButtonText());
                chip->onClick = [this, signature]
                {
                    if (bar != nullptr && bar->onTimeSigChanged)
                        bar->onTimeSigChanged (signature.first, signature.second);
                    refresh();
                };
                addAndMakeVisible (chip);
            }

            addAndMakeVisible (metronome);
            metronome.setButtonText ("Metronome");
            metronome.onClick = [this]
            {
                if (bar == nullptr) return;
                bar->metroOn = ! bar->metroOn;
                bar->metronomeButton.setToggleState (bar->metroOn, dontSendNotification);
                if (bar->onMetronomeToggled) bar->onMetronomeToggled (bar->metroOn);
                refresh();
            };

            addAndMakeVisible (countIn);
            countIn.setButtonText ("Count-in, one bar");
            countIn.setTooltip ("A one-bar pre-roll before recording");
            countIn.onClick = [this]
            {
                if (bar == nullptr) return;
                bar->countInOn = ! bar->countInOn;
                if (bar->onCountInToggled) bar->onCountInToggled (bar->countInOn);
                refresh();
            };

            addAndMakeVisible (clickOptions);
            clickOptions.setButtonText ("Click sound and output...");
            clickOptions.onClick = [this] { if (bar != nullptr) bar->showMetronomeMenu (clickOptions); };

            addAndMakeVisible (displayOptions);
            displayOptions.setButtonText ("Position display...");
            displayOptions.onClick = [this] { if (bar != nullptr) bar->showClockMenu (displayOptions); };

            refresh();
            startTimerHz (8);   // tapping and other parts of the app move these too
            setSize (width, contentHeight());
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (c::faint);
            g.setFont (theme::type::ui (11.0f, true));
            g.drawText ("BPM", bpmCaption, Justification::centred, false);
            g.drawText ("TIME SIGNATURE", signatureCaption, Justification::centredLeft, false);
            g.setColour (c::line);
            g.fillRect (separator);
        }

        void resized() override
        {
            namespace mx = theme::metrics;
            auto r = getLocalBounds().reduced (pad);

            auto top = r.removeFromTop (mx::controlLarge);
            slower.setBounds (top.removeFromLeft (mx::controlLarge));
            faster.setBounds (top.removeFromRight (mx::controlLarge));
            tempo.setBounds (top.withTrimmedBottom (12));
            bpmCaption = top.removeFromBottom (13);
            r.removeFromTop (gap);

            tap.setBounds (r.removeFromTop (mx::controlLarge));
            r.removeFromTop (gap + 4);

            signatureCaption = r.removeFromTop (14);
            r.removeFromTop (4);
            const int perRow = 4;
            const int chipW = (r.getWidth() - (perRow - 1) * chipGap) / perRow;
            for (int i = 0; i < chips.size(); ++i)
            {
                if (i % perRow == 0)
                {
                    if (i > 0) r.removeFromTop (chipGap);
                    rowArea = r.removeFromTop (mx::control);
                }
                chips[i]->setBounds (rowArea.removeFromLeft (chipW));
                rowArea.removeFromLeft (chipGap);
            }
            r.removeFromTop (gap + 2);
            separator = r.removeFromTop (1);
            r.removeFromTop (gap);

            for (auto* row : { static_cast<Component*> (&metronome), static_cast<Component*> (&countIn),
                               static_cast<Component*> (&clickOptions), static_cast<Component*> (&displayOptions) })
            {
                row->setBounds (r.removeFromTop (rowH));
                r.removeFromTop (4);
            }
        }

    private:
        // A labelled on/off row: the whole row is the press target.
        class SwitchRow : public juce::Button
        {
        public:
            SwitchRow() : juce::Button ({}) {}

            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                const auto area = getLocalBounds().toFloat();
                if (over || down)
                {
                    g.setColour (c::surface3);
                    g.fillRoundedRectangle (area, theme::radius::md);
                }
                if (hasKeyboardFocus (true))
                {
                    g.setColour (c::focusRing);
                    g.drawRoundedRectangle (area.reduced (1.0f), theme::radius::md, 2.0f);
                }
                g.setColour (c::text);
                g.setFont (theme::type::ui (13.0f));
                g.drawText (getButtonText(), getLocalBounds().withTrimmedLeft (8).withTrimmedRight (60),
                            Justification::centredLeft, true);

                const bool on = getToggleState();
                const juce::Rectangle<float> track (area.getRight() - 52.0f, area.getCentreY() - 13.0f, 44.0f, 26.0f);
                g.setColour (on ? c::accent : c::surface3.brighter (0.08f));
                g.fillRoundedRectangle (track, 13.0f);
                g.setColour (on ? c::accentInk : c::dim);
                g.fillEllipse (juce::Rectangle<float> (20.0f, 20.0f)
                                   .withCentre ({ on ? track.getRight() - 13.0f : track.getX() + 13.0f,
                                                  track.getCentreY() }));
            }
        };

        void nudge (double beatsPerMinute)
        {
            if (bar == nullptr) return;
            bar->bpmField.setValue (std::round (bar->bpmField.getValue() + beatsPerMinute));
            if (bar->onBpmChanged) bar->onBpmChanged (bar->bpmField.getValue());
            refresh();
        }

        void refresh()
        {
            if (bar == nullptr)
                return;
            if (! tempo.isBeingEdited())
                tempo.setText (String (bar->bpmField.getValue(), 1), dontSendNotification);
            tap.setButtonText (bar->tapLabel);
            tap.setToggleState (bar->tapActive, dontSendNotification);
            for (auto* chip : chips)
                chip->setToggleState (chip->getButtonText() == bar->sigButton.getValue(), dontSendNotification);
            metronome.setToggleState (bar->metroOn, dontSendNotification);
            countIn.setToggleState (bar->countInOn, dontSendNotification);
        }

        void timerCallback() override   { refresh(); }

        int contentHeight() const
        {
            namespace mx = theme::metrics;
            const int chipRows = (chips.size() + 3) / 4;
            return 2 * pad + mx::controlLarge + gap + mx::controlLarge + gap + 4 + 14 + 4
                 + chipRows * mx::control + (chipRows - 1) * chipGap + gap + 2 + 1 + gap
                 + 4 * (rowH + 4) - 4;
        }

        static constexpr int width = 300, pad = 12, gap = 8, chipGap = 6, rowH = 40;

        Component::SafePointer<TransportBar> bar;
        ShellTextButton slower, faster, tap, clickOptions, displayOptions;
        juce::Label tempo;
        juce::OwnedArray<ShellTextButton> chips;
        SwitchRow metronome, countIn;
        juce::Rectangle<int> bpmCaption, signatureCaption, separator, rowArea;
    };

    void TransportBar::showTempoPopover (juce::Component& anchor)
    {
        // Inside the app window, so it opens below the readout and stays within
        // the window instead of floating over the desktop beside it.
        auto* parent = getParentComponent();
        const auto area = parent != nullptr ? parent->getLocalArea (&anchor, anchor.getLocalBounds())
                                            : anchor.getScreenBounds();
        juce::CallOutBox::launchAsynchronously (std::make_unique<TempoPopover> (*this), area, parent);
    }

    void TransportBar::setProject (const String& name, bool edited, bool hasFile)
    {
        const auto before = projectButton.preferredWidth();
        projectButton.setProject (name, edited, hasFile);
        if (projectButton.preferredWidth() != before)
            resized();
    }

    void TransportBar::refreshHistory()
    {
        const bool canUndo = canUndoFn && canUndoFn();
        const bool canRedo = canRedoFn && canRedoFn();
        undoButton.setEnabled (canUndo);
        redoButton.setEnabled (canRedo);

        const String undoTip = "Undo" + ((canUndo && undoNameFn) ? " " + undoNameFn() : String());
        const String redoTip = "Redo" + ((canRedo && redoNameFn) ? " " + redoNameFn() : String());
        if (undoButton.getTooltip() != undoTip) undoButton.setTooltip (undoTip);
        if (redoButton.getTooltip() != redoTip) redoButton.setTooltip (redoTip);
    }
}
