#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>   // AudioThumbnail for row waveforms
#include "../settings/AppSettings.h"
#include "../model/BrowserSavedItems.h"
#include "SegmentedControl.h"
#include "ShellButton.h"

namespace dishsoap
{
    // Sound browser v1: pinned favourite folders + browse-any-folder, click a
    // file to audition it, drag a file onto the timeline to make a clip.
    //
    // One list, three kinds of row — favourites on top, then the current
    // folder's subfolders and audio files. Favourites persist in AppSettings.
    // Dragging a file row publishes "file:<path>", which TimelineView accepts.
    //
    // A search box filters the current folder by name; a low-rate timer watches
    // the folder so files dropped in (e.g. a fresh bounce) appear on their own.
    class BrowserPanel : public juce::Component,
                         private juce::ListBoxModel,
                         private juce::ChangeListener,   // AudioThumbnail load updates
                         private juce::Timer
    {
    public:
        BrowserPanel (AppSettings&, const juce::String& audioWildcards);

        void resized() override;
        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;   // empty-state hint over the list
        void lookAndFeelChanged() override;   // re-skin cached colours live

        std::function<void (juce::File)> onAudition;       // clicked an audio file
        std::function<void()>            onStopAudition;   // clicked it again
        std::function<void (float)>      onPreviewVolume;  // preview slider moved (0..1)
        std::function<void (juce::File)> onChopFile;       // row menu: chop into samples
        void goToSamplesFolder();   // stable library root from Settings > Folders
        void showFolder (const juce::File&);   // switch to Samples and list this folder

    private:
        void applyColours();

        struct RowItem
        {
            enum class Kind { favourite, upDir, folder, file, preset } kind;
            juce::File file;
            juce::StringArray tags;   // cached on the file/preset rows
            juce::String subPath;     // recursive mode: folder path relative to the root
            int depth = 0;            // tree indent level (0 = this folder's own children)
        };

        // Folders expanded inline, by full path. A set rather than a flag on
        // the row, because rows are rebuilt constantly and the expansion has to
        // survive a refresh, a search and a folder-watch tick.
        std::set<juce::String> expandedFolders;
        juce::Rectangle<float> twistyBounds (int depth, int h) const;
        void addFolderChildren (const juce::File& folder, int depth,
                                const std::function<bool (const juce::File&)>& matches);

        // Header metadata (duration / rate / channels / format), read lazily on
        // first paint and cached by path - opening a header is a few ms, and
        // only the ~20 visible rows ever pay it. The cache clears with the
        // folder, so a re-exported file re-reads.
        juce::String metaFor (const juce::File&);
        std::map<juce::String, juce::String> metaCache;
        juce::AudioFormatManager metaFormats;

        // Key detection is far too expensive to run for every row while a
        // folder lists, so it runs for the file you actually SELECT and shows
        // in a one-line detail strip under the list. Cached, since going back
        // to a file you already looked at should not re-analyse it.
        juce::Label detailLabel;
        std::map<juce::String, juce::String> keyCache;
        void showDetailFor (const juce::File&);

        // Tempo-synced audition. The host does the arithmetic (it knows the
        // project tempo); the browser just says whether the toggle is on.
        ShellTextButton syncButton { "Sync" };
        bool syncPreview = false;
    public:
        bool isTempoSyncedPreview() const { return syncPreview; }
    private:

        // Row waveforms. AudioThumbnail loads in the background and tells us to
        // repaint as it fills in, so scrolling a big folder never blocks - the
        // row simply has no waveform for a moment. Only rows that have actually
        // been PAINTED get a thumbnail, so a 1000-entry folder builds ~20 of
        // them rather than a thousand.
        juce::AudioThumbnail* thumbnailFor (const juce::File&);
        juce::AudioThumbnailCache thumbCache { 96 };
        std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbnails;
        bool showWaveforms = true;

        void showTagMenu (int row);   // the row's options: tags, collections, chop
        void promptNewTag (const juce::String& path);
        void rebuildTagFilter();      // repopulate the tag-filter dropdown

        // Named live queries and ordered manual file collections share one
        // compact Saved menu. Their versioned persistence model is independent
        // of this component so corrupt settings cannot destabilise the browser.
        void reloadSavedItems();
        void persistSavedItems();
        void showSavedMenu();
        void saveCurrentSearch();
        void createCollection (const juce::File& initialFile);
        void addFileToCollection (const juce::String& itemId, const juce::File&);
        void removeFileFromCollection (const juce::String& itemId, const juce::File&);
        void activateSavedItem (const juce::String& itemId);
        void renameSavedItem (const juce::String& itemId);
        void deleteSavedItem (const juce::String& itemId);
        void promptSavedName (const juce::String& title, const juce::String& initial,
                              std::function<void (juce::String)> completion);
        juce::String uniqueSavedName (juce::String requested,
                                      const juce::String& exceptId = {}) const;
        std::vector<browser::SavedItem> savedItems;
        juce::String activeCollectionId;

        static void drawTypeIcon (juce::Graphics&, juce::Rectangle<float>, RowItem::Kind, juce::Colour);
        // Where a row's own controls sit. The list paints its rows and works
        // out presses from these, so paint and click always agree.
        juce::Rectangle<float> playButtonBounds (int w, int h) const;      // audio row preview control
        juce::Rectangle<float> optionsButtonBounds (int w, int h, bool hasPlay) const;
        juce::Rectangle<float> twistyHitBounds (int depth, int h) const;   // triangle and folder icon

        // Two browsing modes share the panel: audio Samples and saved Presets.
        // Each remembers its own current folder so switching tabs is seamless.
        enum class Mode { samples, presets };
        void setMode (Mode);
        bool isListableFile (const juce::File&) const;   // matches the active mode

        void setFolder (juce::File);
        void refreshRows();
        void beginFolderScan (juce::File, bool recursive);
        void completeFolderScan (juce::File, bool recursive, std::uint64_t generation,
                                 juce::Array<juce::File> children,
                                 juce::Array<juce::File> files);
        void updatePinButton();

        // Folder watching: the directory mtime changes when an immediate child
        // is added or removed, without enumerating metadata on the UI thread.
        void changeListenerCallback (juce::ChangeBroadcaster*) override { list.repaint(); }
        void timerCallback() override;
        juce::int64 folderSignature() const;
        juce::int64 lastSignature = 0;

        // Directory metadata can block for seconds on cloud-backed, removable,
        // network or very large folders. Keep enumeration off the message
        // thread and cache the completed listing so filtering stays instant.
        juce::File scannedFolder;
        juce::File pendingScanFolder;
        juce::Array<juce::File> scannedChildren;
        juce::Array<juce::File> scannedFiles;
        bool scannedRecursive = false;
        bool pendingScanRecursive = false;
        std::uint64_t folderScanGeneration = 0;

        // ── ListBoxModel ──────────────────────────────────────────────────────
        int getNumRows() override   { return (int) rows.size(); }
        void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
        void listBoxItemClicked (int row, const juce::MouseEvent&) override;
        void selectedRowsChanged (int lastRowSelected) override;   // auto-play on select
        juce::var getDragSourceDescription (const juce::SparseSet<int>& selectedRows) override;

        AppSettings& settings;
        juce::StringArray audioExtensions;     // ".wav", ".aiff", …

        Mode mode = Mode::samples;
        juce::File modeFolder[2];               // remembered current folder per mode
        juce::File currentFolder;
        juce::String searchText;               // current filter (lower-cased compare)
        juce::String tagFilter;                // empty = all tags
        std::vector<RowItem> rows;
        int lastAuditionedRow = -1;
        int autoAuditionedRow = -1;            // row just started by Auto on this click
        int lastRowWidth = 0;                  // cached in paint, for play-button hit area

        juce::Label      folderLabel;
        ShellTextButton  homeButton { "Home" };
        ShellTextButton  pinButton { "Pin" };
        ShellTextButton  savedButton { "Saved" };
        ShellTextButton  subButton { "Sub" };    // include subfolders (recursive listing)
        ShellTextButton  autoButton { "Auto" };  // audition on select (arrow keys = flip through)
        juce::Label      previewCaption { {}, "Preview" };
        juce::Slider     volSlider;              // preview volume
        bool listRecursive = false;
        bool autoPlay      = false;
        SegmentedControl modeTabs { { "Samples", "Presets" } };
        juce::TextEditor searchBox;
        juce::ComboBox   tagFilterBox;
        juce::ListBox    list { "browser", this };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrowserPanel)
    };
}
