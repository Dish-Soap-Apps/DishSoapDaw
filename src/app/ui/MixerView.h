#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <set>
#include <functional>
#include "../model/ProjectModel.h"
#include "../engine/PlaybackEngine.h"
#include "ShellDensity.h"
#include "ShellButton.h"

namespace dishsoap
{
    // The mixer panel: one channel strip per track — audio, bus and return
    // alike (a bus IS a track here, so it gets the same fader/pan/M/S for
    // free). Plus a master strip and an add-track menu (+ Audio / Bus / Return).
    //
    // Per strip: name (tinted by kind), pan, send mini-sliders, fader, meter,
    // output selector, M/S/W. Right-click manages sends (add/remove/pre-post).
    //
    // Strips EDIT THE MODEL ONLY (undoably) — never the engine. Each strip
    // listens to its track node, so undo/redo/load move the controls too.
    // Meters are the one engine→UI path, fed by MainComponent's timer.
    // W (write) records fader/pan moves into automation lanes while playing.
    class MixerView : public juce::Component,
                      private juce::ValueTree::Listener
    {
    public:
        explicit MixerView (ProjectModel&);
        ~MixerView() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;   // re-skin master strip colours live
        void mouseDown (const juce::MouseEvent&) override;

        // Called at UI rate with fresh block peaks from the engine.
        void updateMeters (const PlaybackEngine&);
        void showMeterMenu();

        // The Sends and I/O switches beside the strips: each hides or shows a
        // section on every strip, so a mix can be read as faders alone or as
        // a full console. The host remembers the choice between sessions.
        bool showsSends() const         { return sendsShown; }
        bool showsInputOutput() const   { return inputOutputShown; }
        void setSections (bool sends, bool inputOutput);
        std::function<void (bool sends, bool inputOutput)> onSectionsChanged;

        // Read-only transport probe for automation writing (atomics only).
        void setEngineProbe (const PlaybackEngine* e)   { engineProbe = e; }

        std::function<void (juce::String)> onAddTrack;  // kind: audio|midi|bus|return
        std::function<void (juce::ValueTree)> onSelectTrack;       // any strip selection
        std::function<void (juce::ValueTree)> onOpenPluginChain;   // FX button
        struct NativeModuleTelemetry
        {
            std::array<float, 24> spectrum {};
            std::array<float, 24> response {};
            int spectrumPoints = 0;
            float gainReductionDb = 0.0f;
            float inputLevel = 0.0f;
            float outputLevel = 0.0f;
            float thresholdDb = -18.0f;
            float ratio = 2.0f;
        };
        std::function<NativeModuleTelemetry (juce::ValueTree,
                                             ProjectModel::NativeModule)> getNativeModuleTelemetry;
        std::function<void (juce::ValueTree)> onChooseInstrument;  // MIDI-strip instrument slot
        // Delete goes through the host so BOTH surfaces (mixer strip and
        // timeline header) show the same confirmation and undo name.
        std::function<void (juce::ValueTree)> onDeleteTrack;
        // Channel-strip presets + mod matrix: the host owns the file dialogs
        // and the plugin re-instantiation, so the strip just asks.
        std::function<void (juce::ValueTree)> onSaveStripPreset;
        std::function<void (juce::ValueTree)> onLoadStripPreset;
        std::function<void (juce::ValueTree)> onOpenModulation;
        std::function<void (juce::String)>    onOpenPluginEditor;  // rack row -> plugin window
        std::function<void()>                 onOpenMasterChain;   // master FX
        std::function<void (ProjectModel::NativeModule)> onOpenMasterNativeModule;
        std::function<void (juce::ValueTree, juce::File)> onLoadPreset;  // drop a preset on a strip
        struct InputChannelInfo
        {
            int deviceChannel = 0;   // physical channel index, stable across enabled-mask changes
            juce::String name;
        };
        struct MidiOutputInfo
        {
            juce::String identifier;
            juce::String name;
        };
        // Current active device inputs / MIDI outputs, supplied by the host.
        // Keeping device ownership out of the mixer preserves the UI/model boundary.
        std::function<std::vector<InputChannelInfo>()> getInputChannels;
        std::function<std::vector<MidiOutputInfo>()>   getMidiOutputs;

        // Clicking a lit clip indicator clears the engine's latch. Routed out
        // through the host because updateMeters only sees a const engine.
        std::function<void (int)> onClearTrackClip;   // track index; -1 = master
        std::function<void()> onResetLoudness;         // clears integrated/LRA program history
        std::function<void (bool)> onPreFaderMetering; // meter right-click toggle
        std::function<void (bool)> onMonitorMono;      // monitor section (master strip)
        std::function<void (bool)> onMonitorDim;
        std::function<void (int)>  onMonitorSolo;      // 0 both, 1 L, 2 R
        std::function<void (bool)> onMonitorHeadphones; // false speakers, true headphones

        void setSelectedTrack (juce::ValueTree track);
        bool isTrackSelected (const juce::ValueTree& track) const
        {
            return selectedTrackId.isNotEmpty()
                && track[ids::id].toString() == selectedTrackId;
        }
        std::function<void (bool)> onMonitorReference;
        void setMonitorProfileState (bool headphones, bool reference);
        bool preFaderMeters = false;                   // mirror of the engine flag (display)

    private:
        // ── A meter: RMS fill + peak-hold line, UI-side falloff. The master
        //    runs in stereo mode (separate L/R) and shows a dB ruler.
        class Meter : public juce::Component
        {
        public:
            void setLevels (float peak, float rms)
            {
                rmsDisp = rms * 0.4f + rmsDisp * 0.6f;
                if (peak >= peakHold) { peakHold = peak; holdAge = 0; }
                else if (++holdAge > 20) peakHold = juce::jmax (peak, peakHold * 0.955f);
                repaint();
            }
            void setLevelsStereo (float peakL, float peakR)
            {
                if (peakL >= hL) { hL = peakL; ageL = 0; } else if (++ageL > 20) hL = juce::jmax (peakL, hL * 0.955f);
                if (peakR >= hR) { hR = peakR; ageR = 0; } else if (++ageR > 20) hR = juce::jmax (peakR, hR * 0.955f);
                fL = peakL * 0.5f + fL * 0.5f;
                fR = peakR * 0.5f + fR * 0.5f;
                repaint();
            }
            void setStereo (bool s)    { stereo = s; }
            void setShowRuler (bool r) { showRuler = r; }

            // Painted cue that the tap point moved: meters that silently switch
            // to pre-fader are how a mix gets balanced against the wrong level.
            void setPreBadge (bool p)  { if (preBadge != p) { preBadge = p; repaint(); } }
            void paint (juce::Graphics&) override;

            // Clip indicator: latched by the ENGINE (a few overloaded samples
            // would fall between UI frames otherwise), shown here, cleared by
            // clicking the meter.
            void setClipped (bool c)
            {
                if (c == clipped) return;
                clipped = c;
                repaint();
            }
            bool isClipped() const noexcept { return clipped; }
            std::function<void()> onClearClip;   // set by the strip / master
            std::function<void()> onShowMenu;    // right-click: metering options

            // A meter is pure paint(), so a screen reader would find nothing at
            // all here. Reporting it as a READ-ONLY VALUE rather than a plain
            // group means the level can actually be read out, in dB, which is
            // the only form of this information that is any use non-visually.
            struct MeterAccessibility : public juce::AccessibilityHandler
            {
                explicit MeterAccessibility (Meter& m)
                    : juce::AccessibilityHandler (m, juce::AccessibilityRole::slider,
                                                  juce::AccessibilityActions{},
                                                  { std::make_unique<ValueInterface> (m) }),
                      meter (m) {}

                struct ValueInterface : public juce::AccessibilityValueInterface
                {
                    explicit ValueInterface (Meter& m) : meter (m) {}
                    bool isReadOnly() const override { return true; }
                    double getCurrentValue() const override
                    {
                        return juce::Decibels::gainToDecibels (meter.currentLevel(), -60.0f);
                    }
                    juce::String getCurrentValueAsString() const override
                    {
                        const auto db = getCurrentValue();
                        return (meter.isClipped() ? juce::String ("clipping, ") : juce::String())
                             + (db <= -59.9 ? juce::String ("silent")
                                            : juce::String (db, 1) + " decibels");
                    }
                    void setValue (double) override {}
                    void setValueAsString (const juce::String&) override {}
                    AccessibleValueRange getRange() const override
                    {
                        return { AccessibleValueRange::MinAndMax { -60.0, 6.0 }, 0.1 };
                    }
                    Meter& meter;
                };

                Meter& meter;
            };

            std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
            {
                return std::make_unique<MeterAccessibility> (*this);
            }

            // The level a reader should report: the loudest side for a stereo
            // meter, the held peak for a mono one.
            float currentLevel() const
            {
                return stereo ? juce::jmax (hL, hR) : peakHold;
            }
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (e.mods.isPopupMenu()) { if (onShowMenu) onShowMenu(); return; }
                if (clipped && onClearClip) onClearClip();
            }

        private:
            float rmsDisp = 0.0f, peakHold = 0.0f; int holdAge = 0;
            float fL = 0.0f, fR = 0.0f, hL = 0.0f, hR = 0.0f; int ageL = 0, ageR = 0;
            bool stereo = false, showRuler = false, clipped = false, preBadge = false;
        };

