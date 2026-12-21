#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../model/ProjectModel.h"
#include "../model/MusicMath.h"
#include "../model/MidiMultiClip.h"
#include "../model/MidiTakeBuilder.h"
#include "../model/MidiLogicalTransform.h"
#include "../model/ChordTrack.h"

namespace dishsoap
{
    // The piano roll edits the active MIDI Source and, when multi-clip editing
    // is enabled, the unique Sources owned by the other selected MIDI clips.
    // Every note stays in its original Source while editor coordinates align
    // the clips in song time; linked clones naturally remain one note set.
    //
    // Interactions (all undoable, one transaction per gesture):
    //   • click empty grid     = draw a note (grid-snapped; scale-snapped when
    //                            a scale is chosen); keep dragging to set length
    //   • drag a note          = move (the whole selection moves along)
    //   • drag a note's right edge = resize; left edge = trim the start
    //                            (the note's end stays put)
    //   • double-click a note  = delete;  right-click = its menu
    //   • shift+vertical drag  = velocity (note brightness shows it)
    //   • drag on empty space with ⌘ = lasso multi-select; shift-click adds
    //   • wheel scrolls pitch; shift-wheel scrolls time; ⌘-wheel zooms time
    //
    // Out-of-scale rows are shaded when a scale is set. The header (owned by
    // EditorPanel) drives grid/scale/quantize via the public methods below.
    class PianoRollEditor : public juce::Component,
                            private juce::ValueTree::Listener
    {
    public:
        PianoRollEditor (ProjectModel&);
        ~PianoRollEditor() override;

        // Which clip's content to edit. (The Source is what gets edited;
        // clones of this clip follow automatically.)
        void setClip (juce::ValueTree clip);
        void setClips (juce::ValueTree activeClip,
                       const juce::Array<juce::ValueTree>& selectedClips);
        juce::ValueTree getClip() const             { return clip; }
        void setMultiClipEditing (bool on);
        bool isMultiClipEditing() const              { return multiClipOn && editClips.size() > 1; }
        int multiClipCount() const                   { return editClips.size(); }

        void setGridDivision (int division)         { gridDivisor = (double) division; repaint(); }
        // Fractional divisors carry triplet (x1.5) and dotted (/1.5) grids.
        void setGridDivisor (double divisor)        { gridDivisor = divisor; repaint(); }
        // Snap off = free placement, without losing the grid you can SEE.
        void setSnapEnabled (bool on)               { snapOn = on; }
        bool isSnapEnabled() const                  { return snapOn; }

        // Grid swing: the grid you DRAW onto is shuffled, so notes land swung
        // as you place them instead of needing a quantize pass afterwards.
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            setTitle ("Piano roll");
            setDescription ("MIDI notes for the open clip and any selected editable clips. "
                            "Pitch runs bottom to top, time left to right. Project chord regions "
                            "appear in the top ruler and can generate or conform notes.");
            return std::make_unique<juce::AccessibilityHandler> (
                *this, juce::AccessibilityRole::group);
        }

        void setGridSwing (double s)                { gridSwing = juce::jlimit (0.0, 1.0, s); repaint(); }
        double getGridSwing() const                 { return gridSwing; }
        void setScale (int root, int mode)          { scaleRoot = root; scaleMode = mode; repaint(); }
        // Keyboard navigation (Alt+arrows). Walks the notes in time order,
        // scrolls each one into view, PLAYS it, and announces its name - so a
        // MIDI part can be read without a mouse and without seeing the grid.
        void selectAdjacentNote (int dir);

        void quantizeSelection();                   // selection, or all notes if none
        void quantizeSelection (const music::QuantizeOptions&);

        // Right-click the Quantize button: strength / swing / humanize. The
        // settings stick, so the button keeps applying the feel you chose.
        void showQuantizeMenu (juce::Component* target);
        void showLogicalTransformEditor();

        // Length + pitch conform (same menu). Act on the selection, or all
        // notes when nothing is selected - the same rule as quantize.
        void quantizeLengths();                    // round note ENDS to the grid
        void setSelectionLength (double gridMultiple);
        void conformToScale();                     // pull pitches into the chosen scale

