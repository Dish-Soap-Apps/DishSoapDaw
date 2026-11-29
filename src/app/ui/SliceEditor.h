#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../io/AudioSlicer.h"
#include "ActionButton.h"

#include <functional>
#include <memory>
#include <vector>

namespace dishsoap
{
    // The waveform of the audio being chopped, with its cut points. Click a
    // slice to select and hear it, double-click to add a cut, drag a cut to
    // move it, right-click a cut to remove it. Keyboard: Left/Right select a
    // slice, Space plays it, S splits it in half, Delete joins it to the slice
    // before, Ctrl+Left/Right nudges its start by 10 ms (with Shift, 1 ms).
    // Zoom: Ctrl+wheel or pinch around the pointer, + and - keys, 0 shows it
    // all, Z fits the selected slice; the wheel scrolls while zoomed in.
    class SliceWaveform : public juce::Component
    {
    public:
        SliceWaveform (audio_slicer::SliceSet& slicesToEdit,
                       std::shared_ptr<const juce::AudioBuffer<float>> audioToShow,
                       double sampleRate);

        std::function<void (int)> onSliceChosen;          // clicked / keyboard play
        std::function<void()> onCutsChanged;              // any add, move or remove
        std::function<double (double)> snap;              // seconds -> snapped seconds

        int getSelectedSlice() const noexcept { return selected; }
        void setSelectedSlice (int index, bool announce = false);
        void slicesReplaced();                            // after the cut set changed outside

        // The stretch of the audio on screen, in seconds.
        juce::Range<double> getVisibleRange() const noexcept;
        bool isZoomed() const noexcept;
        void setVisibleRange (juce::Range<double>);       // kept inside the audio, down to ~1 sample/pixel
        void zoomBy (double factor, double anchorSeconds); // factor < 1 zooms in, keeping the anchor still
        void zoomIn();
        void zoomOut();
        void zoomToFit();
        void zoomToSlice (int index);
        bool zoomKey (const juce::KeyPress&);             // + - 0 Z; true if it was one
        std::function<void()> onViewChanged;
        // While on, a press on the waveform adds a cut there and a press on a
        // cut (without dragging it) removes it: what a double-click and a
        // right-click do, for hands without a second button.
        void setEditCuts (bool on) noexcept   { editCuts = on; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        juce::Rectangle<float> waveArea() const;
        float timeToX (double seconds) const;
        double xToTime (float x) const;
        int cutAt (float x) const;                        // cut within a few pixels, or -1
        void addCutAt (double seconds);
        void removeCut (int cutIndex);
        void changed();
        double minimumVisibleSeconds() const;
        double zoomAnchor() const;                        // the selected slice's middle, if on screen
        void ensureVisible (int sliceIndex);
        void findPeaks (double fromSeconds, double toSeconds, float& low, float& high) const;

        audio_slicer::SliceSet& slices;
        std::shared_ptr<const juce::AudioBuffer<float>> audio;
        double rate = 44100.0;
        std::vector<float> peakMin, peakMax;              // fixed-resolution overview
        double samplesPerBin = 1.0;
        double viewStart = 0.0, viewLength = 0.0;         // 0 length: the whole audio
        int selected = 0;
        int draggingCut = -1, hoverCut = -1;
        bool dragMoved = false;
        bool editCuts = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SliceWaveform)
    };

