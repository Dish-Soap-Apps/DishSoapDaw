#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../model/ProjectModel.h"
#include "../model/ScoreNotation.h"
#include "../io/MusicXml.h"
#include "../io/ScorePdf.h"

namespace dishsoap
{
    // A notation view over the same MIDI Source edited by PianoRollEditor.
    // View changes never copy or translate notes, so switching is lossless.
    class ScoreEditor : public juce::Component,
                        private juce::ValueTree::Listener
    {
    public:
        enum class Tool { pencil, select, eraser };

        explicit ScoreEditor (ProjectModel&);
        ~ScoreEditor() override;

        void setClip (juce::ValueTree);
        juce::ValueTree getClip() const { return clip; }
        void setGridDivisor (double divisor) { gridDivisor = juce::jmax (0.25, divisor); repaint(); }
        void setSnapEnabled (bool on) { snapOn = on; }
        void setKey (int root, int mode) { keyRoot = root; keyMode = mode; repaint(); }
        void setTool (Tool next) { tool = next; }

        void setPlayheadSeconds (double songSeconds);
        void setLoopRegion (bool on, double startSeconds, double endSeconds);
        void zoomIn();
        void zoomOut();
        void zoomReset();

        void selectAll();
        void deleteSelection();
        void duplicateSelection();
        int  selectedNoteCount() const   { return selection.size(); }
        void clearSelection()            { selection.clear(); repaint(); }
        void nudgeSelection (int timeSteps, int semitones);
        void transposeSelection (int semitones);
        void selectAdjacentNote (int direction);
        void quantizeSelection();
        void splitAtPlayhead();
        void copySelection();
        void cutSelection();
        void pasteClipboard();
        void pasteClipboardInPlace();
        void showInterchangeMenu (juce::Component* target);
        void setSelectionScoreVoice (int voice);
        void setSelectionScoreStaff (int staff);
        void setSelectionBeamGroup (bool grouped);
        void setSelectionTuplet (int number, int inTimeOf);
        void clearSelectionTuplets();
        void setSelectionSlur (bool grouped);
        void clearSelectionScoreText();
        void setSelectionArticulation (const juce::String& articulation);
        void setSelectionDynamic (int level);

        std::function<void (int, float)> onPreviewNote;

        void paint (juce::Graphics&) override;
        void resized() override { repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&,
                             const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress&) override;

        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    private:
        struct Geometry
        {
            float lineSpacing = 11.0f;
            float trebleTop = 60.0f;
            float trebleBottom = 104.0f;
            float bassTop = 148.0f;
            float bassBottom = 192.0f;
        };

        enum class Drag { none, move, resize };
        struct DragOrigin { juce::ValueTree note; double start = 0.0; int pitch = 60; };
        struct ClipboardNote
        {
            int pitch = 60;
            double start = 0.0, length = 1.0;
            float velocity = 0.8f;
            int channel = 1;
            juce::ValueTree templateNote; // preserves channel, expression, and score voice metadata
        };
        struct EngravingMark
        {
            juce::ValueTree note;
            int sourceNoteIndex = -1;
            notation::RhythmicFragment fragment;
            notation::Duration writtenDuration;
            int voice = 0;
            int voiceCount = 1;
            float collisionOffsetX = 0.0f;
            float accidentalOffsetX = 0.0f;
            notation::Clef clef = notation::Clef::treble;
            bool beamed = false;
            bool beamStemsUp = true;
        };

        juce::ValueTree notes() const;
        Geometry geometry() const;
        float xForQuarter (double quarter) const;
        double quarterForX (float x) const;
        float yForPitch (int midiNote, notation::Clef clef,
                         double sourceQuarter = -1.0) const;
        int pitchForY (float y) const;
        juce::Rectangle<float> noteHeadBoundsAt (int pitch, double quarter) const;
        juce::Rectangle<float> noteHeadBoundsAtClef (
            int pitch, double quarter, notation::Clef clef) const;
        juce::Rectangle<float> noteHeadBounds (const juce::ValueTree&) const;
        juce::Rectangle<float> noteHitBounds (const juce::ValueTree&) const;
        juce::ValueTree noteAt (juce::Point<float>) const;
        bool onDurationHandle (const juce::ValueTree&, juce::Point<float>) const;
        double snapped (double quarter, bool floorToCell = false) const;
        double contentEndQuarter() const;
        double gridStep() const { return 1.0 / juce::jmax (0.25, gridDivisor); }
        void drawStaff (juce::Graphics&, notation::Clef, float top, float bottom);
        void drawLedgerLines (juce::Graphics&, float x, int step,
                              notation::Clef, float bottom);
        void drawRhythmicNoteGlyph (juce::Graphics&, const juce::ValueTree&,
                                    const notation::RhythmicFragment&, bool selected,
                                    bool showAccidental,
                                    const notation::Duration& writtenDuration,
                                    bool drawOwnStem, bool stemUp, float voiceOffsetX,
                                    notation::Clef, float accidentalOffsetX);
        void drawTie (juce::Graphics&, float startX, float endX, float y,
                      juce::Colour, bool above);
        void drawArticulation (juce::Graphics&, const juce::ValueTree&,
                               juce::Rectangle<float> head, bool stemUp,
                               juce::Colour);
        void drawRest (juce::Graphics&, const notation::RhythmicFragment&,
                       notation::Clef, int voice = 0, int voiceCount = 1);
        void rebuildEngravingMarks (double visibleEnd,
                                    const music::TimeSignatureMap& meterMap);
        const EngravingMark* engravingMarkFor (int sourceNoteIndex, double start) const;
        juce::Rectangle<float> noteHeadBoundsFor (const EngravingMark&) const;
        static float voiceOffsetX (int voice, int voiceCount) noexcept;
        void drawBeamGroups (juce::Graphics&);
        void drawTupletGroups (juce::Graphics&);
        void drawSlurGroups (juce::Graphics&);
        void drawScoreTexts (juce::Graphics&);
        void drawDynamicChanges (juce::Graphics&);
        void drawNote (juce::Graphics&, const juce::ValueTree&, int sourceNoteIndex);
        void updateAccessibleDescription();
        void removeSourceListener();
        void paste (bool inPlace);
        void chooseMusicXmlImport (bool mergeAtPlayhead);
        void chooseMusicXmlExport();
        void chooseScorePdfExport (bool openForPrinting);
        void showScorePageSetup();
        void applyImportedMusicXml (const musicxml::Document&, bool mergeAtPlayhead);
        music::TimeSignatureMap sourceMeterMap() const;
        music::KeySignatureMap sourceKeyMap() const;
        music::KeySignature keyAtQuarter (double sourceQuarter) const;
        void writeCurrentKeyAtPlayhead();
        void removeKeyAtPlayhead();
        void showCustomTupletDialog();
        void showScoreTextDialog();
        double projectQuarterForSourceQuarter (double sourceQuarter) const;
        static juce::String keyDescription (music::KeySignature);
        notation::Clef clefForNote (const juce::ValueTree&, int pitch,
                                    double sourceQuarter) const;

        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override
        { voiceAssignmentDirty = true; repaint(); }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override
        { voiceAssignmentDirty = true; repaint(); }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree& child, int) override;
        void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override
        { voiceAssignmentDirty = true; repaint(); }
        void valueTreeParentChanged (juce::ValueTree&) override
        { voiceAssignmentDirty = true; repaint(); }