        // Split the notes under the playhead (the selection when there is one,
        // else every straddling note). Cmd+E routes here while editing, the
        // same key that splits clips on the timeline.
        void splitAtPlayhead();
        music::QuantizeOptions quantizeOpts;
        // A learned groove, used as the quantize target when valid. Extracted
        // from a selection that already feels right; cleared back to the plain
        // grid from the same menu.
        music::GrooveTemplate groove;
        juce::String grooveName;
        juce::String grooveId;             // empty for a temporary MIDI-learned feel
        void extractGrooveFromSelection();

        // Keyboard-driven edits (routed here by the host when the editor is open).
        void selectAll();
        void deleteSelection();
        void duplicateSelection();
        void nudgeSelection (int timeSteps, int semitones);   // ±grid steps / ±semitones
        void transposeSelection (int semitones);              // shift pitch only (e.g. ±12 = octave)
        void copySelection();                                 // → in-memory note clipboard
        void cutSelection();                                  // copy + delete
        void pasteClipboard();                                // at the playhead (or view start)
        void pasteClipboardInPlace();                         // back where it was copied from

        // Generators (header toolbar). All insert scale-aware notes at the paste
        // anchor as a single undo step; the arpeggiator replaces the selection.
        void generateChord (int qualityIndex);    // 0=Maj 1=Min 2=Maj7 3=Min7 4=Sus2 5=Sus4 6=Dim 7=Aug
        void generateChordFromTrack();
        void writeSelectionToChordTrack();
        void conformToChordTrack();
        bool hasNoteSelection() const            { return ! selection.isEmpty(); }
        int  selectedNoteCount() const           { return selection.size(); }
        void clearSelection()                    { selection.clear(); repaint(); }
        // The note menu for the current selection: what a right-click on one
        // of the selected notes opens.
        void showSelectionMenu()                 { if (! selection.isEmpty()) showNoteMenu (selection.getFirst()); }

        // Velocity for the selection, as MIDI values 1-127 (the scale the
        // menus, the read-out and Note properties all use).
        // Sets every selected note to one value, as one undo step.
        void setSelectionVelocity (int midiVelocity);
        // The value every selected note shares, or -1 when they differ or
        // nothing is selected.
        int  selectionVelocity() const;
        // Preset values and "Type a value..." for the selection, opened from
        // `target` (the note bar's Velocity button) or from the editor.
        void showVelocityMenu (juce::Component* target = nullptr);
        // Asks for an exact velocity and sets the selection to it.
        void askForVelocity();
        // A typed velocity: a whole number, limited to 1-127; -1 if the text
        // is not a number.
        static int parseVelocity (const juce::String& text);
        // What the read-out beside the pointer says while a velocity is being
        // dragged ("Velocity 87"); empty at any other time.
        juce::String velocityDragText() const;
        // Zoom time about the middle of the view; the wheel zooms about the pointer.
        void zoomTime (float factor);
        static float topRulerHeight()            { return topRulerH; }
        // Where a time and a pitch are on screen, and the current zoom: for
        // anything placed over the roll, and for tests, which must not assume
        // a zoom or a row height.
        float xForSeconds (double editorSeconds) const   { return xForTime (editorSeconds); }
        float rowCentreY (int pitch) const               { return yForNote (pitch) + noteHeight * 0.5f; }
        float pixelsPerSecond() const                    { return pxPerSecond; }
        bool hasChordTrack() const               { return model.chords().getNumChildren() > 0; }
        void generateMelody (int styleIndex);      // 0=Asc 1=Desc 2=Random 3=Arch
        void generateArp (int styleIndex);         // 0=Up 1=Down 2=Up-Down 3=Random

        // Generator options, shared by chord/melody/arp. Right-click any
        // generator button to change them; they stick for the session.
        struct GeneratorOptions
        {
            int    count    = 0;      // notes to generate; 0 = the generator's default
            int    octaves  = 2;      // pitch range in octaves (1..3)
            double gate     = 0.9;    // fraction of a grid step each note sounds
            double humanize = 0.0;    // seconds of deterministic start jitter
            unsigned int seed = 1;    // reroll via "New random pattern"
        };
        GeneratorOptions genOpts;
        void showGeneratorMenu (juce::Component* target);

