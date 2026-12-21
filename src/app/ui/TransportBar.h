#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <cmath>
#include "model/TapTempo.h"
#include "model/TransportTime.h"
#include "theme/Tokens.h"
#include "SegmentedControl.h"
#include "ShellButton.h"

namespace dishsoap
{
    // A transport button that paints a vector glyph (play/stop/record/skip) on
    // the app's themed button background. Reuses the LookAndFeel so it matches
    // the flat/glossy chrome; lights up via the toggle state.
    class TransportIconButton : public juce::Button
    {
    public:
        enum class Icon { play, stop, record, skipBack, skipForward, metronome, countIn };

        explicit TransportIconButton (Icon i) : juce::Button ({}), icon (i) {}
        void setIcon (Icon i) { icon = i; repaint(); }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            namespace c = theme::colour;
            const bool on = getToggleState();
            const auto bg = on ? findColour (juce::TextButton::buttonOnColourId)
                               : findColour (juce::TextButton::buttonColourId);
            getLookAndFeel().drawButtonBackground (g, *this, bg, over, down);

            auto r = getLocalBounds().toFloat();
            const float s = juce::jmin (r.getWidth(), r.getHeight());
            auto box = r.withSizeKeepingCentre (s * 0.42f, s * 0.42f);
            const auto fg = on ? c::accentInk : c::text;

            // The shared LookAndFeel dims the button shell; vector glyphs are
            // painted here, so mirror that state for one coherent control.
            if (! isEnabled())
                g.beginTransparencyLayer (0.38f);

            using juce::Path;
            switch (icon)
            {
                case Icon::play:
                {
                    Path t; t.addTriangle (box.getX(), box.getY(),
                                           box.getX(), box.getBottom(),
                                           box.getRight(), box.getCentreY());
                    g.setColour (on ? c::accentInk : c::good);
                    g.fillPath (t);
                    break;
                }
                case Icon::stop:
                    g.setColour (fg);
                    g.fillRoundedRectangle (box, 1.5f);
                    break;
                case Icon::record:
                    // A round red dot — brightens to the ink colour while armed.
                    g.setColour (on ? c::accentInk : c::rec);
                    g.fillEllipse (box);
                    break;
                case Icon::skipBack:
                {
                    g.setColour (fg);
                    g.fillRect (box.getX(), box.getY(), s * 0.06f, box.getHeight());   // bar
                    Path t; t.addTriangle (box.getRight(), box.getY(),
                                           box.getRight(), box.getBottom(),
                                           box.getX() + s * 0.10f, box.getCentreY());
                    g.fillPath (t);
                    break;
                }
                case Icon::skipForward:
                {
                    g.setColour (fg);
                    g.fillRect (box.getRight() - s * 0.06f, box.getY(), s * 0.06f, box.getHeight());
                    Path t; t.addTriangle (box.getX(), box.getY(),
                                           box.getX(), box.getBottom(),
                                           box.getRight() - s * 0.10f, box.getCentreY());
                    g.fillPath (t);
                    break;
                }
                case Icon::metronome:
                {
                    // A metronome: an upward triangular body with a pendulum arm.
                    g.setColour (fg);
                    Path body;
                    body.addTriangle (box.getX() + box.getWidth() * 0.18f, box.getBottom(),
                                      box.getRight() - box.getWidth() * 0.18f, box.getBottom(),
                                      box.getCentreX(), box.getY());
                    g.strokePath (body, juce::PathStrokeType (1.2f));
                    g.drawLine (box.getCentreX(), box.getBottom() - box.getHeight() * 0.10f,
                                box.getCentreX() + box.getWidth() * 0.24f, box.getY() + box.getHeight() * 0.32f, 1.4f);
                    break;
                }
                case Icon::countIn:
                {
                    // A small clock face — count-in is a pre-roll countdown.
                    g.setColour (fg);
                    g.drawEllipse (box, 1.2f);
                    g.drawLine (box.getCentreX(), box.getCentreY(),
                                box.getCentreX(), box.getY() + box.getHeight() * 0.20f, 1.3f);
                    g.drawLine (box.getCentreX(), box.getCentreY(),
                                box.getRight() - box.getWidth() * 0.24f, box.getCentreY(), 1.3f);
                    break;
                }
            }

