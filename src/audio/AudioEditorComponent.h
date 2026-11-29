#pragma once

#include "core/LinuxRealtime.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <functional>
#include <memory>
#include <atomic>
#include <vector>
#include "core/WaveEditor.h"
#include "BufferPlayer.h"
#include "EditHistory.h"
#include "AudioDocumentIO.h"
#include "../app/ui/ActionButton.h"
#include "../app/ui/StatusBanner.h"

namespace dishsoap
{
    // The whole Dish Soap Audio surface: responsive file/playback/process
    // navigation, file metadata, a large WaveEditor (zoom, scroll,
    // drag-selection), document tabs and a status bar. Each tab owns an
    // independent working buffer, history, cursor/selection and dirty state;
    // edits are destructive in memory and land on disk on Save / Save As.
    class AudioEditorComponent : public juce::Component,
                                 public juce::FileDragAndDropTarget,
                                 private juce::Timer
    {
    public:
        explicit AudioEditorComponent (bool enableAudioOutput = true);
        ~AudioEditorComponent() override;

        // Open `file` in a new tab, or focus it when it is already open. Used
        // by File > Open, drag-drop, the command line and a second instance
        // forwarding a file (the DAW's "send").
        void requestOpen (const juce::File& file);
        // Shared by the clipboard menu/shortcut and direct audio handoff callers.
        // Keeps this document's sample rate and inserts at its cursor/selection.
        bool pasteAudio (const juce::AudioBuffer<float>& audio, double sampleRate);

        bool hasUnsavedChanges() const;
        void confirmQuit (std::function<void()> quitNow);   // Save All / Don't Save / Cancel

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;
        bool keyPressed (const juce::KeyPress&) override;   // space = play/stop

        bool isInterestedInFileDrag (const juce::StringArray& files) override;
        void fileDragEnter (const juce::StringArray&, int, int) override;
        void fileDragExit (const juce::StringArray&) override;
        void filesDropped (const juce::StringArray& files, int, int) override;

    private:
        using EditOp = std::function<juce::AudioBuffer<float> (juce::AudioBuffer<float>, double)>;

        struct DocumentState
        {
            const juce::Uuid identity;
            juce::AudioBuffer<float> buffer;
            double sampleRate = 44100.0;
            juce::File file;
            audio_document::Encoding encoding;
            bool dirty = false;
            EditHistory history;
            double cursor01 = 0.0;
            double selectionA = 0.0, selectionB = 0.0;
            bool hasSelection = false;
            std::shared_ptr<const juce::AudioBuffer<float>> displayBuffer;
        };

        class DocumentTabBar final : public juce::TabbedButtonBar
        {
        public:
            DocumentTabBar() : juce::TabbedButtonBar (TabsAtTop) {}
            std::function<void (int)> onSelected;

            void currentTabChanged (int index, const juce::String&) override
            {
                if (onSelected != nullptr)
                    onSelected (index);
            }
        };

        void openFile (const juce::File&);
        DocumentState& doc();
        const DocumentState& doc() const;
        int findDocument (const DocumentState*, const juce::Uuid&) const;
        int findOpenFile (const juce::File&) const;
        bool isPlaceholder (const DocumentState&) const;
        void selectDocument (int index);
        void showActiveDocument();
        void refreshTabs();
        void closeActiveDocument();
        void closeDocumentNow (int index);
        void resetPlaybackUi();
        void togglePlay();          // selection (looped if Loop is lit) or from the cursor
        void timerCallback() override;   // feed the playhead overlay
        realtime::DeviceThreadKeeper audioThreadKeeper;

        // ── Editing ───────────────────────────────────────────────────────────
        bool applyOp (const juce::String& name, EditOp op, bool heavy = false);
        EditOp selectionAware (EditOp fn);        // apply inside the selection only
        bool selRange (int& a, int& len) const;   // selection in samples
        void showEditMenu();
        void showNoiseMenu();
        void showBatchProcessing();
        void setSpectralView (bool enabled);
        void requestSpectrogramRender();
        void acceptSpectrogramRender (int generation, juce::Image image,
                                      double viewStart, double viewEnd);
        void previewProcessed (EditOp op);        // process + audition, no bake
        void doUndo();
        void doRedo();
        void afterBufferChange();                 // wave refresh + dirty + info
        void openInteractive();
        bool saveTo (const DocumentState&, const juce::File&, const audio_document::Encoding&);
        bool saveDocument (int index);
        void save();                    // retain encoding or require an explicit Save As
        void saveAsInteractive (std::function<void()> onSaved = {});
        void saveAllAndQuit (std::function<void()> quitNow);
        void setDirty (bool);
        void refreshWindowTitle();
        void refreshInfo();
        void updateActionState();
        int toolbarHeight() const noexcept;
        void setStatus (const juce::String&, StatusBanner::Tone = StatusBanner::Tone::neutral);

        juce::AudioFormatManager formats;
        std::vector<std::unique_ptr<DocumentState>> documents;
        int activeDocument = 0;
        bool rebuildingTabs = false;

        DocumentTabBar tabs;
        WaveEditor       wave;
        BufferPlayer     player;
        ActionButton openBtn { "Open" }, closeBtn { "Close", ActionRole::quiet };
        ActionButton saveBtn { "Save", ActionRole::primary };
        ActionButton saveAsBtn { "Save As", ActionRole::quiet };
        ActionButton playBtn { "Play", ActionRole::primary }, loopBtn { "Loop" };
        ActionButton spectralBtn { "Spectral" };
        ActionButton editBtn { "Edit" }, noiseBtn { "Noise" }, batchBtn { "Batch" };
        ActionButton undoBtn { "Undo", ActionRole::quiet }, redoBtn { "Redo", ActionRole::quiet };
        juce::Label      info;
        StatusBanner     status;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::ThreadPool spectrogramPool { 1 };
        std::atomic<int> spectrogramGeneration { 0 };
        bool fileDragActive = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEditorComponent)
    };
}