        // Editing tool (toolbar in the header). Pencil draws; marquee lasso-selects
        // on empty drag; eraser deletes notes it touches. Right-click always deletes.
        enum class Tool { pencil, marquee, eraser };
        void setTool (Tool t)                       { tool = t; }
        Tool getTool() const                        { return tool; }

        // Song-time playhead (drawn mapped into this clip's source window).
        void setPlayheadSeconds (double songSeconds)
        {
            playheadSong = songSeconds;
            if (followPlayhead) scrollToPlayhead();
            repaint();
        }

        // The song's loop region, drawn mapped into this clip's source time so
        // you can see which part of the clip the transport will repeat.
        void setLoopRegion (bool on, double startSeconds, double endSeconds)
        {
            loopOn = on; loopStartSong = startSeconds; loopEndSong = endSeconds;
            repaint();
        }

        // Fold: show only the pitch rows this clip actually uses. A sparse part
        // (a bass line, a drum-ish figure) stops being a hunt across 128 rows.
        void setFold (bool on)
        {
            foldOn = on;
            foldDirty = true;
            repaint();
            if (onViewChanged) onViewChanged();
        }
        bool isFolded() const                       { return foldOn; }

        // Ghost notes: other clips' notes shown faintly for context.
        void setGhosts (bool on)                    { ghostsOn = on; repaint(); }
        bool ghostsShown() const                    { return ghostsOn; }

        // Colour notes by pitch class, so every C shares a colour and the
        // harmony reads at a glance. Selection stays the accent colour either
        // way - what is selected must always win over what colour a pitch is.
        void setColourByPitch (bool on)             { colourByPitch = on; if (on) colourByChannel = false; repaint(); }
        bool isColourByPitch() const                { return colourByPitch; }

        // Colour by MIDI channel: the fastest way to see which notes drive
        // which sound in a multi-timbral part. Mutually exclusive with
        // colour-by-pitch - a note has one colour, so one of them has to win.
        void setColourByChannel (bool on)           { colourByChannel = on; if (on) colourByPitch = false; repaint(); }
        bool isColourByChannel() const              { return colourByChannel; }

        // Follow-playhead: page the view along while the transport runs. Off
        // while you are dragging something, or the ground would move under the
        // edit you are making.
        void setFollowPlayhead (bool on)            { followPlayhead = on; }
        bool isFollowingPlayhead() const            { return followPlayhead; }

        // Step record: with the transport stopped, played notes are written at
        // the step cursor, which advances one grid step when every key is
        // released - so a held chord lands on ONE step, then the cursor moves.
        // Arrow keys move the cursor while the mode is on (a rest = step right).
        void setStepRecord (bool on)
        {
            if (stepRecordOn != on)
                stepChord.clear();
            stepRecordOn = on;
            if (on)
                stepCursor = music::quantizeTime (pasteAnchorSourceTime(), gridStep());
            repaint();
        }
        bool isStepRecording() const                { return stepRecordOn; }
        void cancelStepRecordChord()                 { stepChord.clear(); }
        void stepCursorMove (int steps)
        {
            stepCursor = juce::jmax (0.0, stepCursor + steps * gridStep());
            repaint();
        }
        void stepRecordEvent (const juce::MidiMessage& m);

        // Vertical zoom = pitch row height. Separate from the horizontal zoom
        // on the wheel, because a tall part and a long part are different
        // problems.
        void zoomVertIn()    { setNoteHeight (noteHeight * 1.25f); }
        void zoomVertOut()   { setNoteHeight (noteHeight / 1.25f); }
        void zoomVertReset() { setNoteHeight (defaultNoteHeight); }

        // View navigation — the host's scrollbars read/drive these. onViewChanged
        // fires whenever the wheel/zoom/scroll moves the view, so the scrollbar
        // thumbs stay in sync.
        std::function<void()> onViewChanged;
        // Recalling a persisted groove also recalls the grid it was learned
        // against; the host mirrors that request into its visible grid picker.
        std::function<void (double divisor)> onGridDivisorRequested;
        int    getTopNote() const   { return topNote; }
        void   setTopNote (int n);
        double getViewStart() const { return viewStart; }
        void   setViewStart (double s);
        int    visibleNoteRows() const;   // pitch rows that fit in the grid
        double visibleSeconds() const;    // time span across the grid
        double contentStartSeconds() const;
        double contentEndSeconds() const; // furthest note / clip end, for the h-range
        static int   keyColumnWidth()     { return keysWidth; }
        // The velocity lane's height right now: nothing while the editor is too
        // short to show its lanes.
        float velocityLaneHeight() const  { return velLane(); }
        float velocityLaneTop() const     { return gridHeight(); }