            if (! isEnabled())
                g.endTransparencyLayer();
        }

    private:
        Icon icon;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransportIconButton)
    };

    // A numeric label you can DRAG vertically to nudge the value, or
    // double-click to type one in. Used for the transport's BPM field.
    class DragValueLabel : public juce::Label
    {
    public:
        std::function<void (double)> onValue;   // fired with the new value

        void configure (double minV, double maxV, double sensitivity, int decimals)
        {
            lo = minV; hi = maxV; sens = sensitivity; dp = decimals;
            setEditable (false, true, false);   // double-click to type
            setWantsKeyboardFocus (true);
        }

        void setValue (double v) { value = juce::jlimit (lo, hi, v); setText (juce::String (value, dp), juce::dontSendNotification); }
        double getValue() const  { return value; }

        void mouseDown (const juce::MouseEvent& e) override { startY = e.position.y; startVal = value; dragged = false; }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (std::abs (e.position.y - startY) > 2.0f) dragged = true;
            if (! dragged) return;
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setValue (startVal - (double) (e.position.y - startY) * sens);   // up = larger
            if (onValue) onValue (value);
        }
        void mouseUp (const juce::MouseEvent&) override { setMouseCursor (juce::MouseCursor::NormalCursor); }
        bool keyPressed (const juce::KeyPress& key) override
        {
            const int direction = key == juce::KeyPress::upKey   ? 1
                                : key == juce::KeyPress::downKey ? -1 : 0;
            if (direction == 0)
                return juce::Label::keyPressed (key);
            setValue (value + direction * sens);
            if (onValue) onValue (value);
            return true;
        }

    private:
        double value = 0.0, lo = 0.0, hi = 1.0, startVal = 0.0, sens = 1.0;
        float startY = 0.0f;
        int dp = 1;
        bool dragged = false;
    };

    // The project's name over its saved state, at the left of the top bar.
    // A tablet has no window title bar, so this is where the project is named;
    // pressing it opens the File menu.
    class ProjectButton : public juce::Button
    {
    public:
        ProjectButton() : juce::Button ({}) {}

        void setProject (const juce::String& newName, bool isEdited, bool hasFile)
        {
            const auto newState = isEdited ? juce::String ("Edited")
                                : hasFile  ? juce::String ("Saved")
                                           : juce::String ("Not saved yet");
            if (newName == name && newState == state)
                return;
            name = newName;
            state = newState;
            setTitle ("Project: " + name + ", " + state.toLowerCase());
            repaint();
        }

        const juce::String& projectName() const noexcept   { return name; }

        // Room for the whole name, within sensible limits.
        int preferredWidth() const
        {
            const auto wide = juce::GlyphArrangement::getStringWidth (nameFont(), name);
            return juce::jlimit (96, 200, (int) std::ceil (wide) + 2 * inset);
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            namespace c = theme::colour;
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

            const int nameH = 18, stateH = 14;
            const int top = (getHeight() - nameH - stateH) / 2;
            const auto text = getLocalBounds().reduced (inset, 0);
            g.setColour (c::text);
            g.setFont (nameFont());
            g.drawText (name, text.getX(), top, text.getWidth(), nameH,
                        juce::Justification::centredLeft, true);
            g.setColour (c::dim);
            g.setFont (theme::type::ui (11.0f));
            g.drawText (state, text.getX(), top + nameH, text.getWidth(), stateH,
                        juce::Justification::centredLeft, true);
        }

    private:
        static juce::Font nameFont()   { return theme::type::ui (14.0f, true); }
        static constexpr int inset = 8;
        juce::String name { "Untitled" }, state { "Not saved yet" };
    };

    // One value in the top bar's readout group (the time signature). It has no
    // frame of its own: the group paints the caption and the surround, and this
    // paints the value and takes the press.
    class ReadoutButton : public juce::Button
    {
    public:
        ReadoutButton() : juce::Button ({}) {}

        void setValue (const juce::String& newValue)
        {
            if (newValue == value)
                return;
            value = newValue;
            repaint();
        }
        const juce::String& getValue() const noexcept   { return value; }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            namespace c = theme::colour;
            if (over || down)
            {
                g.setColour (c::surface3);
                g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), theme::radius::sm);
            }
            g.setColour (c::text);
            g.setFont (theme::type::mono (15.0f));
            g.drawText (value, getLocalBounds().withTrimmedTop (valueTop).withTrimmedLeft (valueInset),
                        juce::Justification::centredLeft, false);
        }

        static constexpr int valueTop = 12, valueInset = 8;

    private:
        juce::String value;
    };

    // The top transport bar: project name, transport buttons, the readout group,
    // project/file actions, and output controls (test tone, master gain,
    // audio settings).
    //
    // It owns no audio or model state; it just raises callbacks. MainComponent
    // wires those to the engine / model / device manager — keeping the UI ↔
    // engine boundary the architecture requires.
    class TransportBar : public juce::Component
    {
    public:
        TransportBar();

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;     // a press on the tempo opens its options
        void lookAndFeelChanged() override;                  // re-skin cached colours live

        // Feedback from the app (playhead readout, play state, loaded gain).
        void setTimeSeconds (double seconds);          // → absolute position formats
        void setSampleRate (double sampleRate);        // → samples readout
        void setBarsBeats (int bar, int beat, int tick);   // → the main position readout
        void setPlaying (bool isPlaying);
        void setRecording (bool isRecording);
        void setBpm (double bpm);          // reflect model state; no callback
        void setTimeSig (int numerator, int denominator);  // reflect model state
        void setLooping (bool on);         // reflect engine/timeline state
        void setMetronome (bool on);       // reflect engine state (+ light the button)
        void setMetronomeOptions (int subdivision, float levelDb, bool toCue);
        void setCountIn (bool on);         // reflect count-in armed state
        // The project's name and whether it has unsaved changes or a file yet.
        void setProject (const juce::String& name, bool edited, bool hasFile);
        // Re-read whether undo and redo are possible; call when history may have moved.
        void refreshHistory();
        void setMasterLevels (float left01, float right01);   // → the stereo master meter (engine peak)

        // Engine load readout: 0..1+ of the block budget, plus a sticky count
        // of blocks that overran (i.e. audible dropouts). Click it to clear.
        void setEngineLoad (float load01, int overruns, int diskDropouts,
                            int diskProtectionLevel = 0);
        void setAudioDeviceDetails (const juce::String&);
        std::function<void()> onClearOverruns;
        void setPunch (bool on)   { punchOn = on; }   // reflected as a menu checkmark
        void setMidiRecordMode (int m) { midiRecMode = m; }   // 0 new, 1 overdub, 2 replace

        // Wired by MainComponent.
        std::function<void()>       onPlay;
        std::function<void()>       onStop;
        std::function<void()>       onRecord;   // toggle record
        std::function<void()>       onPanic;    // MIDI panic — silence all stuck notes
        std::function<void()>       onBackToArrangement;  // stop all session (Dumpster) clips

        // Lit + clickable only while a Dumpster clip is playing (session owns a
        // track); polled from the engine each UI tick by MainComponent.
        void setSessionActive (bool active);
        std::function<void()>       onSkipBack;     // previous marker / start
        std::function<void()>       onSkipForward;  // next marker / end
        std::function<void()>       onLoadAudio;        // add a .wav to the timeline
        std::function<void()>       onChopAudioFile;    // open a file in Chop to samples
        std::function<void()>       onNewProject;       // template chooser
        std::function<void()>       onSaveProject;
        std::function<void()>       onSaveProjectAs;
        std::function<void()>       onOpenProject;
        std::function<void()>       onArchiveUnusedMedia;
        std::function<bool()>       canArchiveUnusedMediaFn;
        std::function<void()>       onProjectMetadata;
        std::function<void()>       onSaveVersion;
        std::function<void()>       onOpenVersion;
        std::function<bool()>       canSaveVersionFn;
        std::function<bool()>       canOpenVersionFn;
        // Open Recent: the host supplies the list when the menu opens (so it is
        // never stale) and receives the chosen path back. An empty path means
        // "clear the list".
        std::function<juce::StringArray()>      recentProjectsFn;
        std::function<void (juce::String)>      onOpenRecent;

    private:
        // The list the currently-open menu was built from, so a click resolves
        // against what the user actually saw.
        juce::StringArray recentPaths;
    public:
        std::function<void()>       onExport;           // bounce mix / stems
        std::function<void()>       onExportMidi;       // write MIDI tracks to a .mid
        std::function<void()>       onImportDawProject; // import a cross-DAW .dawproject
        std::function<void()>       onExportDawProject; // export to cross-DAW .dawproject
        std::function<void (bool)>  onPunchToggled;     // auto-punch record in the loop region
        std::function<void (int)>   onMidiRecordMode;   // 0 new take, 1 overdub, 2 replace
        std::function<void (int)>   onAudioRecordMode;  // 0 take, 1 layer, 2 replace
        std::function<void()>       onCaptureMidi;      // retrospective capture
        std::function<void()>       onMidiClockSettings; // MIDI + Ableton Link sync settings
        std::function<void (bool)>  onTestToneToggled;
        // Timeline edit tool: 0 select, 1 split, 2 draw, 3 erase, 4 mute.
        void tapTempo();            // toolbar button + Shift+T share one clock

        // Shared menu definitions, so the in-toolbar Menu button and the native
        // macOS menu bar can never drift apart. `which`: 0 File, 1 Edit,
        // 2 Track, 3 About.
        juce::PopupMenu buildMenu (int which);
        juce::PopupMenu buildDockPanelsMenu();
        void handleMenuResult (int itemId);
        static juce::StringArray menuNames() { return { "File", "Edit", "Track", "Help" }; }

        std::function<void()>       onCommandPalette;
        std::function<void()>       onFullScreen;
        std::function<void()>       onDistractionFree;
        std::function<void()>       onOpenMidiMappings;
        std::function<void()>       onOpenTuner;
        std::function<void()>       onOpenScope;

        std::function<void()>       onZoomOut;       // timeline zoom
        std::function<void()>       onZoomIn;
        std::function<void()>       onZoomFit;
        std::function<void()>       onOpenSettings;
        std::function<void()>       onQuit;   // File > Quit (not on macOS)
        std::function<void()>       onOpenAbout;          // Help > About

        // Shows the File / Edit / Track / Help menu beside `target`. The
        // menu belongs to this bar because it owns the commands; the button
        // that opens it is the Menu item on the shell rail.
        void showMenuFor (juce::Component& target);
        std::function<void()>       onShowShortcuts;      // Help > Keyboard shortcuts
        std::function<void()>       onGuidedTour;         // Help > Guided tour
        std::function<void()>       onReportBug;          // Help > Report a bug...
        std::function<void()>       onSendFeedback;       // Help > Send feedback...
        std::function<void()>       onCopySystemInfo;     // Help > Copy system info
        std::function<void (int)>   onToggleDockPanel;    // Edit > Dock panels
        std::function<void()>       onRedockAllDockPanels;
        std::function<bool (int)>   isDockPanelDetachedFn;
        std::function<bool (int)>   isDockPanelAvailableFn;
        std::function<void (double)> onBpmChanged;        // project tempo
        std::function<void (double, int)> onTapTempo;     // filtered BPM, taps in sequence
        std::function<void (int, int)> onTimeSigChanged;  // numerator, denominator
        std::function<void (bool)>  onLoopToggled;        // cycle on/off
        std::function<void (bool)>  onMetronomeToggled;   // click on/off
        std::function<void (int)>   onMetronomeSubdivision;
        std::function<void (float)> onMetronomeLevel;
        std::function<void (bool)>  onMetronomeRoute;
        std::function<void (bool)>  onCountInToggled;     // arm/disarm record count-in

        // Edit menu — undo/redo. The query lambdas let the menu reflect live
        // state (enabled? what's the next action called?) without TransportBar
        // owning the UndoManager.
        std::function<void()>       onUndo, onRedo;
        std::function<bool()>       canUndoFn, canRedoFn;
        std::function<juce::String()> undoNameFn, redoNameFn;
        // Track menu — add a track of the given kind ("audio"/"midi"/"bus"/"return").
        std::function<void (juce::String)> onAddTrack;

    private:
        void applyColours();   // single source for the cached child colours
        void showMetronomeMenu (juce::Component& target);   // click sound, level and output
        void showClockMenu (juce::Component& target);       // position display format
        void showTempoPopover (juce::Component& anchor);    // tempo, tap, signature, click, count-in
        friend class TempoPopover;
        void renderClock();    // draw the position readout in the current format

        // Stereo master output meter, painted on the right of the bar.
        // meterL/R follow the engine peak; holdL/R hold the recent peak and
        // decay slowly for a readable "peak tick". Updated at the 30 Hz timer
        // cadence (message thread) — no per-frame allocation.
        void paintMasterMeter (juce::Graphics&, juce::Rectangle<int>);
        void paintMeterColumn (juce::Graphics&, juce::Rectangle<float>, float level, float hold);
        float meterL = 0.0f, meterR = 0.0f, holdL = 0.0f, holdR = 0.0f;
        juce::Rectangle<int> meterArea;
        juce::TextButton cpuButton { "0%" };   // engine load / dropout counter
        float cpuLoad = 0.0f;
        int   cpuOverruns = 0;
        int   diskDropouts = 0;
        int   diskProtection = 0;
        juce::String audioDeviceDetails;

        // X positions of the two cluster-divider hairlines (transport | record
        // tools | position/tempo), computed in resized(), painted in paint().
        int sepX[3] = { 0, 0, 0 };
        juce::Rectangle<int> readoutBay;   // surround for position / tempo / signature

        // Position readout: left-click cycles units; right-click chooses an
        // exact mode and the SMPTE frame rate.
        transport_time::Mode clockMode = transport_time::Mode::barsBeats;
        transport_time::FrameRate timecodeRate = transport_time::FrameRate::fps30;
        int    lastBar = 1, lastBeat = 1, lastTick = 0;
        double lastSeconds = 0.0;
        double lastSampleRate = 44100.0;


        TransportIconButton skipBackButton { TransportIconButton::Icon::skipBack };
        TransportIconButton playButton     { TransportIconButton::Icon::play };
        TransportIconButton stopButton     { TransportIconButton::Icon::stop };
        TransportIconButton skipFwdButton  { TransportIconButton::Icon::skipForward };
        TransportIconButton recButton      { TransportIconButton::Icon::record };
        TransportIconButton metronomeButton { TransportIconButton::Icon::metronome }; // click on/off
        ShellTextButton loopButton  { "Loop" };    // cycle toggle
        ProjectButton   projectButton;             // name + saved state; opens the File menu
        ShellTextButton undoButton, redoButton;
        bool countInOn = false;                    // record pre-roll; switched in the tempo popover
        bool sessionActive = false;                // a Dumpster clip is playing
        juce::TextButton arrangeButton { "Back to arrangement" };  // stop session clips -> arrangement

        // Edit tools. Select is the default and leaves every existing gesture
        // alone; the rest turn a modifier you have to know into a click.
        juce::Label      timeLabel;                 // musical / elapsed / samples / SMPTE
        DragValueLabel   bpmField;                  // drag/type project tempo
        ReadoutButton    sigButton;                 // time signature; press for tempo options
        juce::String     tapLabel { "Tap tempo" };  // "Tap tempo", or the running tap count
        bool             tapActive = false;
        tap_tempo::Estimator tapEstimator;
        int tapFeedbackGeneration = 0;

        // One menu for the file / view / tool actions, keeping the bar clean
        // (New, Open, Save, Load audio, Export, Metronome, Test tone, Zoom,
        // Settings, About).
        bool toneOn = false, metroOn = false, punchOn = false;   // checkable states in the menu
        int  midiRecMode = 0;                                    // 0 new, 1 overdub, 2 replace
        int audioRecMode = 0;   // 0 take (stash), 1 layer, 2 replace
        int metroSubdivision = 1;
        float metroLevelDb = 0.0f;
        bool metroToCue = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransportBar)
    };
}
