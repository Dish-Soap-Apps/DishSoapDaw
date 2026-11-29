#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "PianoRollEditor.h"
#include "ScoreEditor.h"
#include "DrumGridEditor.h"
#include "SegmentedControl.h"
#include "EditorToolbarLayout.h"
#include "SelectionActionBar.h"

namespace dishsoap
{
    // Hosts the MIDI editors for one clip: a header (mode toggle, grid, scale,
    // quantize, close), piano roll / score / drum grid, and an on-screen keyboard.
    //
    // The Piano/Score/Drum toggle writes the track's editorMode flag — pure
    // view state. Every editor edits the same Source, so flipping is lossless by
    // construction (and unit-tested).
    class EditorPanel : public juce::Component,
                        private juce::ValueTree::Listener,
                        private juce::ScrollBar::Listener,
                        private juce::Timer
    {
    public:
        EditorPanel (ProjectModel&, juce::MidiKeyboardState&);
        ~EditorPanel() override;

        // Right-click on the Quantize button opens its feel settings (a Button's
        // onClick carries no modifiers, so the panel listens for the press).
        void mouseDown (const juce::MouseEvent&) override;
        void showGridSwingMenu();
        // One toolbar row: a full-size control with breathing room above and below.
        static constexpr int rowHeight = theme::metrics::toolbar;
        static constexpr int controlHeight = theme::metrics::control;

        void setClip (juce::ValueTree clip);
        void setClips (juce::ValueTree activeClip,
                       const juce::Array<juce::ValueTree>& selectedClips);
        juce::ValueTree getClip() const         { return pianoRoll.getClip(); }
        void setPlayheadSeconds (double s)      { pianoRoll.setPlayheadSeconds (s); score.setPlayheadSeconds (s); drumGrid.setPlayheadSeconds (s); }
        void setLoopRegion (bool on, double startSeconds, double endSeconds)
                                                { pianoRoll.setLoopRegion (on, startSeconds, endSeconds); score.setLoopRegion (on, startSeconds, endSeconds); }

        // Keyboard ops the host routes here while the piano roll is open.
        bool pianoVisible() const               { return pianoRoll.isVisible() || score.isVisible(); }
        void selectAllNotes()                   { if (score.isVisible()) score.selectAll(); else if (pianoRoll.isVisible()) pianoRoll.selectAll(); }
        void zoomNotesIn()                      { if (score.isVisible()) score.zoomIn(); else if (pianoRoll.isVisible()) pianoRoll.zoomVertIn(); }
        void zoomNotesOut()                     { if (score.isVisible()) score.zoomOut(); else if (pianoRoll.isVisible()) pianoRoll.zoomVertOut(); }
        void zoomNotesReset()                   { if (score.isVisible()) score.zoomReset(); else if (pianoRoll.isVisible()) pianoRoll.zoomVertReset(); }
        void splitNotesAtPlayhead()             { if (score.isVisible()) score.splitAtPlayhead(); else if (pianoRoll.isVisible()) pianoRoll.splitAtPlayhead(); }
        void pasteNotesInPlace()                { if (score.isVisible()) score.pasteClipboardInPlace(); else if (pianoRoll.isVisible()) pianoRoll.pasteClipboardInPlace(); }
        bool stepRecordActive() const           { return pianoRoll.isVisible() && pianoRoll.isStepRecording(); }
        void cancelStepRecordChord()             { pianoRoll.cancelStepRecordChord(); }
        void stepCursorMove (int steps)         { pianoRoll.stepCursorMove (steps); }
        void stepRecordEvent (const juce::MidiMessage& m) { pianoRoll.stepRecordEvent (m); }
        void deleteSelectedNotes()              { if (score.isVisible()) score.deleteSelection(); else if (pianoRoll.isVisible()) pianoRoll.deleteSelection(); }
        void duplicateSelectedNotes()           { if (score.isVisible()) score.duplicateSelection(); else if (pianoRoll.isVisible()) pianoRoll.duplicateSelection(); }
        void nudgeSelectedNotes (int dt, int dp){ if (score.isVisible()) score.nudgeSelection (dt, dp); else if (pianoRoll.isVisible()) pianoRoll.nudgeSelection (dt, dp); }
        void selectAdjacentNote (int dir)       { if (score.isVisible()) score.selectAdjacentNote (dir); else if (pianoRoll.isVisible()) pianoRoll.selectAdjacentNote (dir); }
        void transposeNotes (int semis)         { if (score.isVisible()) score.transposeSelection (semis); else if (pianoRoll.isVisible()) pianoRoll.transposeSelection (semis); }
        void copyNotes()                        { if (score.isVisible()) score.copySelection(); else if (pianoRoll.isVisible()) pianoRoll.copySelection(); }
        void cutNotes()                         { if (score.isVisible()) score.cutSelection(); else if (pianoRoll.isVisible()) pianoRoll.cutSelection(); }
        void pasteNotes()                       { if (score.isVisible()) score.pasteClipboard(); else if (pianoRoll.isVisible()) pianoRoll.pasteClipboard(); }

        std::function<void()> onClose;
        std::function<void()> onBeforeStepRecordToggle;
        std::function<void (int, float)> onPreviewNote;   // forwarded to editors

        void resized() override;
        void paint (juce::Graphics&) override;

    private:
        // A toolbar button that vector-draws its icon (pencil / marquee / eraser)
        // and fills violet when toggled on — no glyph-font dependency.
        struct ToolButton : public juce::Button
        {
            enum class Icon { pencil, marquee, eraser };
            explicit ToolButton (Icon i) : juce::Button ({}), icon (i) {}
            void paintButton (juce::Graphics&, bool highlighted, bool down) override;
            Icon icon;
        };

        void updateMode();
        void refreshPatternControls();
        void showPatternChainEditor();
        juce::ValueTree editedTrack() const;

        // Keep the piano-roll scrollbars' ranges/thumbs matched to its view, and
        // drive the view when the user drags a scrollbar.
        void syncScrollbars();
        void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;

        void valueTreePropertyChanged (juce::ValueTree& node, const juce::Identifier& prop) override
        {
            if (prop == ids::editorMode && node == editedTrack())
                updateMode();
            if (prop == ids::patternChain || prop == ids::patternEdit)
                refreshPatternControls();
            if (prop == ids::name)
                repaint();
        }
        void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child) override
        {
            if (parent.hasType (ids::DrumPatterns)
                || child.hasType (ids::DrumPatterns)
                || child.hasType (ids::DrumPattern))
                refreshPatternControls();
        }
        void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int) override
        {
            const bool documentContainerRemoved = parent == model.state
                && (child.hasType (ids::Tracks) || child.hasType (ids::ClipSources)
                    || child.hasType (ids::ClipLauncher));
            if (clip.isValid()
                && (clip == child || clip.isAChildOf (child) || documentContainerRemoved))
            {
                setClips ({}, {});
                return;
            }
            if (parent.hasType (ids::DrumPatterns)
                || child.hasType (ids::DrumPatterns)
                || child.hasType (ids::DrumPattern))
                refreshPatternControls();
        }

        ProjectModel& model;
        juce::ValueTree clip;

        SegmentedControl modeToggle { juce::StringArray { "Piano", "Score", "Drum" } };
        ToolButton drawTool   { ToolButton::Icon::pencil };
        ToolButton selectTool { ToolButton::Icon::marquee };
        ToolButton eraseTool  { ToolButton::Icon::eraser };
        juce::ComboBox   gridBox;
        // Drum-mode only: the pattern's bar length. A beat is written once and
        // repeated, so this is the control a drum part is actually built with.
        juce::ComboBox   patternBox;
        juce::ComboBox   variationBox;
        juce::TextButton addVariationButton { "+" };
        juce::TextButton removeVariationButton { "-" };
        juce::TextButton chainButton { "Chain A" };
        juce::ComboBox   scaleRootBox;
        juce::ComboBox   scaleModeBox;
        juce::TextButton quantizeButton { "Quantize" };
        juce::TextButton snapButton { "Snap" };
        juce::TextButton viewButton { "View" };
        juce::TextButton stepButton { "Step" };
        juce::TextButton chordButton    { "Chord" };
        juce::TextButton melodyButton   { "Melody" };
        juce::TextButton arpButton      { "Arp" };
        juce::TextButton octDownButton  { "Oct-" };
        juce::TextButton octUpButton    { "Oct+" };
        // Zoom the editor in view: time in the piano roll and drum grid, the
        // page in the score. The wheel shortcuts still work.
        // Labelled in words: the drum grid's toolbar already has a bare "+" and
        // "-" for adding and removing a variation.
        juce::TextButton zoomOutButton  { juce::String::fromUTF8 ("Zoom \xE2\x88\x92") };
        juce::TextButton zoomInButton   { "Zoom +" };
        void zoomEditor (bool in);
        juce::TextButton closeButton    { "Close" };
        // Holds whatever the header could not fit on its (at most two) rows,
        // and the settings that used to need a right-click on a button.
        juce::TextButton overflowButton { juce::String::fromUTF8 ("More \xE2\x80\xA6") };

        // The bar that appears while notes are selected: Duplicate, Delete,
        // More (the note menu) and a cross to deselect.
        SelectionActionBar noteBar;
        void refreshNoteBar();
        void positionNoteBar();
        void timerCallback() override   { refreshNoteBar(); }
        int noteBarCount = -1;
        bool noteBarHasMenu = false;

        // Header rows the last layout needed; paint() follows it so the bar and
        // its divider never sit under the controls.
        int headerHeight = rowHeight;
        int nameWidth = 220;   // space the painted clip name may use
        juce::String trackNameText() const;
        juce::String clipNameText() const;
        int nameWidthNeeded() const;   // header room that shows both names whole
        std::vector<int> overflowIds;
        void showOverflowMenu();
        juce::Component* controlForId (int id);

        PianoRollEditor pianoRoll;
        ScoreEditor     score;
        DrumGridEditor  drumGrid;
        juce::MidiKeyboardComponent keyboard;
        juce::ScrollBar vScroll { true };    // pitch (piano roll only)
        juce::ScrollBar hScroll { false };   // time  (piano roll only)

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EditorPanel)
    };
}