        // Preview a note when drawing/clicking (wired to the engine's synth).
        std::function<void (int note, float velocity)> onPreviewNote;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        juce::ValueTree source() const;
        juce::ValueTree notes() const;
        juce::ValueTree sourceForNote (const juce::ValueTree&) const;
        juce::ValueTree ownerClipForNote (const juce::ValueTree&) const;
        std::vector<juce::ValueTree> editableNotes() const;
        double editorTimeForSourceTime (const juce::ValueTree& ownerClip,
                                        double sourceSeconds) const;
        double sourceTimeForEditorTime (const juce::ValueTree& ownerClip,
                                        double editorSeconds) const;
        double editorStartForNote (const juce::ValueTree&) const;
        double editorEndForNote (const juce::ValueTree&) const;
        bool noteBelongsToActiveClip (const juce::ValueTree&) const;

        // The clip's end boundary (source-seconds -> x), where the length handle
        // in the top ruler sits; true when a screen point is grabbing it.
        float clipEndX() const;
        bool  overLengthHandle (juce::Point<float>) const;

        // Source-time where a paste / generator insert is anchored: the playhead
        // if it falls inside this clip, else the visible left edge.
        double pasteAnchorSourceTime() const;
        double pasteAnchorSongTime() const;

        // Generators use immediate editor-second coordinates. The persistent
        // clipboard below uses musical quarters, so tempo edits cannot retime it.
        struct ClipNote
        {
            ClipNote (int pitch, double offset, double noteLength, float noteVelocity,
                      juce::ValueTree noteTemplate = {})
                : note (pitch), startOffset (offset), length (noteLength),
                  velocity (noteVelocity), templateNote (std::move (noteTemplate)) {}
            int note;
            double startOffset;
            double length;
            float velocity;
            juce::ValueTree templateNote {}; // deep note copy keeps MPE/channel/ratchet fields
        };
        struct ClipboardNote
        {
            juce::ValueTree templateNote, ownerSource;
            double offsetQuarter = 0.0, originalQuarter = 0.0;
        };
        std::vector<ClipboardNote> clipboard;
        juce::ValueTree clipboardClip; // identity, not an ID reusable by another document
        juce::ValueTree clipboardActiveSource;
        double clipboardOriginQuarter = 0.0;
        void pasteAt (double anchorSourceSeconds);

        // Insert a generated block at the paste anchor as one undo step.
        void insertGenerated (const std::vector<ClipNote>&, const juce::String& undoName);

        // The grid you see. Never zero, so painting and note lengths always
        // have a unit to work from.
        double gridStep() const
        {
            return music::gridStepSeconds (model.getBpm(), gridDivisor);
        }

        // The grid that PULLS. Zero when snap is off, which every snap site
        // already treats as "leave the time alone".
        double snapStep() const { return snapOn ? gridStep() : 0.0; }

        // Snap a time to the grid, or pass it through when snap is off.
        double snapped (double t, bool floorNotRound = false) const
        {
            const double st = snapStep();
            if (st <= 0.0) return t;
            // Earlier layers can have negative editor coordinates. The shared
            // swing helper clamps negative output for ordinary source editing;
            // translate by whole swing pairs so multi-clip snapping keeps phase.
            const double origin = t < 0.0 && gridSwing > 0.0
                ? std::floor (t / (2.0 * st)) * (2.0 * st) : 0.0;
            return origin + music::snapToSwungGrid (t - origin, st, gridSwing, floorNotRound);
        }

        float  gridHeight() const;                  // grid area above the velocity lane
        float  xForTime (double sourceSeconds) const;
        double timeForX (float x) const;
        float  yForNote (int note) const;
        int    noteForY (float y) const;
        juce::Rectangle<float> noteBounds (const juce::ValueTree& note) const;
        juce::ValueTree noteAt (juce::Point<float>) const;
        juce::ValueTree noteAtX (float x) const;    // topmost note spanning x (velocity lane)
        bool isOnRightEdge (const juce::ValueTree& note, juce::Point<float>) const;
        bool isOnLeftEdge  (const juce::ValueTree& note, juce::Point<float>) const;

