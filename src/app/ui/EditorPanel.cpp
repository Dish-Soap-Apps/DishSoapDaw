#include "EditorPanel.h"
#include "theme/Tokens.h"
#include "TextFit.h"
#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;

    // Vector-drawn tool icons (no glyph font): violet fill when active.
    void EditorPanel::ToolButton::paintButton (Graphics& g, bool highlighted, bool down)
    {
        const bool enabled = isEnabled();
        highlighted = highlighted && enabled;
        down = down && enabled;
        if (! enabled)
            g.beginTransparencyLayer (0.42f);

        auto b = getLocalBounds().toFloat().reduced (1.5f);
        if (down)
            b = b.translated (0.0f, 0.6f);
        const bool on = getToggleState();
        const auto fill = on ? (down ? c::accent.brighter (0.10f) : c::accent)
                             : (down ? c::surface3.brighter (0.06f)
                                     : (highlighted ? c::surface3 : c::surface2));

        g.setColour (fill);
        g.fillRoundedRectangle (b, 5.0f);
        if (on)
        {
            // Active tool: an inner top highlight + a brighter border give the
            // pressed-in accent a bit of dimension.
            g.setColour (juce::Colours::white.withAlpha (0.18f));
            g.fillRoundedRectangle (b.withHeight (b.getHeight() * 0.45f).reduced (1.5f, 1.0f), 3.5f);
            g.setColour (c::accent2);
            g.drawRoundedRectangle (b, 5.0f, 1.0f);
        }
        else
        {
            g.setColour (c::line);
            g.drawRoundedRectangle (b, 5.0f, 1.0f);
        }

        const Colour ink = on ? c::accentInk : c::dim;
        const Colour bg  = fill;
        auto box = b.withSizeKeepingCentre (16.0f, 16.0f);

        switch (icon)
        {
            case Icon::pencil:
            {
                // A pencil built upright (tip down) then rotated to point down-left.
                Path p;
                const float hw = 2.3f;
                p.addRectangle (-hw, -7.0f, hw * 2.0f, 2.2f);        // eraser cap
                p.addRectangle (-hw, -4.6f, hw * 2.0f, 8.6f);        // body
                p.addTriangle  (-hw, 4.0f, hw, 4.0f, 0.0f, 7.2f);    // nib
                p.applyTransform (AffineTransform::rotation (-0.785f)
                                  .translated (box.getCentreX(), box.getCentreY()));
                g.setColour (ink);
                g.fillPath (p);
                break;
            }
            case Icon::marquee:
            {
                Path r;
                r.addRoundedRectangle (box.reduced (1.0f), 2.5f);
                const float dashes[] = { 2.6f, 1.8f };
                Path dashed;
                PathStrokeType (1.3f).createDashedStroke (dashed, r, dashes, 2);
                g.setColour (ink);
                g.fillPath (dashed);
                break;
            }
            case Icon::eraser:
            {
                // A tilted rubber block with a cut line (two-tone via the bg colour).
                const float L = box.getX() + 0.5f, R = box.getRight() - 0.5f;
                const float T = box.getY() + 3.5f, B = box.getBottom() - 2.5f;
                const float sk = 4.0f;
                Path e;
                e.startNewSubPath (L + sk, T);
                e.lineTo (R, T);
                e.lineTo (R - sk, B);
                e.lineTo (L, B);
                e.closeSubPath();
                g.setColour (ink);
                g.fillPath (e);
                g.setColour (bg);
                const float my = (T + B) * 0.5f + 1.0f;
                g.drawLine (L + sk * 0.5f, my, R - sk * 0.5f, my, 1.1f);
                break;
            }
        }
        if (! enabled)
            g.endTransparencyLayer();

        if (enabled && hasKeyboardFocus (true))
        {
            g.setColour (c::focusRing);
            g.drawRoundedRectangle (b.reduced (1.0f), 4.0f, 2.0f);
        }
    }

    EditorPanel::EditorPanel (ProjectModel& m, MidiKeyboardState& keyState)
        : model (m),
          pianoRoll (m),
          score (m),
          drumGrid (m),
          keyboard (keyState, MidiKeyboardComponent::horizontalKeyboard)
    {
        model.state.addListener (this);

        addAndMakeVisible (modeToggle);
        modeToggle.onChange = [this] (int idx)
        {
            auto track = editedTrack();
            if (! track.isValid())
                return;
            model.undo.beginNewTransaction ("Toggle editor view");
            model.setEditorMode (track, idx == 2 ? "drum" : idx == 1 ? "score" : "piano");
            // updateMode() runs via the property listener.
        };

        // Tool palette: Draw (pencil) / Select (marquee) / Erase — a radio group
        // of icon buttons.
        using Tool = PianoRollEditor::Tool;
        struct ToolDef { ToolButton* btn; Tool tool; const char* tip; };
        const ToolDef tools[] = {
            { &drawTool,   Tool::pencil,  "Draw notes (pencil)" },
            { &selectTool, Tool::marquee, "Select (marquee)" },
            { &eraseTool,  Tool::eraser,  "Erase notes" } };
        for (auto& td : tools)
        {
            addAndMakeVisible (*td.btn);
            td.btn->setClickingTogglesState (true);
            td.btn->setRadioGroupId (77);
            td.btn->setTitle (td.tip);
            td.btn->setTooltip (td.tip);
            td.btn->onClick = [this, t = td.tool]
            {
                pianoRoll.setTool (t);
                score.setTool (t == Tool::pencil ? ScoreEditor::Tool::pencil
                              : t == Tool::marquee ? ScoreEditor::Tool::select
                                                   : ScoreEditor::Tool::eraser);
            };
        }
        drawTool.setToggleState (true, dontSendNotification);   // default tool = pencil

        // Pattern length: a beat is written once and repeated, so this is the
        // control a drum part is actually built with. "Clip" keeps the old
        // behaviour (the grid IS the clip) and stays the default.
        addAndMakeVisible (patternBox);
        patternBox.setTooltip ("Pattern length - the grid shows one pattern and the clip repeats it");
        patternBox.addItem ("Clip", 1);
        patternBox.addItem ("1 bar", 2);
        patternBox.addItem ("2 bars", 3);
        patternBox.addItem ("4 bars", 4);
        patternBox.addItem ("8 bars", 5);
        patternBox.setSelectedId (1, dontSendNotification);
        patternBox.onChange = [this]
        {
            const int id = patternBox.getSelectedId();
            const double bar = drumGrid.barLengthSeconds();
            static const int kBars[5] = { 0, 1, 2, 4, 8 };
            drumGrid.setPatternLengthSeconds (bar * kBars[juce::jlimit (0, 4, id - 1)]);
        };

        addAndMakeVisible (variationBox);
        variationBox.setTitle ("Drum variation being edited");
        variationBox.setTooltip ("Variation being edited; the clip chain chooses which variation plays each repeat");
        variationBox.onChange = [this]
        {
            if (variationBox.getSelectedId() > 0)
                drumGrid.setVariationIndex (variationBox.getSelectedId() - 1);
        };

        addAndMakeVisible (addVariationButton);
        addVariationButton.setTitle ("Duplicate drum variation");
        addVariationButton.setTooltip ("Duplicate this variation and append it to the chain");
        addVariationButton.onClick = [this]
        {
            drumGrid.duplicateVariation();
            refreshPatternControls();
        };

        addAndMakeVisible (removeVariationButton);
        removeVariationButton.setTitle ("Remove drum variation");
        removeVariationButton.setTooltip ("Remove this variation from every chain using the shared MIDI source");
        removeVariationButton.onClick = [this]
        {
            drumGrid.removeVariation();
            refreshPatternControls();
        };

        addAndMakeVisible (chainButton);
        chainButton.setTitle ("Edit drum pattern chain");
        chainButton.setTooltip ("Edit the repeat order, for example A A B C");
        chainButton.onClick = [this] { showPatternChainEditor(); };

        gridBox.setTooltip ("Snap grid for drawing and moving notes");
        scaleRootBox.setTooltip ("Scale root note");
        scaleModeBox.setTooltip ("Scale - out-of-scale rows shade and drawing snaps in key");
        quantizeButton.setTooltip ("Snap the selected notes (or all) to the grid.\n"
                                   "Right-click for project grooves, feel settings, chord conform, "
                                   "and the MIDI logical editor.");

        // Grid: straight, triplet (T) and dotted (.) flavours of each division.
        // The item id is the straight division; the flavour is carried
        // separately so the arithmetic stays in MusicMath.
        addAndMakeVisible (gridBox);
        struct GridItem { const char* label; int division; music::GridFlavour flavour; };
        static const GridItem kGridItems[] = {
            { "1/4",   1, music::GridFlavour::straight },
            { "1/4T",  1, music::GridFlavour::triplet  },
            { "1/4.",  1, music::GridFlavour::dotted   },
            { "1/8",   2, music::GridFlavour::straight },
            { "1/8T",  2, music::GridFlavour::triplet  },
            { "1/8.",  2, music::GridFlavour::dotted   },
            { "1/16",  4, music::GridFlavour::straight },
            { "1/16T", 4, music::GridFlavour::triplet  },
            { "1/16.", 4, music::GridFlavour::dotted   },
            { "1/32",  8, music::GridFlavour::straight },
            { "1/32T", 8, music::GridFlavour::triplet  } };
        for (int i = 0; i < (int) (sizeof (kGridItems) / sizeof (kGridItems[0])); ++i)
            gridBox.addItem (kGridItems[i].label, i + 1);
        gridBox.setSelectedId (7, dontSendNotification);   // 1/16 straight
        gridBox.onChange = [this]
        {
            const int i = jlimit (1, (int) (sizeof (kGridItems) / sizeof (kGridItems[0])),
                                  gridBox.getSelectedId()) - 1;
            const double divisor = music::gridDivisorFor ((double) kGridItems[i].division,
                                                          kGridItems[i].flavour);
            pianoRoll.setGridDivisor (divisor);
            score.setGridDivisor (divisor);
            drumGrid.setGridDivisor (divisor);
        };
        pianoRoll.onGridDivisorRequested = [this] (double divisor)
        {
            // Project grooves remember the straight grid they were learned
            // against. Mirror recall into the visible picker so the ruler and
            // the quantize target always tell the same rhythmic truth.
            const int straightIds[] = { 1, 4, 7, 10 };
            const double straightDivisors[] = { 1.0, 2.0, 4.0, 8.0 };
            for (int i = 0; i < 4; ++i)
                if (std::abs (divisor - straightDivisors[i]) < 1.0e-8)
                {
                    gridBox.setSelectedId (straightIds[i], sendNotificationSync);
                    return;
                }
        };

        // One View menu instead of a button per toggle: the header was already
        // over its width budget, and view options will keep accruing.
        addAndMakeVisible (viewButton);
        viewButton.setTooltip ("View options, selected-clip MIDI editing, MPE setup, and Fill mode");
        viewButton.onClick = [this]
        {
            if (score.isVisible())
            {
                score.showInterchangeMenu (&viewButton);
                return;
            }
            PopupMenu m;
            m.addItem (1, "Follow playhead",     true, pianoRoll.isFollowingPlayhead());
            m.addItem (2, "Fold to used notes",  true, pianoRoll.isFolded());
            m.addItem (3, "Ghost notes",         true, pianoRoll.ghostsShown());
            m.addItem (4, "Colour by pitch",     true, pianoRoll.isColourByPitch());
            m.addItem (5, "Colour by MIDI channel", true, pianoRoll.isColourByChannel());
            m.addItem (7, "Edit selected MIDI clips together",
                       pianoRoll.multiClipCount() > 1, pianoRoll.isMultiClipEditing());
            m.addSeparator();
            m.addItem (6, "Fill mode (perform conditional notes)", true, model.getFillMode());
            auto track = editedTrack();
            const auto zone = ProjectModel::getTrackMpeZone (track);
            PopupMenu mpe;
            mpe.addItem (100, "Enable MPE", track.isValid(), zone.enabled);
            mpe.addSeparator();
            mpe.addSectionHeader ("Zone");
            mpe.addItem (101, "Lower (master channel 1)", zone.enabled, ! zone.upper);
            mpe.addItem (102, "Upper (master channel 16)", zone.enabled, zone.upper);
            PopupMenu members;
            for (const int count : { 2, 4, 8, 15 })
                members.addItem (110 + count, juce::String (count) + " member channels",
                                 zone.enabled, zone.members == count);
            mpe.addSubMenu ("Members", members, zone.enabled);
            PopupMenu range;
            for (const int semis : { 12, 24, 48, 96 })
                range.addItem (130 + semis, juce::String (semis) + " semitones",
                               zone.enabled, zone.pitchRange == semis);
            mpe.addSubMenu ("Per-note bend range", range, zone.enabled);
            m.addSeparator();
            m.addSubMenu (zone.enabled ? "MPE: On" : "MPE: Off", mpe, track.isValid());
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&viewButton),
                [this, track] (int r)
                {
                    if      (r == 1) pianoRoll.setFollowPlayhead (! pianoRoll.isFollowingPlayhead());
                    else if (r == 2) pianoRoll.setFold (! pianoRoll.isFolded());
                    else if (r == 3) pianoRoll.setGhosts (! pianoRoll.ghostsShown());
                    else if (r == 4) pianoRoll.setColourByPitch (! pianoRoll.isColourByPitch());
                    else if (r == 5) pianoRoll.setColourByChannel (! pianoRoll.isColourByChannel());
                    else if (r == 7)
                    {
                        pianoRoll.setMultiClipEditing (! pianoRoll.isMultiClipEditing());
                        viewButton.setButtonText (pianoRoll.isMultiClipEditing()
                            ? "Multi " + String (pianoRoll.multiClipCount()) : "View");
                    }
                    else if (r == 6)
                    {
                        model.undo.beginNewTransaction ("Toggle fill mode");
                        model.setFillMode (! model.getFillMode());
                    }
                    else if (r == 100)
                    {
                        model.undo.beginNewTransaction ("Toggle MPE");
                        model.setTrackMpeEnabled (track,
                            ! ProjectModel::getTrackMpeZone (track).enabled);
                    }
                    else if (r == 101 || r == 102)
                    {
                        model.undo.beginNewTransaction ("Set MPE zone");
                        model.setTrackMpeZone (track, r == 102);
                    }
                    else if (r >= 112 && r <= 125)
                    {
                        model.undo.beginNewTransaction ("Set MPE members");
                        model.setTrackMpeMembers (track, r - 110);
                    }
                    else if (r == 142 || r == 154 || r == 178 || r == 226)
                    {
                        model.undo.beginNewTransaction ("Set MPE bend range");
                        model.setTrackMpePitchRange (track, r - 130);
                    }
                });
        };

        // Step record: played notes land at the step cursor, one step at a time.
        addAndMakeVisible (stepButton);
        stepButton.setClickingTogglesState (true);
        stepButton.setTooltip ("Step record: each note (or held chord) you play is written\n"
                               "at the cursor, which then advances one grid step.\n"
                               "Arrow keys move the cursor (right = insert a rest).");
        stepButton.onClick = [this]
        {
            // Flush the shared input FIFO while the OLD step state is still
            // active: enabling cannot ingest earlier playing, and disabling
            // cannot strand the final note-off behind the timer tick.
            if (onBeforeStepRecordToggle)
                onBeforeStepRecordToggle();
            pianoRoll.setStepRecord (stepButton.getToggleState());
        };

        // Snap toggle: the grid stays VISIBLE, it just stops pulling. (Alt while
        // dragging is the momentary version of the same thing.)
        addAndMakeVisible (snapButton);
        snapButton.setClickingTogglesState (true);
        snapButton.setToggleState (true, dontSendNotification);
        snapButton.setTooltip ("Snap to grid (the grid stays visible either way).\n"
                               "Right-click for grid swing - a shuffled grid you draw straight onto.");
        snapButton.onClick = [this]
        {
            pianoRoll.setSnapEnabled (snapButton.getToggleState());
            score.setSnapEnabled (snapButton.getToggleState());
            drumGrid.setSnapEnabled (snapButton.getToggleState());
        };
        // Grid swing lives on the Snap button because it is a property of the
        // grid's PULL, not of the notes: quantize-swing shuffles what you
        // already played, this shuffles what you are about to draw. Right-click
        // rather than another header control - the header has no width left,
        // and a Button's onClick carries no modifiers to test.
        snapButton.addMouseListener (this, false);

        addAndMakeVisible (scaleRootBox);
        for (int i = 0; i < 12; ++i)
            scaleRootBox.addItem (music::noteName (i), i + 1);
        scaleRootBox.setSelectedId (1, dontSendNotification);
        scaleRootBox.onChange = [this]
        {
            pianoRoll.setScale (scaleRootBox.getSelectedId() - 1,
                                scaleModeBox.getSelectedId() - 1);
            score.setKey (scaleRootBox.getSelectedId() - 1,
                          scaleModeBox.getSelectedId() - 1);
        };

        addAndMakeVisible (scaleModeBox);
        scaleModeBox.addItem ("No scale", 1);
        scaleModeBox.addItem ("Major", 2);
        scaleModeBox.addItem ("Minor", 3);
        scaleModeBox.addItem ("Dorian", 4);
        scaleModeBox.addItem ("Phrygian", 5);
        scaleModeBox.addItem ("Lydian", 6);
        scaleModeBox.addItem ("Mixolydian", 7);
        scaleModeBox.addItem ("Pentatonic", 8);
        scaleModeBox.setSelectedId (1, dontSendNotification);
        scaleModeBox.onChange = scaleRootBox.onChange;

        addAndMakeVisible (quantizeButton);
        quantizeButton.onClick = [this]
        {
            if (score.isVisible()) score.quantizeSelection();
            else                   pianoRoll.quantizeSelection();
        };
        // Right-click opens the feel settings — the plain click stays a plain
        // quantize, so the beginner path is unchanged. A mouse listener rather
        // than onClick, because a Button's click callback carries no modifiers.
        quantizeButton.addMouseListener (this, false);
        chordButton.addMouseListener (this, false);
        melodyButton.addMouseListener (this, false);
        arpButton.addMouseListener (this, false);

        // Generators — each a compact button that drops a menu of variants and
        // stamps scale-aware notes at the playhead (one undo step).
        addAndMakeVisible (chordButton);
        chordButton.setTooltip ("Insert a chord at the playhead, generate the active chord-track harmony, "
                                "or detect harmony from selected notes.\nRight-click for generator options.");
        chordButton.onClick = [this]
        {
            PopupMenu m;
            if (drumGrid.isVisible())
            {
                const char* styles[] { "Four on the floor", "Backbeat", "Half-time",
                                       "Breakbeat", "Trap-inspired" };
                for (int i = 0; i < 5; ++i) m.addItem (i + 1, styles[i]);
            }
            else
            {
                m.addItem (100, "Insert chord-track harmony", pianoRoll.hasChordTrack());
                m.addItem (101, "Write selected notes to chord track", pianoRoll.hasNoteSelection());
                m.addItem (102, "Conform notes to chord track", pianoRoll.hasChordTrack());
                m.addSeparator();
                const char* q[] { "Major", "Minor", "Maj7", "Min7", "Sus2", "Sus4", "Dim", "Aug" };
                for (int i = 0; i < 8; ++i) m.addItem (i + 1, q[i]);
            }
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&chordButton),
                [this] (int r)
                {
                    if (r <= 0) return;
                    if (drumGrid.isVisible()) drumGrid.generateGroove (r - 1);
                    else if (r == 100)         pianoRoll.generateChordFromTrack();
                    else if (r == 101)         pianoRoll.writeSelectionToChordTrack();
                    else if (r == 102)         pianoRoll.conformToChordTrack();
                    else                       pianoRoll.generateChord (r - 1);
                });
        };

        addAndMakeVisible (melodyButton);
        melodyButton.setTooltip ("Generate a scale-aware melody at the playhead");
        melodyButton.onClick = [this]
        {
            PopupMenu m;
            if (drumGrid.isVisible())
            {
                m.addItem (1, "Sparse");
                m.addItem (2, "Balanced");
                m.addItem (3, "Dense");
            }
            else
            {
                const char* st[] { "Ascending", "Descending", "Random", "Arch" };
                for (int i = 0; i < 4; ++i) m.addItem (i + 1, st[i]);
            }
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&melodyButton),
                [this] (int r)
                {
                    if (r <= 0) return;
                    if (drumGrid.isVisible()) drumGrid.generateEuclideanKit (r - 1);
                    else                      pianoRoll.generateMelody (r - 1);
                });
        };

        addAndMakeVisible (arpButton);
        arpButton.setTooltip ("Arpeggiate the selected chord (or a default triad)");
        arpButton.onClick = [this]
        {
            PopupMenu m;
            const char* st[] = { "Up", "Down", "Up-Down", "Random" };
            if (drumGrid.isVisible())
            {
                const char* fills[] { "Snare pickup", "Snare build", "Tom run", "Break fill" };
                for (int i = 0; i < 4; ++i) m.addItem (i + 1, fills[i]);
            }
            else
            {
            for (int i = 0; i < 4; ++i) m.addItem (i + 1, st[i]);
            }
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&arpButton),
                [this] (int r)
                {
                    if (r <= 0) return;
                    if (drumGrid.isVisible()) drumGrid.generateFill (r - 1);
                    else                      pianoRoll.generateArp (r - 1);
                });
        };

        // Octave shift for the selection (or all notes if none) — same as the
        // Shift+Up/Down shortcuts, but discoverable as buttons.
        addAndMakeVisible (octDownButton);
        octDownButton.setTooltip ("Move notes down one octave (Shift+Down)");
        octDownButton.onClick = [this] { transposeNotes (-12); };
        addAndMakeVisible (octUpButton);
        octUpButton.setTooltip ("Move notes up one octave (Shift+Up)");
        octUpButton.onClick = [this] { transposeNotes (12); };

        addAndMakeVisible (zoomOutButton);
        zoomOutButton.setTitle ("Zoom out");
        zoomOutButton.setTooltip ("Zoom out (Ctrl / Cmd + wheel also zooms)");
        zoomOutButton.onClick = [this] { zoomEditor (false); };
        addAndMakeVisible (zoomInButton);
        zoomInButton.setTitle ("Zoom in");
        zoomInButton.setTooltip ("Zoom in (Ctrl / Cmd + wheel also zooms)");
        zoomInButton.onClick = [this] { zoomEditor (true); };

        addAndMakeVisible (closeButton);
        closeButton.onClick = [this] { if (onClose) onClose(); };

        // Always shown: the tools that did not fit, and the settings that
        // were only on a right-click of Quantize, Snap and the generators.
        addAndMakeVisible (overflowButton);
        overflowButton.setTitle ("More MIDI tools");
        overflowButton.setTooltip ("Tools that do not fit at this width, and settings for "
                                   "Quantize, the grid's swing and the generators");
        overflowButton.onClick = [this] { showOverflowMenu(); };

        addChildComponent (noteBar);
        noteBar.onDuplicate = [this] { duplicateSelectedNotes(); };
        noteBar.onDelete    = [this] { deleteSelectedNotes(); };
        noteBar.onMore      = [this] { if (pianoRoll.isVisible()) pianoRoll.showSelectionMenu(); };
        noteBar.onVelocity  = [this] { if (pianoRoll.isVisible()) pianoRoll.showVelocityMenu (&noteBar.velocityAnchor()); };
        noteBar.onDeselect  = [this]
        {
            if (score.isVisible())          score.clearSelection();
            else if (pianoRoll.isVisible()) pianoRoll.clearSelection();
            refreshNoteBar();
        };
        startTimerHz (10);

        addAndMakeVisible (pianoRoll);
        addChildComponent (score);        // hidden until score mode
        addChildComponent (drumGrid);     // hidden until drum mode
        addAndMakeVisible (keyboard);
        keyboard.setAvailableRange (36, 96);
        keyboard.setKeyWidth (22.0f);
        // MainComponent owns musical typing and the Keys toggle. JUCE's
        // independent default mapping would otherwise play a second octave
        // and consume key-state events when this piano has keyboard focus.
        keyboard.clearKeyMappings();

        pianoRoll.onPreviewNote = [this] (int n, float v) { if (onPreviewNote) onPreviewNote (n, v); };
        score.onPreviewNote     = [this] (int n, float v) { if (onPreviewNote) onPreviewNote (n, v); };
        drumGrid.onPreviewNote  = [this] (int n, float v) { if (onPreviewNote) onPreviewNote (n, v); };

        // Piano-roll navigation scrollbars (pitch on the right, time at the
        // bottom). The roll fires onViewChanged when the wheel/zoom moves it.
        addAndMakeVisible (vScroll);
        addAndMakeVisible (hScroll);
        vScroll.addListener (this);
        hScroll.addListener (this);
        pianoRoll.onViewChanged = [this] { syncScrollbars(); };

        // Start with the controls for "no clip open", as closing a clip leaves
        // them. Until a clip opened, the drum grid's pattern controls showed in
        // the piano roll's toolbar, with an empty variation menu.
        updateMode();
    }

    EditorPanel::~EditorPanel()
    {
        model.state.removeListener (this);
    }

    ValueTree EditorPanel::editedTrack() const
    {
        // Resolves both timeline clips and Dumpster slots to their owning track,
        // so the Piano/Score/Drum toggle works the same in either place.
        return model.trackForClip (clip);
    }

    void EditorPanel::setClip (ValueTree newClip)
    {
        setClips (newClip, {});
    }

    void EditorPanel::setClips (ValueTree newClip, const Array<ValueTree>& selectedClips)
    {
        // Step mode belongs to the clip being edited, not to the application.
        // Leaving it latched while a document/clip disappears would make MIDI
        // input unexpectedly edit whichever clip is opened next.
        if (! newClip.isValid())
        {
            pianoRoll.setStepRecord (false);
            stepButton.setToggleState (false, dontSendNotification);
        }
        clip = newClip;
        pianoRoll.setClips (clip, selectedClips);
        score.setClip (clip);
        viewButton.setButtonText (pianoRoll.isMultiClipEditing()
            ? "Multi " + String (pianoRoll.multiClipCount()) : "View");
        drumGrid.setClip (clip);
        updateMode();
        syncScrollbars();
    }

    void EditorPanel::syncScrollbars()
    {
        // Vertical = pitch: the bar runs 0..128 from the TOP (highest notes), so
        // the thumb start is the distance of the top note below 127.
        const int rows = pianoRoll.visibleNoteRows();
        vScroll.setRangeLimits (0.0, 128.0, juce::dontSendNotification);
        vScroll.setCurrentRange ((double) (127 - pianoRoll.getTopNote()),
                                 (double) rows, juce::dontSendNotification);

        // Horizontal = time.
        const double end = juce::jmax (pianoRoll.contentEndSeconds(),
                                       pianoRoll.getViewStart() + pianoRoll.visibleSeconds());
        hScroll.setRangeLimits (pianoRoll.contentStartSeconds(), end,
                                juce::dontSendNotification);
        hScroll.setCurrentRange (pianoRoll.getViewStart(), pianoRoll.visibleSeconds(),
                                 juce::dontSendNotification);
    }

    void EditorPanel::scrollBarMoved (juce::ScrollBar* bar, double newStart)
    {
        if (bar == &vScroll)
            pianoRoll.setTopNote (127 - (int) std::round (newStart));
        else if (bar == &hScroll)
            pianoRoll.setViewStart (newStart);
    }

    void EditorPanel::updateMode()
    {
        // Piano/Score/Drum is a per-track view; without an open clip there's no track
        // to switch, so the toggle would silently do nothing. Grey it out (and
        // the tools) so it clearly reads as unavailable rather than broken.
        const bool hasClip = editedTrack().isValid();
        modeToggle.setEnabled (hasClip);

        const auto mode = ProjectModel::getEditorMode (editedTrack());
        const bool drum = mode == "drum";
        const bool notation = mode == "score";
        drumGrid.setVisible (drum);
        score.setVisible (notation);
        pianoRoll.setVisible (! drum && ! notation);
        modeToggle.setSelected (drum ? 2 : notation ? 1 : 0);
        for (auto* b : { &drawTool, &selectTool, &eraseTool })   // pitched-note editors only
            b->setVisible (! drum);
        // The three generator slots are mode-aware: harmonic tools in the
        // piano roll, rhythm-native whole-kit tools in the drum grid.
        chordButton.setVisible (hasClip);
        melodyButton.setVisible (hasClip);
        arpButton.setVisible (hasClip);
        chordButton.setButtonText (drum ? "Groove" : "Chord");
        melodyButton.setButtonText (drum ? "Euclid" : "Melody");
        arpButton.setButtonText (drum ? "Fill" : "Arp");
        chordButton.setTooltip (drum
            ? "Replace core drum lanes with a complete groove preset"
            : "Insert or detect harmony, use the project chord track, or conform selected notes.\n"
              "Right-click for generator options.");
        melodyButton.setTooltip (drum
            ? "Generate a full-kit Euclidean rhythm at sparse, balanced, or dense intensity"
            : "Generate a scale-aware melody at the playhead");
        arpButton.setTooltip (drum
            ? "Replace the final bar with a snare, tom, or break fill"
            : "Arpeggiate the selected chord (or a default triad)");
        octDownButton.setVisible (! drum);
        octUpButton.setVisible (! drum);
        zoomOutButton.setVisible (hasClip);
        zoomInButton.setVisible (hasClip);
        stepButton.setVisible (! drum && ! notation);
        viewButton.setVisible (hasClip);
        viewButton.setButtonText (notation ? "Score"
            : pianoRoll.isMultiClipEditing() ? "Multi " + String (pianoRoll.multiClipCount())
                                             : "View");
        viewButton.setTooltip (notation
            ? "Score engraving, project key changes, and MusicXML 4.0 interchange"
            : "View options, selected-clip MIDI editing, MPE setup, and Fill mode");
        // Scrollbars belong to the piano roll only.
        vScroll.setVisible (! drum && ! notation);
        hScroll.setVisible (! drum && ! notation);

        // Pattern length is a drum idea; the piano roll edits whole clips.
        patternBox.setVisible (drum);
        variationBox.setVisible (drum);
        addVariationButton.setVisible (drum);
        removeVariationButton.setVisible (drum);
        chainButton.setVisible (drum);
        scaleRootBox.setVisible (! drum);
        scaleModeBox.setVisible (! drum);
        if (drum)
        {
            // Reflect what the clip already says rather than resetting it -
            // reopening an editor must not quietly retime the part.
            const double pat = drumGrid.patternLengthSeconds();
            const double bar  = drumGrid.barLengthSeconds();
            int id = 1;
            if (bar > 0.0)
                for (int i = 1; i < 5; ++i)
                {
                    static const int kBars[5] = { 0, 1, 2, 4, 8 };
                    if (std::abs (pat - bar * kBars[i]) < 0.01) { id = i + 1; break; }
                }
            patternBox.setSelectedId (id, dontSendNotification);
            refreshPatternControls();
        }
        resized();
        repaint();
    }

    void EditorPanel::refreshPatternControls()
    {
        if (! clip.isValid())
            return;

        const int count = juce::jmax (1, drumGrid.variationCount());
        const int selected = juce::jlimit (0, count - 1, drumGrid.variationIndex());
        variationBox.clear (dontSendNotification);
        for (int i = 0; i < count; ++i)
            variationBox.addItem ("Var " + String::charToString (
                (juce::juce_wchar) ('A' + i)), i + 1);
        variationBox.setSelectedId (selected + 1, dontSendNotification);
        addVariationButton.setEnabled (count < 8);
        removeVariationButton.setEnabled (selected > 0);

        StringArray labels;
        for (const int value : drumGrid.patternChain())
            labels.add (String::charToString ((juce::juce_wchar) ('A' + value)));
        auto summary = labels.joinIntoString ("-");
        if (summary.length() > 11)
            summary = summary.substring (0, 10) + String::fromUTF8 ("…");
        chainButton.setButtonText ("Chain " + summary);
        resized();
    }

    void EditorPanel::showPatternChainEditor()
    {
        if (! clip.isValid())
            return;

        StringArray labels;
        for (const int value : drumGrid.patternChain())
            labels.add (String::charToString ((juce::juce_wchar) ('A' + value)));

        auto window = std::make_shared<AlertWindow> (
            "Pattern chain",
            "Enter up to 64 variation letters in playback order (for example A A B C).",
            MessageBoxIconType::NoIcon);
        window->addTextEditor ("chain", labels.joinIntoString (" "));
        window->addButton ("Apply", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        window->enterModalState (true, ModalCallbackFunction::create (
            [this, window] (int result)
            {
                if (result != 1)
                    return;
                const int count = juce::jmax (1, drumGrid.variationCount());
                const auto tokens = StringArray::fromTokens (
                    window->getTextEditorContents ("chain").toUpperCase(),
                    " ,;->", {});
                std::vector<int> chain;
                for (const auto& token : tokens)
                {
                    if ((int) chain.size() >= 64)
                        break;
                    int value = -1;
                    if (token.length() == 1 && token[0] >= 'A' && token[0] <= 'H')
                        value = (int) token[0] - (int) 'A';
                    else if (token.containsOnly ("0123456789"))
                        value = token.getIntValue() - 1;   // user-facing 1..8
                    if (value >= 0 && value < count)
                        chain.push_back (value);
                }
                drumGrid.setPatternChain (chain);
                refreshPatternControls();
            }), false);
    }

    void EditorPanel::paint (Graphics& g)
    {
        theme::chrome::panel (g, getLocalBounds().toFloat(), c::surface);

        // Header strip with the clip name.
        const auto headerH = (float) headerHeight;
        theme::chrome::bar (g, Rectangle<float> (0.0f, 0.0f, (float) getWidth(), headerH), c::surface2);
        g.setColour (c::line);
        g.fillRect (0, headerHeight, getWidth(), 1);

        g.setGradientFill ({ c::accent2.withAlpha (0.52f), 0.0f, 0.0f,
                             c::accent.withAlpha (0.52f), (float) getWidth(), 0.0f, false });
        g.fillRect (0.0f, headerH - 1.0f, (float) getWidth(), 1.0f);

        // "● Track · clip" — a colour dot (the track's tint) + track and clip names.
        auto track = editedTrack();
        Colour dot = c::accent2;
        if (track.isValid())
            dot = track.hasProperty (ids::colour)
                ? Colour ((juce::uint32) (int) track[ids::colour])
                : theme::trackDefaultColour (track.getParent().indexOf (track));

        g.setColour (dot);
        g.fillEllipse ((float) s::md, (float) rowHeight * 0.5f - 4.0f, 8.0f, 8.0f);

        const auto trackName = trackNameText();
        g.setColour (c::text);
        g.setFont (theme::type::heading());
        const int nameX = s::md + 16;
        const int nameRight = jmax (nameX, s::xs + nameWidth);
        const int tW = jmin ((int) juce::GlyphArrangement::getStringWidth (
                                 theme::type::heading(), trackName),
                             jmax (0, nameRight - nameX));
        g.drawText (trackName, nameX, 0, tW + 6, rowHeight, Justification::centredLeft);

        if (clip.isValid())
        {
            g.setColour (c::dim);
            g.setFont (theme::type::ui (12.0f));
            g.drawText (clipNameText(),
                        nameX + tW + 10, 0,
                        jmax (0, nameRight - (nameX + tW + 10)), rowHeight,
                        Justification::centredLeft);
        }
    }

    String EditorPanel::trackNameText() const
    {
        const auto track = editedTrack();
        return track.isValid() ? track[ids::name].toString() : String ("MIDI editor");
    }

    String EditorPanel::clipNameText() const
    {
        return String::fromUTF8 ("\xC2\xB7  ") + clip[ids::name].toString();
    }

    // The nameWidth at which paint() shows the track and clip names whole.
    int EditorPanel::nameWidthNeeded() const
    {
        const int nameX = s::md + 16;
        int right = nameX + (int) std::ceil (juce::GlyphArrangement::getStringWidth (
                                                 theme::type::heading(), trackNameText()));
        right += clip.isValid()
            ? 10 + (int) std::ceil (juce::GlyphArrangement::getStringWidth (
                                        theme::type::ui (12.0f), clipNameText())) + 2
            : 6;
        return right - s::xs;
    }

    void EditorPanel::mouseDown (const juce::MouseEvent& e)
    {
        if (! e.mods.isPopupMenu())
            return;
        // Right-click a toolbar button for its settings (listeners added in the
        // constructor): Quantize gets feel options, the generators share one
        // options menu.
        if (e.eventComponent == &quantizeButton)
            pianoRoll.showQuantizeMenu (&quantizeButton);
        else if (e.eventComponent == &chordButton || e.eventComponent == &melodyButton
                 || e.eventComponent == &arpButton)
        {
            if (! drumGrid.isVisible())
                pianoRoll.showGeneratorMenu (static_cast<juce::Component*> (e.eventComponent));
        }
        else if (e.eventComponent == &snapButton)
            showGridSwingMenu();
    }

    // Grid swing: how far the off-beat slots of the DRAWING grid are pushed
    // late. 1/3 (33%) is the classic triplet shuffle; the values in between
    // are the ones people actually dial in.
    void EditorPanel::showGridSwingMenu()
    {
        const double cur = pianoRoll.getGridSwing();
        static const int kSwings[] = { 0, 15, 25, 33, 42, 50, 66 };

        juce::PopupMenu m;
        m.addSectionHeader ("Grid swing");
        for (int i = 0; i < 7; ++i)
            m.addItem (i + 1,
                       kSwings[i] == 0 ? juce::String ("Straight")
                                       : juce::String (kSwings[i]) + "%"
                                         + (kSwings[i] == 33 ? juce::String (" (triplet shuffle)")
                                                             : juce::String()),
                       true, juce::roundToInt (cur * 100.0) == kSwings[i]);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&snapButton),
            [this, safe = juce::Component::SafePointer<EditorPanel> (this)] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                const double sw = (double) kSwings[r - 1] / 100.0;
                pianoRoll.setGridSwing (sw);
                drumGrid.setGridSwing (sw);
                // The button says so, because a swung grid that looks like a
                // straight one is how you lose an hour wondering why notes
                // will not sit on the beat.
                snapButton.setButtonText (sw > 0.0 ? "Snap " + juce::String (kSwings[r - 1]) + "%"
                                                   : juce::String ("Snap"));
            });
    }

    // Ids for the header controls. The order here is the order they appear.
    namespace toolbar_id
    {
        enum
        {
            mode = 1, draw, select, erase, grid,
            pattern, variation, addVariation, removeVariation, chain,
            snap, view, step, scaleRoot, scaleMode, quantize,
            chord, melody, arp, octDown, octUp, zoomOut, zoomIn
        };
    }

    juce::Component* EditorPanel::controlForId (int id)
    {
        switch (id)
        {
            case toolbar_id::mode:            return &modeToggle;
            case toolbar_id::draw:            return &drawTool;
            case toolbar_id::select:          return &selectTool;
            case toolbar_id::erase:           return &eraseTool;
            case toolbar_id::grid:            return &gridBox;
            case toolbar_id::pattern:         return &patternBox;
            case toolbar_id::variation:       return &variationBox;
            case toolbar_id::addVariation:    return &addVariationButton;
            case toolbar_id::removeVariation: return &removeVariationButton;
            case toolbar_id::chain:           return &chainButton;
            case toolbar_id::snap:            return &snapButton;
            case toolbar_id::view:            return &viewButton;
            case toolbar_id::step:            return &stepButton;
            case toolbar_id::scaleRoot:       return &scaleRootBox;
            case toolbar_id::scaleMode:       return &scaleModeBox;
            case toolbar_id::quantize:        return &quantizeButton;
            case toolbar_id::chord:           return &chordButton;
            case toolbar_id::melody:          return &melodyButton;
            case toolbar_id::arp:             return &arpButton;
            case toolbar_id::octDown:         return &octDownButton;
            case toolbar_id::octUp:           return &octUpButton;
            case toolbar_id::zoomOut:         return &zoomOutButton;
            case toolbar_id::zoomIn:          return &zoomInButton;
            default:                          return nullptr;
        }
    }

    void EditorPanel::showOverflowMenu()
    {
        juce::PopupMenu menu;
        for (int id : overflowIds)
        {
            auto* control = controlForId (id);
            if (auto* button = dynamic_cast<juce::Button*> (control))
            {
                const auto label = [id, button]
                {
                    switch (id)
                    {
                        case toolbar_id::draw:            return juce::String ("Draw notes");
                        case toolbar_id::select:          return juce::String ("Select notes");
                        case toolbar_id::erase:           return juce::String ("Erase notes");
                        case toolbar_id::addVariation:    return juce::String ("Add variation");
                        case toolbar_id::removeVariation: return juce::String ("Remove variation");
                        case toolbar_id::zoomOut:         return juce::String ("Zoom out");
                        case toolbar_id::zoomIn:          return juce::String ("Zoom in");
                        default:                          return button->getButtonText();
                    }
                }();
                menu.addItem (label, button->isEnabled(), false,
                              [button] { button->triggerClick(); });
            }
            else if (auto* box = dynamic_cast<juce::ComboBox*> (control))
            {
                juce::PopupMenu sub;
                for (int i = 0; i < box->getNumItems(); ++i)
                {
                    const int itemId = box->getItemId (i);
                    sub.addItem (box->getItemText (i), box->isEnabled(),
                                 box->getSelectedId() == itemId,
                                 [box, itemId] { box->setSelectedId (itemId, juce::sendNotification); });
                }
                const auto label = id == toolbar_id::scaleRoot ? juce::String ("Scale root")
                                 : id == toolbar_id::scaleMode ? juce::String ("Scale mode")
                                 : box->getTitle().isNotEmpty() ? box->getTitle() : box->getText();
                menu.addSubMenu (label, sub, box->isEnabled());
            }
        }

        // Settings that were only on a right-click of their button. They open
        // against this button, since their own may be in this menu too.
        if (! overflowIds.empty())
            menu.addSeparator();
        const bool drum = drumGrid.isVisible();
        if (! drum)
            menu.addItem (juce::String::fromUTF8 ("Quantize settings\xE2\x80\xA6"), true, false,
                          [this] { pianoRoll.showQuantizeMenu (&overflowButton); });
        menu.addItem (juce::String::fromUTF8 ("Grid swing\xE2\x80\xA6"), true, false,
                      [this] { showGridSwingMenu(); });
        if (! drum && chordButton.isVisible())
            menu.addItem (juce::String::fromUTF8 ("Generator options\xE2\x80\xA6"), true, false,
                          [this] { pianoRoll.showGeneratorMenu (&overflowButton); });

        menu.showMenuAsync (juce::PopupMenu::Options()
                                .withTargetComponent (&overflowButton));
    }

    void EditorPanel::zoomEditor (bool in)
    {
        if (score.isVisible())
        {
            if (in) score.zoomIn(); else score.zoomOut();
        }
        else if (drumGrid.isVisible())
            drumGrid.zoomTime (in ? 1.25f : 0.8f);
        else
            pianoRoll.zoomTime (in ? 1.25f : 0.8f);
    }

    // Shows the note bar while notes are selected in the piano roll or the
    // score, and keeps its count current. Selection changes in many places
    // inside the editors, so this asks them a few times a second rather than
    // being told.
    void EditorPanel::refreshNoteBar()
    {
        const bool piano = pianoRoll.isVisible();
        const int count = ! clip.isValid() ? 0
                        : score.isVisible() ? score.selectedNoteCount()
                        : piano ? pianoRoll.selectedNoteCount() : 0;
        if (count == noteBarCount && piano == noteBarHasMenu)
            return;
        noteBarCount = count;
        noteBarHasMenu = piano;
        noteBar.setVisible (count > 0);
        if (count > 0)
        {
            noteBar.showNotes (count, piano);
            positionNoteBar();
            noteBar.toFront (false);
        }
    }

    // Top centre of the note area, clear of the keys on the left and of where
    // notes are usually being edited.
    void EditorPanel::positionNoteBar()
    {
        const auto area = (score.isVisible() ? score.getBounds() : pianoRoll.getBounds()).reduced (s::sm);
        const int width = juce::jmin (noteBar.preferredWidth(), area.getWidth());
        noteBar.setBounds (area.getCentreX() - width / 2, area.getY() + (int) PianoRollEditor::topRulerHeight(),
                           width, SelectionActionBar::height);
    }

    void EditorPanel::resized()
    {
        using editor_toolbar::Item;

        // Only buttons may leave the bar. Segmented and combo-box controls stay
        // directly clickable; low-priority buttons move into the labelled More
        // menu before they can collide with the grid selector at narrow widths.
        std::vector<Item> items {
            { toolbar_id::mode, 138, 0 },
            { toolbar_id::draw,   40, 1 },
            { toolbar_id::select, 40, 1 },
            { toolbar_id::erase,  40, 1 },
            { toolbar_id::grid, 78, 0 },
            { toolbar_id::pattern,         70, 0 },
            { toolbar_id::variation,       64, 0 },
            { toolbar_id::addVariation,    40, 1 },
            { toolbar_id::removeVariation, 40, 1 },
            { toolbar_id::chain,          104, 2 },
            // Wide enough for "Snap 33%" - the swing read-out must not clip, or the
            // one cue that the grid is shuffled disappears exactly when it matters.
            { toolbar_id::snap, 76, 1 },
            { toolbar_id::view, 52, 3 },
            { toolbar_id::step, 46, 3 },
            { toolbar_id::scaleRoot, 58, 0 },
            { toolbar_id::scaleMode, 88, 0 },
            { toolbar_id::quantize, 80, 2 },
            { toolbar_id::chord,  56, 4 },
            { toolbar_id::melody, 62, 4 },
            { toolbar_id::arp,    46, 4 },
            { toolbar_id::octDown, 44, 5 },
            { toolbar_id::octUp,   44, 5 },
            { toolbar_id::zoomOut, 40, 2 },
            { toolbar_id::zoomIn,  40, 2 } };

        // updateMode() shows the controls the current editor and clip use; a
        // hidden one takes no room. Chord, Melody and Arp (no clip open) and
        // Oct-/Oct+ (drum grid) used to keep their slots and leave a gap.
        items.erase (std::remove_if (items.begin(), items.end(),
                                     [this] (const Item& item) { return ! controlForId (item.id)->isVisible(); }),
                     items.end());

        // Each control is at least as wide as its text needs (they sit 2 px
        // inside their slot). Fixed widths squeezed "No scale", "Oct+" and
        // "Score", and cut longer scale names short.
        constexpr int controlH = controlHeight;
        constexpr int inset = (rowHeight - controlHeight) / 2;
        for (auto& item : items)
        {
            auto* control = controlForId (item.id);
            if (auto* button = dynamic_cast<juce::TextButton*> (control))
                item.width = juce::jmax (item.width, text_fit::buttonWidth (*button, controlH) + 4);
            else if (auto* box = dynamic_cast<juce::ComboBox*> (control))
                item.width = juce::jmax (item.width, text_fit::comboBoxWidth (*box, controlH) + 4);
            else if (auto* segments = dynamic_cast<SegmentedControl*> (control))
                item.width = juce::jmax (item.width, segments->fittedWidth (controlH) + 4);
        }

        auto r = getLocalBounds();

        // Close and More are pinned to the top-right and never move or
        // overflow, so the plan is made for the width that is left of them.
        const int closeWidth = text_fit::buttonWidth (closeButton, controlH) + 4;
        const int moreWidth  = text_fit::buttonWidth (overflowButton, controlH) + 4;
        constexpr int overflowWidth = 0;
        const int available = juce::jmax (0, getWidth() - 2 * s::xs - closeWidth - moreWidth);
        const int minimumNameWidth = available < 360 ? 0 : 90;
        const int maximumRows = available < 360 ? 3 : 2;
        auto plan = editor_toolbar::planToolbar (
            items, available, overflowWidth, minimumNameWidth, 220, maximumRows);

        // Room for the whole clip name, when that only moves controls to the
        // row below rather than adding a row or sending them to the menu.
        if (minimumNameWidth > 0 && plan.nameWidth < nameWidthNeeded())
        {
            const int wanted = juce::jlimit (minimumNameWidth, 220, nameWidthNeeded());
            auto roomier = editor_toolbar::planToolbar (
                items, available, overflowWidth, wanted, 220, maximumRows);
            if (roomier.rowCount() <= plan.rowCount() && roomier.overflow.size() <= plan.overflow.size())
                plan = std::move (roomier);
        }

        overflowIds = plan.overflow;
        headerHeight = plan.rowCount() * rowHeight;
        nameWidth = plan.nameWidth;

        auto header = r.removeFromTop (headerHeight).reduced (s::xs, 0);
        closeButton.setBounds (header.removeFromRight (closeWidth)
                                     .removeFromTop (rowHeight).reduced (2, inset));
        overflowButton.setBounds (header.removeFromRight (moreWidth)
                                        .removeFromTop (rowHeight).reduced (2, inset));

        for (int rowIndex = 0; rowIndex < plan.rowCount(); ++rowIndex)
        {
            auto row = header.removeFromTop (rowHeight);
            if (rowIndex == 0)
                row.removeFromLeft (plan.nameWidth);   // clip name (painted)
            for (int id : plan.rows[(size_t) rowIndex])
            {
                const auto width = [&]
                {
                    for (const auto& item : items)
                        if (item.id == id) return item.width;
                    return 0;
                }();
                if (auto* control = controlForId (id))
                    control->setBounds (row.removeFromLeft (
                        juce::jmin (width, row.getWidth())).reduced (2, inset));
            }
        }

        // Anything in the menu must not also sit in the bar with stale bounds.
        for (int id : overflowIds)
            if (auto* control = controlForId (id))
                control->setBounds ({});

        // The on-screen keyboard is a convenience; in a short editor (the dock
        // at its default height) the notes need its room more.
        const bool showKeyboard = r.getHeight() >= 340;
        keyboard.setVisible (showKeyboard);
        if (showKeyboard)
            keyboard.setBounds (r.removeFromBottom (56));

        // Reserve gutters for the piano-roll scrollbars: time along the bottom
        // (inset to start under the grid, past the key column), pitch on the
        // right. The drum grid ignores them (hidden in drum mode) and fills r.
        constexpr int sb = 14;
        auto forDrum = r;
        drumGrid.setBounds (forDrum);
        score.setBounds (forDrum);

        auto hStrip = r.removeFromBottom (sb);
        hScroll.setBounds (hStrip.withTrimmedLeft (PianoRollEditor::keyColumnWidth())
                                 .withTrimmedRight (sb));
        auto vStrip = r.removeFromRight (sb);
        pianoRoll.setBounds (r);
        // The pitch scrollbar stops where the roll's own lanes begin.
        vScroll.setBounds (vStrip.withTrimmedBottom ((int) pianoRoll.velocityLaneHeight()));
        syncScrollbars();
        if (noteBar.isVisible())
            positionNoteBar();
    }
}