        ProjectModel& model;
        juce::ValueTree clip, midiSource;
        juce::Array<juce::ValueTree> selection;
        std::vector<DragOrigin> dragOrigins;
        std::vector<ClipboardNote> clipboard;
        std::vector<EngravingMark> engravingMarks;
        std::vector<notation::BeamGroup> engravingBeamGroups;
        std::vector<notation::TupletGroup> engravingTupletGroups;
        std::vector<notation::SlurGroup> engravingSlurGroups;
        std::vector<notation::DynamicChange> engravingDynamicChanges;
        std::vector<int> engravingSourceVoices;
        std::array<int, 2> engravingStaffVoiceCounts { 0, 0 };
        bool voiceAssignmentDirty = true;
        std::size_t notationMapFingerprint = 0;
        std::unique_ptr<juce::FileChooser> fileChooser;
        scorepdf::Options scorePdfOptions;
        Drag drag = Drag::none;
        Tool tool = Tool::pencil;
        juce::ValueTree dragNote;
        juce::Point<float> dragAnchor;
        double dragAnchorQuarter = 0.0, dragOrigLength = 1.0;
        int dragAnchorPitch = 60;
        double gridDivisor = 4.0;
        bool snapOn = true;
        int keyRoot = 0, keyMode = 0;
        float pixelsPerQuarter = 92.0f;
        double viewStartQuarter = 0.0;
        double playheadQuarter = -1.0;
        bool loopOn = false;
        double loopStartQuarter = 0.0, loopEndQuarter = 0.0;

        static constexpr float rulerHeight = 32.0f;
        static constexpr float leftMargin = 76.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScoreEditor)
    };
}
