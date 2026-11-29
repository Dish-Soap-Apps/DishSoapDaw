#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../model/ProjectModel.h"
#include "../model/MusicMath.h"
#include "theme/Metrics.h"

namespace dishsoap
{
    // The drum/step grid: the SAME midi Source as the piano roll, viewed as
    // pad lanes (one per DrumMap entry) with step cells. Clicking a cell
    // toggles a note. Notes on pitches outside the map are NOT shown but are
    // never touched — that's the lossless half of the piano↔drum promise
    // (a counter shows how many are hidden).
    class DrumGridEditor : public juce::Component,
                           private juce::ValueTree::Listener
    {
    public:
        DrumGridEditor (ProjectModel&);
        ~DrumGridEditor() override;

        void setClip (juce::ValueTree clip);
        void setGridDivision (int division)     { gridDivisor = (double) division; repaint(); }

        // The PATTERN is what the grid shows: the clip's loop unit when it has
        // one, else the whole clip. A drum part is written once and repeated,
        // so showing four identical bars of grid is four times the scrolling
        // for the same information.
        double patternLengthSeconds() const;
        double barLengthSeconds() const;

        // Set the repeat unit (0 = the whole clip, no looping). Extends the
        // clip when it is shorter than one pattern.
        void setPatternLengthSeconds (double seconds);

        int variationCount() const;
        int variationIndex() const;
        void setVariationIndex (int index);
        int duplicateVariation();
        void removeVariation();
        std::vector<int> patternChain() const;
        void setPatternChain (const std::vector<int>& chain);
        // Fractional divisors carry triplet (x1.5) and dotted (/1.5) grids.
        void setGridDivisor (double divisor)    { gridDivisor = divisor; repaint(); }
        // The drum grid is inherently step-based, so snap-off does not change
        // where a step lands - it is accepted for symmetry with the piano roll
        // and so the toolbar toggle has one meaning everywhere.
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            setTitle ("Drum grid");
            setDescription ("One row per drum pad, one column per step.");
            return std::make_unique<juce::AccessibilityHandler> (
                *this, juce::AccessibilityRole::group);
        }

        void setSnapEnabled (bool)              {}

        // Grid swing: the step grid itself shuffles, so every step you place
        // lands swung. The columns stay evenly readable on screen; it is the
        // TIME each column writes that moves.
        void setGridSwing (double s)            { gridSwing = juce::jlimit (0.0, 1.0, s); repaint(); }
        double getGridSwing() const             { return gridSwing; }
        void setPlayheadSeconds (double songSeconds) { playheadSong = songSeconds; repaint(); }
        // Zoom time about the middle of the view; the wheel zooms about the pointer.
        void zoomTime (float factor);

        // Full-kit toolbar generators. Grooves and Euclidean kits replace the
        // core lanes across the pattern; fills replace only the final bar.
        void generateGroove (int style);
        void generateEuclideanKit (int density);
        void generateFill (int style);

        std::function<void (int note, float velocity)> onPreviewNote;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        juce::ValueTree baseSource() const
        { return model.getSourceById (clip[ids::contentRef]); }
        juce::ValueTree source() const
        { return ProjectModel::getDrumVariation (baseSource(), variationIndex()); }
        juce::ValueTree notes() const   { return ProjectModel::getNotes (source()); }
        juce::ValueTree track() const   { return model.trackForClip (clip); }

        // Clip-length handle in the top ruler (x of the clip's end boundary).
        float xForTime (double t) const
        { return (float) padNameWidth + (float) ((t - viewStart) * pxPerSecond); }
        float clipEndX() const;
        bool  overLengthHandle (juce::Point<float>) const;

        // Ghost / normal / accent. Clicking a step cycles through these, so the
        // three levels a drum part actually needs need no modifier keys.
        static constexpr float kStepVelocities[3] = { 0.45f, 0.8f, 1.0f };
        juce::ValueTree dragVelNote;   // the step a vertical drag is riding
        float dragStartVelocity = 0.8f;

        juce::Array<juce::ValueTree> laneNotes (const juce::ValueTree& pad) const;
        void clearLane (juce::ValueTree pad);
        void euclideanFill (juce::ValueTree pad, int pulses);
        void shiftLane (juce::ValueTree pad, int stepsRight);
        juce::ValueTree padForVoice (music::DrumVoice voice) const;
        void applyGeneratedHits (const std::vector<music::DrumHit>& hits,
                                 int startSlot, int clearSlotCount,
                                 const juce::String& undoName);
        void promptPadRename (juce::ValueTree pad);
        void promptPadNote (juce::ValueTree pad);
        // Everything about one pad: rename, its MIDI note, choke group, order,
        // fills. The button at the end of the pad's name opens it.
        void showPadMenu (juce::ValueTree pad, int lane);

        // The pad column, left to right: colour dot and name (press to hear
        // the pad), then M, S and the pad's options, each a full-size target.
        static constexpr int padButton = theme::metrics::control;
        juce::Rectangle<float> padButtonBounds (int lane, int slotFromRight) const
        {
            return { (float) (padNameWidth - 4 - (slotFromRight + 1) * padButton),
                     (float) (topRulerH + lane * laneHeight) + (float) (laneHeight - padButton) * 0.5f,
                     (float) padButton, (float) padButton };
        }
        juce::Rectangle<float> padMuteBounds (int lane) const      { return padButtonBounds (lane, 2); }
        juce::Rectangle<float> padSoloBounds (int lane) const      { return padButtonBounds (lane, 1); }
        juce::Rectangle<float> padOptionsBounds (int lane) const   { return padButtonBounds (lane, 0); }

        double gridSwing = 0.0;

        double gridStep() const
        {
            return music::gridStepSeconds (model.getBpm(), gridDivisor);
        }

        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { repaint(); }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override             { repaint(); }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;

        ProjectModel& model;
        juce::ValueTree clip;

        double viewStart   = 0.0;
        double playheadSong = -1.0;   // song seconds; < 0 hides the playhead
        // Wide enough that a sixteenth at 120 bpm is a full-size step.
        float  pxPerSecond = 288.0f;
        double gridDivisor = 4.0;   // 16ths (x1.5 triplet, /1.5 dotted)
        bool   draggingLength = false;
        bool   hoverLenHandle = false;

        static constexpr int padNameWidth = 204;   // dot | name over note number | M | S | options
        static constexpr int laneHeight   = theme::metrics::row;
        // The pad buttons are painted and hit-tested from the rectangles above,
        // so their size is settled here rather than measured in a test.
        static_assert (padButton >= theme::metrics::control && laneHeight >= padButton,
                       "a pad's M, S and options buttons must be full-size press targets");
        static constexpr int topRulerH    = 28;   // clip-length ruler

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DrumGridEditor)
    };
}