        // Right-click a note: delete / duplicate / length / velocity /
        // properties. Acts on the whole selection when the clicked note is in
        // one, like the timeline's clip menu.
        void showNoteMenu (juce::ValueTree note);
        void showNoteProperties (juce::ValueTree note);
        void showNoteExpressionEditor (juce::ValueTree note);
        void shapeSelection (int action);   // legato / velocity ramp / even / randomise
        midi_transform::NoteFacts logicalFactsForNote (const juce::ValueTree&) const;
        void applyLogicalTransform (midi_transform::Filter,
                                    midi_transform::Action, double amount,
                                    bool selectionScope);
        unsigned int shapeSeed = 1;         // bumped per randomise, so each press differs
        void setVelocityFromLane (const juce::ValueTree& note, float laneY);
        float laneVelocityAt (float laneY) const;   // the value a lane drag sets at this height

        // ── CC / controller lanes (the stack below the velocity lane) ─────────
        // The lanes under the notes need room of their own. In a short editor
        // (the dock at its default height) they step aside for the notes and
        // return when the editor is made taller.
        static constexpr float lanesFromHeight = 300.0f;
        bool  lanesShown() const    { return (float) getHeight() >= lanesFromHeight; }
        float velLane() const       { return lanesShown() ? velLaneH : 0.0f; }
        float ccStackHeight() const { return lanesShown() ? (float) ccLanes.size() * ccLaneH : 0.0f; }
        float ccLaneTop (int i) const { return (float) getHeight() - ccStackHeight() + (float) i * ccLaneH; }
        int   ccLaneAtY (float y) const;                       // lane index at y, or -1
        juce::ValueTree ccModelLane (int i) const;             // model lane (may be invalid if empty)
        juce::ValueTree ccPointAt (int laneIndex, juce::Point<float>) const;
        float ccValueFromY (float laneTop, float y) const
        { return juce::jlimit (0.0f, 1.0f, 1.0f - (y - (laneTop + 4.0f)) / (ccLaneH - 8.0f)); }
        float ccYForValue (float laneTop, float v) const
        { return laneTop + 4.0f + (1.0f - v) * (ccLaneH - 8.0f); }
        void  showCcPicker (int laneIndex);                    // change/remove controller
        void  showCcPointMenu (int laneIndex, juce::ValueTree point);
        void  addCcLane();                                     // "+" -> a fresh default lane
        static juce::String ccLaneLabel (const juce::String& paramRef);
        juce::Rectangle<float> addLaneButton() const;          // "+CC" in the velocity header

