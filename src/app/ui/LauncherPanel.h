#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include "../model/ProjectModel.h"
#include "theme/Metrics.h"

namespace dishsoap
{
    // The DUMPSTER — the playable clip grid (track columns × scene rows), a
    // bottom-dock tab beside the mixer so the timeline stays visible while
    // jamming. Cells hold reusable clips (model-backed LauncherSlots); clicking
    // a loaded cell queues it to launch on the next quantum (bar/beat/instant),
    // scene buttons fire a whole row, and the engine feeds back playing/queued
    // state + loop position for the indicators.
    //
    // Layout: a toolbar (Capture, quantize, Stop all), a frozen track-header
    // strip, a frozen scene strip, and a scrolling grid of FIXED-width cells
    // (cells don't stretch to fill the panel).
    //
    // Creation: double-click an empty MIDI cell to create a fresh looping clip
    // (the host opens it in the piano roll); drop audio files from the browser
    // onto audio-column cells; drag timeline clips onto a specific cell.
    // Double-click a loaded MIDI cell to edit its notes.
    class LauncherPanel : public juce::Component,
                          private juce::ValueTree::Listener
    {
    public:
        explicit LauncherPanel (ProjectModel&);
        ~LauncherPanel() override;

        // Host wiring (MainComponent → engine/model).
        std::function<void (int trackIndex, int scene)> onLaunch;
        std::function<void (int trackIndex)>            onStopTrack;
        std::function<void()>                           onStopAll;
        std::function<void()>                           onCaptureToggle;
        std::function<void (int)>                       onQuantumChanged;   // 0 bar / 1 beat / 2 instant
        std::function<void (juce::String trackId, int scene)>              onCreateMidiSlot;
        std::function<void (juce::ValueTree slot)>                         onEditSlot;
        std::function<void (juce::File, juce::String trackId, int scene)>  onFileDroppedOnCell;
        std::function<void (juce::StringArray, juce::String trackId, int firstScene)>
            onExternalFilesDroppedOnCells;

        // Engine feedback, pushed each UI tick while visible.
        void updateFromEngine (const int* playingScenes, const int* queuedScenes,
                               const float* positions, int numTracks);

        void setCaptureArmed (bool on);

        // The cell under a SCREEN point, for targeting timeline-clip drops:
        // returns true and fills trackId/scene (only for kind-compatible cells).
        bool cellForScreen (juce::Point<int> screenPos, const juce::String& sourceType,
                            juce::String& trackIdOut, int& sceneOut) const;

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

        // Read-only composite value exposed by the accessibility handler. The
        // grid remains one keyboard-navigable control instead of creating
        // hundreds of heavyweight Component objects for paint-only cells.
        juce::String selectedCellAccessibilityText() const;

    private:
        struct Column { int trackIndex = 0; juce::String trackId, kind; };

        // Everything pressed here is at least a full-size target: a cell
        // launches, a column header stops its track, a scene button launches a
        // row. The grid paints them and works out presses from these sizes.
        static constexpr int kToolbarH = theme::metrics::toolbar;
        static constexpr int kHeaderH  = theme::metrics::control;
        static constexpr int kSceneW   = 56;
        static constexpr int kCellW    = 148;   // FIXED — cells never stretch
        static constexpr int kRowH     = 48;
        static constexpr int kMinRows  = 8;
        static_assert (kHeaderH >= theme::metrics::control && kRowH >= theme::metrics::control
                           && kSceneW >= theme::metrics::control,
                       "Dumpster cells, headers and scene buttons must be full-size press targets");

        void rebuild();
        juce::ValueTree slotAt (int col, int row) const;
        void showCellMenu (juce::ValueTree slot);
        // The toolbar's New clip, Edit and More act on the selected cell; this
        // enables whichever apply to it.
        void refreshCellButtons();
        void launchCell (int col, int row);
        void selectCellForAccessibility();
        void revealAndAnnounceSelection();

        // ── Inner views (frozen header / scene strip / scrolling grid) ────────
        struct GridView : public juce::Component,
                          public juce::DragAndDropTarget,
                          public juce::FileDragAndDropTarget
        {
            explicit GridView (LauncherPanel& p) : owner (p) { setWantsKeyboardFocus (false); }
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseDoubleClick (const juce::MouseEvent&) override;
            void mouseDrag (const juce::MouseEvent&) override;

            bool isInterestedInDragSource (const SourceDetails&) override;
            void itemDropped (const SourceDetails&) override;
            void itemDragMove (const SourceDetails&) override;
            void itemDragExit (const SourceDetails&) override;

            bool isInterestedInFileDrag (const juce::StringArray&) override;
            void fileDragEnter (const juce::StringArray&, int x, int y) override;
            void fileDragMove (const juce::StringArray&, int x, int y) override;
            void fileDragExit (const juce::StringArray&) override;
            void filesDropped (const juce::StringArray&, int x, int y) override;

            LauncherPanel& owner;
            juce::ValueTree pressSlot;      // may become a drag-out
            int hoverCol = -1, hoverRow = -1;   // external-drag hover cell
            int hoverFileCount = 0;
            bool hoverValid = false;
        };

        struct HeaderView : public juce::Component
        {
            explicit HeaderView (LauncherPanel& p) : owner (p) {}
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;   // stop squares
            LauncherPanel& owner;
        };

        struct SceneStrip : public juce::Component
        {
            explicit SceneStrip (LauncherPanel& p) : owner (p) {}
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;   // scene launch
            LauncherPanel& owner;
        };

        struct SyncViewport : public juce::Viewport
        {
            std::function<void()> onScroll;
            void visibleAreaChanged (const juce::Rectangle<int>&) override
            { if (onScroll) onScroll(); }
        };

        void valueTreeChildAdded   (juce::ValueTree& p, juce::ValueTree&) override;
        void valueTreeChildRemoved (juce::ValueTree& p, juce::ValueTree&, int) override;
        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;

        ProjectModel& model;
        std::vector<Column> columns;
        int numRows = kMinRows;

        // Engine feedback per COLUMN.
        std::vector<int>   playing, queued;
        std::vector<float> pos;

        // Keyboard cell selection.
        int selCol = -1, selRow = -1;

        bool  captureArmed = false;
        float pulse = 0.0f;

        // Toolbar controls.
        juce::TextButton captureButton { "Capture" };
        juce::TextButton stopAllButton { "Stop all" };
        juce::ComboBox   quantumBox;
        // What a double-click or a right-click on a cell does, as buttons.
        juce::TextButton newClipButton { "New clip" };
        juce::TextButton editCellButton { "Edit" };
        juce::TextButton cellMenuButton { "More" };

        GridView     grid   { *this };
        HeaderView   header { *this };
        SceneStrip   scenes { *this };
        SyncViewport viewport;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LauncherPanel)
    };
}