    // "Chop to samples": cut one piece of audio (an audio clip as it sounds
    // on the timeline, or an audio file) into slices, hear each one, save
    // them as numbered WAV files and send them to the bundled DrumMachine,
    // one slice per pad.
    class SliceEditor : public juce::Component,
                        private juce::ScrollBar::Listener,
                        private juce::Timer
    {
    public:
        struct Source
        {
            std::shared_ptr<const juce::AudioBuffer<float>> audio;
            double sampleRate = 44100.0;
            juce::String name;
            // Musical time for grid and bar cuts: beats from the start of the
            // audio to seconds. A clip passes the project's tempo map; a file
            // leaves this empty and uses the editable BPM below.
            std::function<double (double)> secondsAtBeat;
            double bpm = 120.0;
            double beatsPerBar = 4.0;
            juce::File saveFolder;                        // suggested; the user can change it
            juce::File samplesFolder;                     // root for the default folder
        };

        struct DrumMachineTarget
        {
            juce::String trackId;                         // empty: a new DrumMachine track
            juce::String label;
        };

        struct SendRequest
        {
            juce::String trackId;                         // empty: a new DrumMachine track
            bool addMidiClip = true;
            bool emptyOtherPads = false;
            juce::String name;
            juce::StringArray sliceNames;                 // at most 16, pad order
            std::vector<juce::AudioBuffer<float>> slices;
            std::vector<std::pair<double, double>> ranges;   // start, length (seconds) of each
            double sampleRate = 44100.0;
            double lengthSeconds = 0.0;                   // the whole audio
        };

        enum class FindMode { transients = 1, noteGrid, bars, equalParts };

        explicit SliceEditor (Source);
        ~SliceEditor() override;

        std::function<void (juce::AudioBuffer<float>, double)> onAudition;
        std::function<void()> onStopAudition;
        std::function<void (const juce::File& folder, const juce::Array<juce::File>& files)> onSaved;
        std::function<juce::String (SendRequest)> onSendToDrumMachine;   // returns what happened
        std::function<std::vector<DrumMachineTarget>()> drumMachineTargets;

        // Rebuild the DrumMachine choice (tracks come and go while open).
        void refreshTargets();

        // Give the waveform the keys (slice selection, zoom); the host calls
        // this once the window is on screen. Tries again for a moment while
        // a closing progress window still holds the focus.
        void focusWaveform();

        // Exposed for the host and tests.
        const audio_slicer::SliceSet& getSlices() const noexcept { return slices; }
        void findSlices (FindMode, double amount);       // amount: sensitivity 0..1, beats, bars or parts
        juce::String getStatusText() const { return status.getText(); }
        SendRequest makeSendRequest() const;
        std::vector<juce::AudioBuffer<float>> renderAll() const;
        juce::String sliceName (int index) const;

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
        void updateScrollBar();
        void keysToWaveform (juce::Component& clicked);
        void tryFocusWaveform();
        void timerCallback() override;
        void modeChanged();
        void applyFind();
        double findAmount() const;
        void playSlice (int index);
        void saveSlices();
        void writeSlices (juce::File folder, juce::String name);
        void chooseFolder();
        void sendToDrumMachine();
        void updateFolderLabel();
        void updateInfo();
        void setStatus (const juce::String&, bool warning = false);
        std::function<double (double)> beatClock() const;

        Source source;
        audio_slicer::SliceSet slices;
        juce::File saveFolder;
        bool folderChosen = false;
        std::vector<DrumMachineTarget> targets;
        int focusTries = 0;

        juce::Label info, hint, status, findLabel, nameLabel, folderLabel, drumLabel, bpmLabel;
        SliceWaveform waveform;
        juce::ScrollBar scrollBar { false };
        ActionButton zoomOutButton { juce::String::fromUTF8 ("\xE2\x88\x92") };
        ActionButton zoomInButton { "+" };
        ActionButton fitButton { "Show all" };
        juce::TextButton editCutsButton { "Edit cuts" };
        juce::ComboBox modeBox, amountBox, targetBox;
        juce::Slider amountSlider, bpmSlider;
        juce::ToggleButton snapToggle { "Snap cuts to zero crossings" };
        juce::ToggleButton fadeToggle { "Short fades at the edges" };
        juce::ToggleButton clipToggle { "Add a MIDI clip that plays them" };
        juce::ToggleButton emptyToggle { "Empty the other pads" };
        juce::TextEditor nameEditor;
        ActionButton changeFolderButton { juce::String::fromUTF8 ("Change\xE2\x80\xA6") };
        ActionButton saveButton { "Save slices", ActionRole::primary };
        ActionButton sendButton { "Send to DrumMachine", ActionRole::primary };
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SliceEditor)
    };
}