        class NativeDeviceButton : public juce::TextButton
        {
        public:
            NativeDeviceButton (ProjectModel::NativeModule m, const juce::String& text)
                : juce::TextButton (text), module (m) {}

            void setTelemetry (NativeModuleTelemetry next)
            {
                telemetry = next;
                repaint();
            }
            void paintButton (juce::Graphics&, bool highlighted, bool down) override;

        private:
            ProjectModel::NativeModule module;
            NativeModuleTelemetry telemetry;
        };

        // ── One track's strip ─────────────────────────────────────────────────
        class ChannelStrip : public juce::Component,
                             public  juce::DragAndDropTarget,
                             private juce::ValueTree::Listener
        {
        public:
            ChannelStrip (MixerView&, juce::ValueTree track);
            ~ChannelStrip() override;

            void resized() override;
            void paint (juce::Graphics&) override;
            void lookAndFeelChanged() override;                  // re-skin cached colours live
            void mouseDown (const juce::MouseEvent&) override;   // right-click: the strip's menus
            void mouseDrag (const juce::MouseEvent&) override;   // drag strip → route to a bus
            void mouseDoubleClick (const juce::MouseEvent&) override;   // on the name: rename

            // Drop a strip onto a bus/return strip to route it there.
            bool isInterestedInDragSource (const SourceDetails&) override;
            void itemDragEnter (const SourceDetails&) override;
            void itemDragExit  (const SourceDetails&) override;
            void itemDropped   (const SourceDetails&) override;

            juce::ValueTree track;
            Meter meter;
            bool dragHover = false;
            bool folderStrip = false;   // visual hierarchy only: no audio controls or meter

            // Per-UI-tick automation: latch-write the held value (until stop) and
            // read the fader/pan back from the curve when not being touched.
            void tickAutomation (bool playing, double playheadSeconds);
            void applyStripVisibility();

        private:
            void applyColours();   // cached child colours, for live re-skin
            void refreshFromModel();
            void rebuildSendRows();
            void refreshInstrumentButton();
            void showInstrumentMenu();
            void showOutputMenu();
            void showInputMenu();
            void applyAccessibleNames();   // screen-reader names, including the track's
            // Everything a strip can do that has no control of its own:
            // rename, listen and pan modes, resets, sends, strip presets,
            // delete. The options chip opens it; so does a right-click.
            void showStripMenu (juce::Component* target);
            void showFolderMenu (juce::Component* target);
            void showListenMenu (juce::Component* target);
            void showPanModeMenu (juce::Component* target);
            void showAddSendMenu();
            void applyListenChoice (int choice);    // 1 solo, 2 PFL, 3 toggle solo-safe
            void applyPanModeChoice (int choice);   // 1 balance, 2 stereo, 3 dual
            std::vector<juce::ValueTree> addableSendTargets() const;
            void paintKindGlyph (juce::Graphics&, juce::Rectangle<float> box) const;
            bool wouldCreateCycle (const juce::String& destId) const;
            void maybeWriteAutomation (const juce::Identifier& param, float value);
            // Same rule, for lanes whose name is built at runtime (sends are
            // keyed by destination id).
            void maybeWriteAutomationRef (const juce::String& paramRef, float value);
            bool laneValue (const juce::Identifier& param, double t, float& out) const;
            bool laneValueRef (const juce::String& paramRef, double t, float& out) const;
            bool combinedLaneValue (const juce::Identifier& param, double t,
                                    float staticValue, float& out) const;

            void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
            void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
            void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;

            MixerView&    owner;
            ProjectModel& model;

            // The chip at the head of the strip: shows what kind of track
            // this is, and opens the strip's options when pressed.
            struct OptionsChip final : juce::Button
            {
                OptionsChip() : juce::Button ({}) {}
                std::function<void (juce::Graphics&, juce::Rectangle<float>, bool)> draw;
                void paintButton (juce::Graphics& g, bool over, bool down) override
                {
                    if (draw) draw (g, getLocalBounds().toFloat(), over || down);
                }
            };
            OptionsChip      optionsButton;
            juce::TextButton addSendButton { "+ Send" };
            juce::Label      nameLabel;
            juce::Slider     trimKnob;                  // input trim, pre-inserts
            juce::Label      trimCaption { {}, "trim" };
            juce::TextButton polarityButton { "0" };    // polarity invert (drawn as a slashed O)
            juce::TextButton hpButton { "HP" };         // input high-pass: off, or the cutoff in Hz
            void showHighPassMenu();
            juce::Slider     panKnob;
            juce::Slider     panRightKnob;
            // The tooltip has to name the mode: the knob looks identical in
            // both, so it is the only place the setting is visible.
            void refreshPanTooltip()
            {
                using PM = ProjectModel::TrackPanMode;
                const auto mode = ProjectModel::getTrackPanMode (track);
                if (mode == PM::dual)
                {
                    panKnob.setTooltip (
                        "Dual pan: left input position (double-click = hard left). Right-click to change mode.");
                    panRightKnob.setTooltip (
                        "Dual pan: right input position (double-click = hard right). Right-click to change mode.");
                }
                else
                    panKnob.setTooltip (juce::String ("Pan (double-click to centre) - ")
                        + (mode == PM::stereo
                               ? "stereo mode: moves the whole image"
                               : "balance mode: turns one side down")
                        + ". Right-click to change.");
            }
            juce::Label      panCaption { {}, "pan" };
            juce::Slider     fader;
            juce::Label      dbReadout;                 // big gain number under the fader
            juce::TextButton instrumentButton;          // dedicated MIDI-track instrument slot
            juce::TextButton fxButton { "FX" };

            // Hosted inserts are collapsed to this single FX-count doorway.
            void refreshDeviceButtons();
            juce::TextButton outputButton;              // "-> Master" / "-> Bus" (opens routing menu)
            juce::TextButton inputButton;               // "In 1" / "In 1/2" (audio tracks)
            juce::TextButton muteButton  { "M" };
            juce::TextButton soloButton  { "S" };
            // Per-track automation mode. Was a W arm plus a global Touch/Latch
            // switch; a mode per track is what a mix actually needs - you ride
            // the vocal in Latch while everything else stays in Read.
            juce::TextButton writeButton { "A" };
            void showAutoModeMenu();
            ProjectModel::AutoMode autoMode() const
            { return ProjectModel::getTrackAutoMode (track); }
            juce::TextButton armButton   { "R" };   // record-arm (audio tracks)

            // Latch state: once a W-armed control is touched in Latch mode it keeps
            // writing `last…` every tick until the transport stops.
            // Set by mouseDown when Alt is held on S, consumed by its onClick.
            bool  soloSafeClickPending = false;
            bool  latchGain = false, latchPan = false, latchPanRight = false;
            float lastGain  = 0.0f,  lastPan  = 0.0f, lastPanRight = 1.0f;
            juce::TextButton collapseButton { "-" };   // group/folder collapse

            // One mini level slider per send.
            struct SendRow
            {
                juce::ValueTree send;
                std::unique_ptr<juce::Slider> slider;
                // A dedicated on/off dot, so muting a send does not mean
                // dragging it to -inf and losing the level you had set.
                std::unique_ptr<juce::TextButton> onButton;
            };
            std::vector<SendRow> sendRows;
            // Level text and pan are painted OVER the send sliders rather than
            // given their own controls: even the wider Simple strip cannot fit
            // three permanent widgets per send without losing the send itself.
            void paintOverChildren (juce::Graphics&) override;
            void showSendMenu (juce::ValueTree send);

            JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChannelStrip)
        };

        void rebuildStrips();
        void applyColours();   // master strip cached colours, for live re-skin

        // Grouped layout: visual folder membership takes precedence over audio
        // bus routing. displayList is the laid-out order; collapsedBuses holds
        // both collapsible bus ids and folder ids.
        struct DisplayEntry { juce::String stripId, groupId; };   // owning visual group, or ""
        void buildDisplayOrder();
        ChannelStrip* stripById (const juce::String& id);
        void toggleBusCollapse (const juce::String& busId);
        bool isBusCollapsed (const juce::String& busId) const { return collapsedBuses.count (busId) > 0; }

        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree& child) override;
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree& child, int) override;
        void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;

        ProjectModel& model;
        const PlaybackEngine* engineProbe = nullptr;
        // The strips sit in a lane that scrolls sideways when they do not all
        // fit; before, strips past the window edge (often a new return) were
        // cut off with no way to reach them. Declared before `strips` so the
        // strips are destroyed (and detach) first.
        struct StripLane final : juce::Component
        {
            std::function<void (juce::Graphics&)> paintBehind;   // bus-group bands
            void paint (juce::Graphics& g) override { if (paintBehind) paintBehind (g); }
        };
        StripLane stripLane;
        juce::Viewport stripViewport;
        void paintGroupBands (juce::Graphics&);

        std::vector<std::unique_ptr<ChannelStrip>> strips;
        std::vector<DisplayEntry> displayList;
        std::set<juce::String>    collapsedBuses;

        // The column of mixer-wide buttons at the left of the strips.
        ShellTextButton addTrackButton { "+ Track" };
        // Sets the automation mode on every channel and the master at once.
        ShellTextButton automationModeButton { "Auto: all" };
        ShellTextButton metersButton { "Meters" };          // pre- or post-fader metering
        ShellTextButton sendsToggle { "Sends" };
        ShellTextButton inputOutputToggle { "I/O" };
        bool sendsShown = true, inputOutputShown = true;
        juce::Slider     masterFader;
        juce::Label      masterLabel;
        juce::TextButton masterAutoButton { "A" };
        juce::Label      stereoOutCaption { {}, "stereo out" };
        juce::Label      lrLabel { {}, "L      R" };
        juce::Label      masterLevelLabel;              // big output-level number
        juce::Label      lufsLabel;                      // true peak
        juce::Label      shortTermLufsLabel;             // momentary + short-term LUFS
        juce::Label      integratedLufsLabel;            // integrated LUFS + loudness range
        juce::TextButton masterFxButton { "FX" };
        juce::TextButton masterEqPower;
        NativeDeviceButton masterEqButton { ProjectModel::NativeModule::eq, "EQ" };
        juce::TextButton masterCompPower;
        NativeDeviceButton masterCompButton {
            ProjectModel::NativeModule::compressor, "COMP" };
        juce::TextButton masterLimiterPower;
        NativeDeviceButton masterLimiterButton {
            ProjectModel::NativeModule::limiter, "LIMIT" };
        juce::TextButton panLawButton;              // project pan law (mix-wide convention)
        void refreshMasterDeviceButtons();

        // Monitor section: listening checks that shape only what leaves the
        // device, never the meters or a bounce.
        // Correlation (phase) bar: -1..+1, painted under the L/R caption. Lives
        // next to MONO because they answer the same question - "will this mix
        // survive a mono playback system?"
        class PhaseBar : public juce::Component,
                         public juce::SettableTooltipClient
        {
        public:
            void setValue (float v)
            {
                disp = v * 0.25f + disp * 0.75f;   // calm the per-block jitter
                repaint();
            }
            void paint (juce::Graphics& g) override;
        private:
            float disp = 1.0f;
        };
        PhaseBar phaseBar;

        // Goniometer (vectorscope): L/R plotted against each other, rotated 45
        // degrees so mono material draws a vertical line and the width of the
        // blob IS the stereo width. The phase bar says "will this survive
        // mono"; this says what the image actually looks like.
        class Goniometer : public juce::Component,
                           public juce::SettableTooltipClient
        {
        public:
            void setPoints (const float* l, const float* r, int n)
            {
                count = juce::jmin (n, (int) pts.size());
                for (int i = 0; i < count; ++i)
                    pts[(size_t) i] = { l[i], r[i] };
                repaint();
            }
            void paint (juce::Graphics&) override;
        private:
            std::array<juce::Point<float>, 512> pts {};
            int count = 0;
        };
        Goniometer gonio;

        // Slow stereo average-level meter, calibrated so -18 dBFS = 0 VU.
        // Ballistics are generated by the engine; this component only paints
        // the latest atomic snapshot and exposes it to assistive technology.
        class VuMeter : public juce::Component,
                        public juce::SettableTooltipClient
        {
        public:
            void setLevels (float left, float right)
            {
                levelL = left;
                levelR = right;
                repaint();
            }
            void paint (juce::Graphics&) override;
            float currentVu() const noexcept
            {
                const auto level = juce::jmax (levelL, levelR);
                return juce::Decibels::gainToDecibels (level, -38.0f)
                       - PlaybackEngine::masterVuReferenceDbfs;
            }

            struct VuAccessibility : public juce::AccessibilityHandler
            {
                explicit VuAccessibility (VuMeter& v)
                    : juce::AccessibilityHandler (v, juce::AccessibilityRole::slider,
                                                  juce::AccessibilityActions{},
                                                  { std::make_unique<ValueInterface> (v) }),
                      meter (v) {}

                struct ValueInterface : public juce::AccessibilityValueInterface
                {
                    explicit ValueInterface (VuMeter& v) : meter (v) {}
                    bool isReadOnly() const override { return true; }
                    double getCurrentValue() const override { return meter.currentVu(); }
                    juce::String getCurrentValueAsString() const override
                    {
                        const auto value = getCurrentValue();
                        return value <= -19.9 ? juce::String ("below minus 20 VU")
                                             : juce::String (value, 1) + " VU";
                    }
                    void setValue (double) override {}
                    void setValueAsString (const juce::String&) override {}
                    AccessibleValueRange getRange() const override
                    {
                        return { AccessibleValueRange::MinAndMax { -20.0, 3.0 }, 0.1 };
                    }
                    VuMeter& meter;
                };

                VuMeter& meter;
            };

            std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
            {
                return std::make_unique<VuAccessibility> (*this);
            }

        private:
            float levelL = 0.0f, levelR = 0.0f;
        };
        VuMeter vuMeter;

        juce::TextButton monoButton { "MONO" };
        juce::TextButton dimButton  { "DIM" };
        juce::TextButton soloLButton { "L" };
        juce::TextButton soloRButton { "R" };
        juce::TextButton monitorOutputButton { "SPK" };
        juce::TextButton referenceButton { "REF" };

        void showPanLawMenu();
        void refreshPanLawButton();
        void showMasterAutoModeMenu();
        void refreshMasterAutomation();
        void maybeWriteMasterAutomation (float value);
        void tickMasterAutomation (bool playing, double playheadSeconds);
        bool masterLaneValue (const juce::String& paramRef, double timeSeconds,
                              float& value) const;
        Meter            masterMeter;
        juce::Rectangle<int> masterBounds;              // master-strip card (painted)
        float            masterPeakHold = 0.0f;         // slow-decay peak for the readout
        float            masterLastGain = -12.0f;
        bool             masterLatchGain = false;
        juce::String     selectedTrackId;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerView)
    };
}