        void reconcileEditableClips (bool sourceChanged = false);
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier& property) override
        {
            if (property == ids::contentRef) reconcileEditableClips (true);
            foldDirty = true;
            repaint();
        }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override             { foldDirty = true; repaint(); }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
        void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override              {}
        void valueTreeParentChanged (juce::ValueTree&) override                            {}

        ProjectModel& model;
        juce::ValueTree clip;
        juce::Array<juce::ValueTree> editClips;   // active first, unique MIDI Sources
        bool multiClipOn = false;

        // View transform.
        double viewStart   = 0.0;      // leftmost visible source-second
        // Wide enough that a sixteenth at 120 bpm is comfortably pressable.
        float  pxPerSecond = 240.0f;
        int    topNote     = 84;       // note shown at the top edge (C6)

        // Editing state.
        double gridDivisor = 4.0;      // 16ths (x1.5 triplet, /1.5 dotted)
        bool   snapOn = true;
        double gridSwing = 0.0;   // 0 = straight; the grid's own shuffle
        int scaleRoot = 0, scaleMode = 0;

        Tool tool = Tool::pencil;
        bool ccPressOnExistingPoint = false;   // such a press, if it does not move, opens the point's menu
        double playheadSong = -1.0;    // song-time playhead, or <0 when not playing
        bool   followPlayhead = true;

        // Fold state. foldPitches is the used pitches sorted DESCENDING (top row
        // first, matching the unfolded orientation). Rebuilt lazily via
        // foldDirty, and NEVER mid-drag - rows shifting under a vertical drag
        // would move the ground under the edit.
        bool foldOn = false;
        bool ghostsOn = false;
        bool colourByPitch = false;
        bool colourByChannel = false;

        bool   stepRecordOn = false;
        double stepCursor = 0.0;            // source-time write position
        midi_take::StepChordState stepChord; // channel+key ownership for chord grouping
        bool foldDirty = true;
        std::vector<int> foldPitches;
        bool folded() const { return foldOn && ! foldPitches.empty(); }
        void rebuildFoldPitches();
        // Rows scrolled off the top: reuses topNote as the scroll position, so
        // the wheel and scrollbar keep working in fold mode. Clamp against the
        // number of folded pitches so high-register clips (> C6) never scroll
        // completely above the viewport into blank space.
        int foldOffset() const
        {
            int n = 0;
            for (int p : foldPitches) { if (p > topNote) ++n; else break; }
            return juce::jmin (n, juce::jmax (0, (int) foldPitches.size() - visibleNoteRows()));
        }

        bool   loopOn = false;
        double loopStartSong = 0.0, loopEndSong = 0.0;

        void setNoteHeight (float h)
        {
            const float clamped = juce::jlimit (8.0f, 48.0f, h);
            if (std::abs (clamped - noteHeight) < 0.01f) return;
            noteHeight = clamped;
            repaint();
            if (onViewChanged) onViewChanged();
        }

        // Keep the playhead inside the visible span. Pages by most of a screen
        // rather than centring, so the view is not in constant motion.
        void scrollToPlayhead()
        {
            if (dragMode != Drag::none) return;   // never move under an edit
            if (playheadSong < 0.0) return;       // stopped: nothing to follow

            // Maps the song playhead into this clip's source time, and returns
            // viewStart when the playhead is outside the clip - so a clip that
            // is not currently playing simply never scrolls.
            const double t = pasteAnchorSourceTime();
            const double span = visibleSeconds();
            if (span <= 0.0) return;
            if (t < viewStart || t > viewStart + span * 0.92)
                setViewStart (juce::jmax (contentStartSeconds(), t - span * 0.15));
        }
        bool hoverLenHandle = false;   // cursor is over the top length handle

        juce::Array<juce::ValueTree> selection;
        enum class Drag { none, draw, move, resize, resizeLeft, velocity, lasso, erase, velLane, length, ccLane };
        Drag dragMode = Drag::none;
        juce::ValueTree dragNote;
        int             dragCcLane = -1;      // CC lane index being edited
        juce::ValueTree dragCcPoint;          // the point being moved
        juce::Point<float> dragAnchor;
        juce::Point<float> lastLanePos;       // previous mouse point of a velocity-lane sweep
        bool velLaneSwept = false;            // true once a velocity-lane drag sweeps horizontally
        juce::Point<float> velocityTipPos;    // where the velocity read-out follows the pointer
        float lastLaneVelocity = -1.0f;       // the value the lane sweep set last
        double dragOrigStart = 0, dragOrigLen = 0;
        double dragOrigEditorStart = 0, dragOrigEditorEnd = 0;
        int    dragOrigNote = 60;
        juce::Rectangle<float> lassoRect;
        std::vector<std::pair<juce::ValueTree, std::pair<double,int>>> dragOrigPositions;
        std::vector<std::pair<juce::ValueTree, float>> dragOrigVelocities;

        std::vector<juce::String> ccLanes;         // visible controller lanes (paramRefs)

        static constexpr int   keysWidth = 56;
        // Tall enough to press a note and to take hold of its ends.
        static constexpr float defaultNoteHeight = 20.0f;
        float noteHeight = defaultNoteHeight;   // pitch row height (vertical zoom)
        // How much of each end of a note resizes it rather than moving it.
        static float rightEdgeZone (float noteWidth)   { return juce::jlimit (6.0f, 12.0f, noteWidth * 0.35f); }
        static float leftEdgeZone (float noteWidth)    { return noteWidth > 24.0f ? juce::jmin (10.0f, noteWidth * 0.25f) : 0.0f; }
        static constexpr float velLaneH = 60.0f;   // velocity editor strip at the bottom
        static constexpr float ccLaneH  = 52.0f;   // one CC/controller lane
        static constexpr float topRulerH = 28.0f;  // clip-length ruler at the very top

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRollEditor)
    };
}
