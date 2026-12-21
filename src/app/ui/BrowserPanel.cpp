#include "BrowserPanel.h"
#include "EmptyState.h"
#include "../model/FuzzyMatch.h"
#include "../../shared/core/AudioEditOps.h"
#include "dsp/KeyDetect.h"
#include "theme/Tokens.h"
#include "TextFit.h"

#include <algorithm>
#include <thread>

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;

    // Saved's label while a collection is open.
    static String savedActiveLabel()
    {
        return "Saved " + String::fromUTF8 ("\xe2\x80\xa2");
    }

    BrowserPanel::BrowserPanel (AppSettings& st, const String& audioWildcards)
        : settings (st)
    {
        // "*.wav;*.aiff;…" → [".wav", ".aiff", …] for fast row filtering.
        for (auto pattern : StringArray::fromTokens (audioWildcards, ";", {}))
            audioExtensions.add (pattern.removeCharacters ("*").toLowerCase());

        addAndMakeVisible (folderLabel);
        folderLabel.setFont (theme::type::heading());
        folderLabel.setMinimumHorizontalScale (0.7f);

        addAndMakeVisible (pinButton);
        pinButton.onClick = [this]
        {
            const bool pinned = settings.getFavoriteFolders()
                                    .contains (currentFolder.getFullPathName());
            if (pinned) settings.removeFavoriteFolder (currentFolder);
            else        settings.addFavoriteFolder (currentFolder);
            refreshRows();
        };

        addAndMakeVisible (homeButton);
        homeButton.setTooltip ("Return to the default samples folder from Settings > Folders");
        homeButton.onClick = [this] { goToSamplesFolder(); };

        reloadSavedItems();
        addAndMakeVisible (savedButton);
        savedButton.setTooltip ("Recall or manage saved searches and file collections");
        savedButton.onClick = [this] { showSavedMenu(); };

        // Samples browse from the last folder; presets from the user preset root.
        modeFolder[(int) Mode::samples] = settings.getLastBrowseFolder();
        modeFolder[(int) Mode::presets] = File::getSpecialLocation (File::userDocumentsDirectory)
                                              .getChildFile ("Dish Soap").getChildFile ("Presets");
        modeFolder[(int) Mode::presets].createDirectory();   // so it's browsable when empty

        addAndMakeVisible (modeTabs);
        modeTabs.onChange = [this] (int i) { setMode (i == 0 ? Mode::samples : Mode::presets); };

        addAndMakeVisible (detailLabel);
        detailLabel.setFont (theme::type::caption());
        detailLabel.setColour (juce::Label::textColourId, c::dim);
        detailLabel.setInterceptsMouseClicks (false, false);

        addAndMakeVisible (searchBox);
        searchBox.setFont (theme::type::ui (13.0f));
        searchBox.setIndents (10, 0);
        searchBox.setJustification (Justification::centredLeft);
        searchBox.setTextToShowWhenEmpty ("Search this view...", c::dim);
        searchBox.setTooltip ("Filter the current browser view by file name");
        searchBox.onTextChange = [this]
        {
            searchText = searchBox.getText().trim();
            refreshRows();
        };

        addAndMakeVisible (tagFilterBox);
        tagFilterBox.setTooltip ("Show only files with a tag (tag a file from the button at the end of its row)");
        tagFilterBox.onChange = [this]
        {
            tagFilter = (tagFilterBox.getSelectedId() <= 1) ? String()
                                                            : tagFilterBox.getText();
            refreshRows();
        };
        rebuildTagFilter();

        metaFormats.registerBasicFormats();

        // Recursive listing: pull every sample under this folder into one flat
        // list. Capped (see refreshRows) so a filesystem root cannot hang us.
        addAndMakeVisible (subButton);
        subButton.setClickingTogglesState (true);
        subButton.setTooltip ("Include subfolders in the list");
        subButton.onClick = [this]
        {
            listRecursive = subButton.getToggleState();
            refreshRows();
        };

        // Auto-play on select: with it on, the arrow keys become the fastest
        // sample-flipping tool in the app.
        addAndMakeVisible (syncButton);
        syncButton.setClickingTogglesState (true);
        syncButton.setTooltip ("Audition loops at the project tempo. This REPITCHES the preview "
                               "(tape speed) rather than stretching it - fast, honest, and "
                               "only applied when the file's tempo is clear from its length.");
        syncButton.onClick = [this] { syncPreview = syncButton.getToggleState(); };

        addAndMakeVisible (autoButton);
        autoButton.setClickingTogglesState (true);
        autoButton.setTooltip ("Audition automatically as the selection moves (arrow keys flip through)");
        autoButton.onClick = [this] { autoPlay = autoButton.getToggleState(); };

        addAndMakeVisible (volSlider);
        volSlider.setSliderStyle (Slider::LinearHorizontal);
        volSlider.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        volSlider.setRange (0.0, 1.0);
        volSlider.setValue (0.5, dontSendNotification);
        volSlider.setTooltip ("Preview volume");
        volSlider.setTitle ("Preview volume");

        addAndMakeVisible (previewCaption);
        previewCaption.setFont (theme::type::ui (12.0f));
        previewCaption.setBorderSize ({});
        previewCaption.setInterceptsMouseClicks (false, false);
        volSlider.onValueChange = [this]
        {
            if (onPreviewVolume) onPreviewVolume ((float) volSlider.getValue());
        };

        addAndMakeVisible (list);
        // Two text lines per sample row (name over metadata), in a row tall
        // enough to press and to carry full-size play and options buttons.
        list.setRowHeight (theme::metrics::row);
        list.getViewport()->setScrollBarThickness (14);

        applyColours();
        setFolder (modeFolder[(int) mode]);

        // Watch the folder so files added outside the app (a bounce, a download)
        // turn up without the user re-navigating. A poll is plenty here and
        // avoids a per-platform filesystem watcher.
        startTimer (1500);
    }

    void BrowserPanel::applyColours()
    {
        folderLabel.setColour (Label::textColourId, c::text);
        previewCaption.setColour (Label::textColourId, c::dim);
        list       .setColour (ListBox::backgroundColourId, c::surface);
        searchBox.setColour (TextEditor::backgroundColourId, c::surface3);
        searchBox.setColour (TextEditor::textColourId,       c::text);
        searchBox.setColour (TextEditor::outlineColourId,    c::line);
        searchBox.applyColourToAllText (c::text);
    }

    void BrowserPanel::lookAndFeelChanged()
    {
        applyColours();
    }

    void BrowserPanel::setMode (Mode m)
    {
        if (m == mode)
            return;
        modeFolder[(int) mode] = currentFolder;   // remember where we were
        mode = m;
        modeTabs.setSelected ((int) m);
        setFolder (modeFolder[(int) m]);
    }

    void BrowserPanel::goToSamplesFolder()
    {
        modeFolder[(int) Mode::samples] = settings.getSamplesFolder();
        if (mode != Mode::samples)
            setMode (Mode::samples);
        else
            setFolder (modeFolder[(int) Mode::samples]);
    }

    void BrowserPanel::showFolder (const File& folder)
    {
        if (! folder.isDirectory())
            return;
        modeFolder[(int) Mode::samples] = folder;
        if (mode != Mode::samples)
            setMode (Mode::samples);
        else
            setFolder (folder);
    }

    bool BrowserPanel::isListableFile (const File& f) const
    {
        return mode == Mode::presets
                 ? f.hasFileExtension ("dishsoappreset")
                 : audioExtensions.contains (f.getFileExtension().toLowerCase());
    }

    void BrowserPanel::setFolder (File folder)
    {
        if (! folder.isDirectory())
            return;
        activeCollectionId.clear();
        savedButton.setButtonText ("Saved");
        currentFolder = folder;
        modeFolder[(int) mode] = folder;
        ++folderScanGeneration;   // invalidate a listing still arriving from the previous folder
        scannedFolder = File();
        pendingScanFolder = File();
        scannedChildren.clear();
        scannedFiles.clear();
        metaCache.clear();   // fresh folder, fresh header reads
        thumbnails.clear();  // and fresh waveforms; the cache keeps the decoded peaks
        if (mode == Mode::samples)
            settings.setLastBrowseFolder (folder);   // only the sample path persists
        folderLabel.setText (folder.getFileName(), dontSendNotification);

        // Search is per-folder: clear it on navigation (no re-entrant refresh).
        searchText.clear();
        searchBox.setText ({}, false);

        refreshRows();
        lastSignature = folderSignature();   // baseline so the watcher won't double-refresh
    }

    juce::int64 BrowserPanel::folderSignature() const
    {
        // Adding/removing an immediate child updates the directory mtime. Do
        // not count children here: metadata enumeration can block the message
        // thread on cloud-backed, network and very large folders.
        return currentFolder.getLastModificationTime().toMilliseconds();
    }

    void BrowserPanel::timerCallback()
    {
        if (const auto sig = folderSignature(); sig != lastSignature)
        {
            lastSignature = sig;
            scannedFolder = File();   // force a fresh directory scan
            refreshRows();
        }
    }

    void BrowserPanel::updatePinButton()
    {
        const bool pinned = settings.getFavoriteFolders()
                                .contains (currentFolder.getFullPathName());
        pinButton.setButtonText (pinned ? "Unpin" : "Pin");
    }

    void BrowserPanel::reloadSavedItems()
    {
        savedItems = browser::deserialise (settings.getBrowserSavedItemsXml());
        if (browser::findById (savedItems, activeCollectionId) == nullptr)
            activeCollectionId.clear();
    }

    void BrowserPanel::persistSavedItems()
    {
        settings.setBrowserSavedItemsXml (browser::serialise (savedItems));
        savedButton.setButtonText (activeCollectionId.isEmpty()
                                       ? "Saved" : savedActiveLabel());
    }

    String BrowserPanel::uniqueSavedName (String requested, const String& exceptId) const
    {
        requested = browser::bounded (std::move (requested), 64);
        if (requested.isEmpty()) requested = "Untitled";
        auto used = [this, &exceptId] (const String& candidate)
        {
            for (const auto& item : savedItems)
                if (item.id != exceptId && item.name.equalsIgnoreCase (candidate))
                    return true;
            return false;
        };
        if (! used (requested)) return requested;
        for (int suffix = 2; suffix < 1000; ++suffix)
        {
            const auto suffixText = " " + String (suffix);
            const auto candidate = requested.substring (0, 64 - suffixText.length()) + suffixText;
            if (! used (candidate)) return candidate;
        }
        return requested.substring (0, 56) + " " + Uuid().toString().substring (0, 7);
    }

    void BrowserPanel::promptSavedName (const String& title, const String& initial,
                                        std::function<void (String)> completion)
    {
        auto* window = new AlertWindow (title, {}, MessageBoxIconType::NoIcon);
        window->addTextEditor ("name", initial, "Name");
        window->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        Component::SafePointer<BrowserPanel> safe (this);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe, window, onComplete = std::move (completion)] (int result) mutable
            {
                if (result == 1 && safe != nullptr && onComplete)
                {
                    const auto name = window->getTextEditorContents ("name").trim();
                    if (name.isNotEmpty()) onComplete (name);
                }
            }), true);
    }

    void BrowserPanel::saveCurrentSearch()
    {
        if (activeCollectionId.isNotEmpty() || ! currentFolder.isDirectory())
            return;
        if ((int) savedItems.size() >= browser::maximumSavedItems)
        {
            detailLabel.setText ("Saved-item limit reached", dontSendNotification);
            return;
        }
        promptSavedName ("Save smart search", searchText.isNotEmpty() ? searchText
                                                                      : currentFolder.getFileName(),
            [this] (String name)
            {
                browser::SavedItem item;
                item.id = Uuid().toString();
                item.name = uniqueSavedName (std::move (name));
                item.kind = browser::SavedKind::smartSearch;
                item.mode = (int) mode;
                item.folder = currentFolder.getFullPathName();
                item.query = searchText;
                item.tag = tagFilter;
                item.recursive = listRecursive;
                savedItems.push_back (std::move (item));
                persistSavedItems();
            });
    }

    void BrowserPanel::createCollection (const File& initialFile)
    {
        if ((int) savedItems.size() >= browser::maximumSavedItems)
        {
            detailLabel.setText ("Saved-item limit reached", dontSendNotification);
            return;
        }
        promptSavedName ("New collection", initialFile.existsAsFile()
                                               ? initialFile.getFileNameWithoutExtension()
                                               : "Collection",
            [this, initialFile] (String name)
            {
                browser::SavedItem item;
                item.id = Uuid().toString();
                item.name = uniqueSavedName (std::move (name));
                item.kind = browser::SavedKind::collection;
                item.mode = (int) mode;
                if (initialFile.existsAsFile() && isListableFile (initialFile))
                    item.files.add (initialFile.getFullPathName());
                const auto id = item.id;
                savedItems.push_back (std::move (item));
                persistSavedItems();
                activateSavedItem (id);
            });
    }

    void BrowserPanel::addFileToCollection (const String& itemId, const File& file)
    {
        if (! file.existsAsFile() || ! isListableFile (file)) return;
        if (auto* item = browser::findById (savedItems, itemId);
            item != nullptr && item->kind == browser::SavedKind::collection
                && item->mode == (int) mode)
        {
            item->files.addIfNotAlreadyThere (file.getFullPathName());
            while (item->files.size() > browser::maximumCollectionFiles)
                item->files.remove (item->files.size() - 1);
            persistSavedItems();
            if (activeCollectionId == itemId) refreshRows();
            detailLabel.setText ("Added to " + item->name, dontSendNotification);
        }
    }

    void BrowserPanel::removeFileFromCollection (const String& itemId, const File& file)
    {
        if (auto* item = browser::findById (savedItems, itemId);
            item != nullptr && item->kind == browser::SavedKind::collection)
        {
            item->files.removeString (file.getFullPathName());
            persistSavedItems();
            if (activeCollectionId == itemId) refreshRows();
        }
    }

    void BrowserPanel::activateSavedItem (const String& itemId)
    {
        const auto* saved = browser::findById (savedItems, itemId);
        if (saved == nullptr) return;
        const auto wantedMode = saved->mode == 1 ? Mode::presets : Mode::samples;
        if (mode != wantedMode) setMode (wantedMode);

        if (saved->kind == browser::SavedKind::collection)
        {
            activeCollectionId = saved->id;
            searchText.clear();
            searchBox.setText ({}, false);
            tagFilter.clear();
            rebuildTagFilter();
            listRecursive = false;
            subButton.setToggleState (false, dontSendNotification);
            refreshRows();
            return;
        }

        const File folder (saved->folder);
        if (! folder.isDirectory())
        {
            detailLabel.setText ("Saved search folder is unavailable", dontSendNotification);
            return;
        }
        setFolder (folder);
        listRecursive = saved->recursive;
        subButton.setToggleState (listRecursive, dontSendNotification);
        searchText = saved->query;
        searchBox.setText (searchText, false);
        tagFilter = saved->tag;
        rebuildTagFilter();
        refreshRows();
    }

    void BrowserPanel::renameSavedItem (const String& itemId)
    {
        const auto* item = browser::findById (savedItems, itemId);
        if (item == nullptr) return;
        promptSavedName ("Rename saved item", item->name,
            [this, itemId] (String name)
            {
                if (auto* saved = browser::findById (savedItems, itemId))
                {
                    saved->name = uniqueSavedName (std::move (name), itemId);
                    persistSavedItems();
                    if (activeCollectionId == itemId) refreshRows();
                }
            });
    }

    void BrowserPanel::deleteSavedItem (const String& itemId)
    {
        savedItems.erase (std::remove_if (savedItems.begin(), savedItems.end(),
                           [&itemId] (const auto& item) { return item.id == itemId; }),
                          savedItems.end());
        if (activeCollectionId == itemId) activeCollectionId.clear();
        persistSavedItems();
        refreshRows();
    }

    void BrowserPanel::showSavedMenu()
    {
        reloadSavedItems();
        File selectedFile;
        if (const auto row = list.getSelectedRow(); row >= 0 && row < (int) rows.size())
        {
            const auto& selected = rows[(size_t) row];
            if (selected.kind == RowItem::Kind::file || selected.kind == RowItem::Kind::preset)
                selectedFile = selected.file;
        }

        PopupMenu menu, searches, collections, addTo, rename, remove;
        menu.addItem (1, "Save current search...", activeCollectionId.isEmpty());
        menu.addItem (2, "New collection...", selectedFile.existsAsFile());
        menu.addSeparator();

        std::map<int, String> recallIds, addIds, renameIds, deleteIds;
        int recallId = 100, addId = 1000, renameId = 2000, deleteId = 3000;
        for (const auto& item : savedItems)
        {
            auto& destination = item.kind == browser::SavedKind::smartSearch
                ? searches : collections;
            destination.addItem (recallId, item.name, true, item.id == activeCollectionId);
            recallIds[recallId++] = item.id;
            if (item.kind == browser::SavedKind::collection && item.mode == (int) mode)
            {
                addTo.addItem (addId, item.name);
                addIds[addId++] = item.id;
            }
            rename.addItem (renameId, item.name);
            renameIds[renameId++] = item.id;
            remove.addItem (deleteId, item.name);
            deleteIds[deleteId++] = item.id;
        }
        menu.addSubMenu ("Smart searches", searches, searches.getNumItems() > 0);
        menu.addSubMenu ("Collections", collections, collections.getNumItems() > 0);
        menu.addSubMenu ("Add selected to collection", addTo,
                         selectedFile.existsAsFile() && addTo.getNumItems() > 0);
        menu.addSeparator();
        menu.addSubMenu ("Rename", rename, rename.getNumItems() > 0);
        menu.addSubMenu ("Delete", remove, remove.getNumItems() > 0);

        Component::SafePointer<BrowserPanel> safe (this);
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&savedButton),
            [safe, selectedFile, recallIds, addIds, renameIds, deleteIds] (int result)
            {
                if (safe == nullptr || result == 0) return;
                if (result == 1) { safe->saveCurrentSearch(); return; }
                if (result == 2) { safe->createCollection (selectedFile); return; }
                if (const auto recallFound = recallIds.find (result);
                    recallFound != recallIds.end())
                    safe->activateSavedItem (recallFound->second);
                else if (const auto addFound = addIds.find (result); addFound != addIds.end())
                    safe->addFileToCollection (addFound->second, selectedFile);
                else if (const auto renameFound = renameIds.find (result);
                         renameFound != renameIds.end())
                    safe->renameSavedItem (renameFound->second);
                else if (const auto deleteFound = deleteIds.find (result);
                         deleteFound != deleteIds.end())
                    safe->deleteSavedItem (deleteFound->second);
            });
    }

    void BrowserPanel::refreshRows()
    {
        rows.clear();
        lastAuditionedRow = -1;

        // Fuzzy rather than substring: "kck" should find kick_01.wav, and
        // half-remembering how a sample was spelled should not cost you the
        // search.
        const auto matches = [this] (const File& f)
        {
            return searchText.isEmpty()
                || search::fuzzyMatches (searchText, f.getFileName());
        };

        // Manual collections are ordered path lists, not folders. Missing or
        // wrong-mode files stay persisted but disappear from this live view so
        // a disconnected drive cannot turn the browser into invalid rows.
        if (const auto* collection = browser::findById (savedItems, activeCollectionId);
            collection != nullptr && collection->kind == browser::SavedKind::collection)
        {
            const auto fileKind = mode == Mode::presets ? RowItem::Kind::preset
                                                        : RowItem::Kind::file;
            for (const auto& path : collection->files)
            {
                File file (path);
                if (! file.existsAsFile() || ! isListableFile (file) || ! matches (file))
                    continue;
                const auto tags = settings.getFileTags (path);
                if (tagFilter.isNotEmpty() && ! tags.contains (tagFilter))
                    continue;
                rows.push_back ({ fileKind, file, tags, file.getParentDirectory().getFileName() });
            }
            folderLabel.setText ("Collection: " + collection->name, dontSendNotification);
            savedButton.setButtonText (savedActiveLabel());
            pinButton.setEnabled (false);
            subButton.setEnabled (false);
            updatePinButton();
            list.updateContent();
            list.deselectAllRows();
            repaint();
            return;
        }
        if (activeCollectionId.isNotEmpty())
        {
            activeCollectionId.clear();
            savedButton.setButtonText ("Saved");
        }
        pinButton.setEnabled (true);
        subButton.setEnabled (true);

        // Tag filter active → flat, cross-library results: every tagged file
        // carrying this tag (mode-appropriate), wherever it lives.
        if (tagFilter.isNotEmpty())
        {
            const auto fileKind = (mode == Mode::presets) ? RowItem::Kind::preset
                                                          : RowItem::Kind::file;
            for (const auto& path : settings.getFilesWithTag (tagFilter))
            {
                File f (path);
                if (f.existsAsFile() && isListableFile (f) && matches (f))
                    rows.push_back ({ fileKind, f, settings.getFileTags (path), {} });
            }
            folderLabel.setText ("Tag: " + tagFilter, dontSendNotification);
            updatePinButton();
            list.updateContent();
            list.deselectAllRows();
            repaint();
            return;
        }

        folderLabel.setText (currentFolder.getFileName(), dontSendNotification);

        if (mode == Mode::samples)   // favourites are sample folders
            for (auto path : settings.getFavoriteFolders())
                if (File f (path); f.isDirectory())
                    rows.push_back ({ RowItem::Kind::favourite, f, {}, {} });

        if (currentFolder.getParentDirectory() != currentFolder)
            rows.push_back ({ RowItem::Kind::upDir, currentFolder.getParentDirectory(), {}, {} });

        if (scannedFolder != currentFolder || scannedRecursive != listRecursive)
        {
            folderLabel.setText (currentFolder.getFileName() + " - Loading...",
                                 dontSendNotification);
            list.updateContent();
            list.deselectAllRows();
            repaint();
            beginFolderScan (currentFolder, listRecursive);
            return;
        }

        const auto& children = scannedChildren;

        // Filename search filters the folder's own entries (favourites and ".."
        // stay as navigation). In recursive mode the subfolders still list, so
        // you can dive in when the flat view gets too big.
        //
        // Expanded folders splice their own contents in underneath, indented -
        // so you can see two folders' worth of samples side by side without
        // losing your place by navigating into one of them.
        for (const auto& f : children)
            if (f.isDirectory() && matches (f))
            {
                rows.push_back ({ RowItem::Kind::folder, f, {}, {}, 0 });
                if (expandedFolders.count (f.getFullPathName()))
                    addFolderChildren (f, 1, matches);
            }

        const auto fileKind = (mode == Mode::presets) ? RowItem::Kind::preset
                                                       : RowItem::Kind::file;

        // Recursive mode gathers every matching file under the root instead of
        // this folder's own, capped so a filesystem root cannot hang the UI.
        // Each row remembers its subfolder so the meta line can say where the
        // identically-named kick actually lives.
        constexpr int kRecursiveCap = 1000;
        const auto& files = scannedFiles;

        int fileCount = 0;
        for (const auto& f : files)
        {
            if (f.isDirectory() || ! isListableFile (f) || ! matches (f))
                continue;
            auto tags = settings.getFileTags (f.getFullPathName());
            if (tagFilter.isNotEmpty() && ! tags.contains (tagFilter))
                continue;   // tag filter active and this file lacks it

            String sub;
            if (listRecursive)
            {
                sub = f.getParentDirectory().getRelativePathFrom (currentFolder);
                if (sub == ".") sub.clear();
            }
            rows.push_back ({ fileKind, f, tags, sub });
            if (++fileCount >= kRecursiveCap && listRecursive)
                break;   // capped - narrow with search or dive into a subfolder
        }

        updatePinButton();
        list.updateContent();
        list.deselectAllRows();
        repaint();
    }

    void BrowserPanel::beginFolderScan (File folder, bool recursive)
    {
        if (pendingScanFolder == folder && pendingScanRecursive == recursive)
            return;

        pendingScanFolder = folder;
        pendingScanRecursive = recursive;
        const auto generation = ++folderScanGeneration;
        const auto scanMode = mode;
        const auto extensions = audioExtensions;
        Component::SafePointer<BrowserPanel> safe (this);

        std::thread ([safe, folder, recursive, generation, scanMode, extensions]
        {
            auto children = folder.findChildFiles (
                File::findFilesAndDirectories | File::ignoreHiddenFiles, false);
            children.sort();

            Array<File> files;
            if (! recursive)
            {
                files = children;
            }
            else
            {
                constexpr int kRecursiveCap = 1000;
                for (const auto& entry : RangedDirectoryIterator (
                         folder, true, "*", File::findFiles | File::ignoreHiddenFiles))
                {
                    const auto file = entry.getFile();
                    const bool listable = scanMode == Mode::presets
                        ? file.hasFileExtension ("dishsoappreset")
                        : extensions.contains (file.getFileExtension().toLowerCase());
                    if (listable)
                    {
                        files.add (file);
                        if (files.size() >= kRecursiveCap)
                            break;
                    }
                }
                files.sort();
            }

            MessageManager::callAsync (
                [safe, folder, recursive, generation,
                 completedChildren = std::move (children),
                 completedFiles = std::move (files)] () mutable
                {
                    if (safe != nullptr)
                        safe->completeFolderScan (folder, recursive, generation,
                                                  std::move (completedChildren),
                                                  std::move (completedFiles));
                });
        }).detach();
    }

    void BrowserPanel::completeFolderScan (File folder, bool recursive,
                                           std::uint64_t generation,
                                           Array<File> children, Array<File> files)
    {
        if (generation != folderScanGeneration || folder != currentFolder
            || recursive != listRecursive)
            return;

        pendingScanFolder = File();
        scannedFolder = folder;
        scannedRecursive = recursive;
        scannedChildren = std::move (children);
        scannedFiles = std::move (files);
        refreshRows();
    }

    // Splice one expanded folder's contents into `rows`, indented. Recurses for
    // nested expansions, capped so a deep tree cannot build an endless list.
    void BrowserPanel::addFolderChildren (const File& folder, int depth,
                                          const std::function<bool (const File&)>& matches)
    {
        if (depth > 6)
            return;

        auto kids = folder.findChildFiles (File::findFilesAndDirectories | File::ignoreHiddenFiles, false);
        kids.sort();

        for (const auto& f : kids)
            if (f.isDirectory() && matches (f))
            {
                rows.push_back ({ RowItem::Kind::folder, f, {}, {}, depth });
                if (expandedFolders.count (f.getFullPathName()))
                    addFolderChildren (f, depth + 1, matches);
            }

        const auto fileKind = (mode == Mode::presets) ? RowItem::Kind::preset : RowItem::Kind::file;
        for (const auto& f : kids)
        {
            if (f.isDirectory() || ! isListableFile (f) || ! matches (f))
                continue;
            auto tags = settings.getFileTags (f.getFullPathName());
            if (tagFilter.isNotEmpty() && ! tags.contains (tagFilter))
                continue;
            rows.push_back ({ fileKind, f, tags, {}, depth });
        }
    }

    // Where the disclosure triangle paints.
    juce::Rectangle<float> BrowserPanel::twistyBounds (int depth, int h) const
    {
        return { 4.0f + (float) depth * 12.0f, 0.0f, 14.0f, (float) h };
    }

    // What a press has to land on to expand a folder in place: the triangle
    // and the folder icon beside it. The name still opens the folder.
    juce::Rectangle<float> BrowserPanel::twistyHitBounds (int depth, int h) const
    {
        return { (float) depth * 12.0f, 0.0f, 44.0f, (float) h };
    }

    // Draw a small vector glyph for the row kind into a square icon box.
    void BrowserPanel::drawTypeIcon (Graphics& g, Rectangle<float> b, RowItem::Kind kind,
                                     Colour colour)
    {
        using Kind = RowItem::Kind;
        b = b.reduced (b.getWidth() * 0.18f);
        g.setColour (colour);

        switch (kind)
        {
            case Kind::favourite:   // five-point star
            {
                Path star;
                const auto cx = b.getCentreX(), cy = b.getCentreY(), r = b.getWidth() * 0.5f;
                for (int i = 0; i < 5; ++i)
                {
                    const auto a = MathConstants<float>::pi * (-0.5f + (float) i * 0.8f);
                    const auto a2 = a + MathConstants<float>::pi * 0.4f;
                    (i == 0 ? star.startNewSubPath (cx + r * std::cos (a), cy + r * std::sin (a))
                            : star.lineTo (cx + r * std::cos (a), cy + r * std::sin (a)));
                    star.lineTo (cx + r * 0.4f * std::cos (a2), cy + r * 0.4f * std::sin (a2));
                }
                star.closeSubPath();
                g.fillPath (star);
                break;
            }
            case Kind::upDir:       // up arrow
            {
                Path a;
                a.addArrow ({ b.getCentreX(), b.getBottom(), b.getCentreX(), b.getY() },
                            1.4f, b.getWidth() * 0.7f, b.getHeight() * 0.45f);
                g.fillPath (a);
                break;
            }
            case Kind::folder:      // folder with a tab
            {
                auto body = b.withTrimmedTop (b.getHeight() * 0.22f);
                g.fillRoundedRectangle (body, 1.5f);
                g.fillRoundedRectangle (b.getX(), b.getY(), b.getWidth() * 0.45f,
                                        b.getHeight() * 0.4f, 1.0f);
                break;
            }
            case Kind::preset:      // three slider rows (a "settings" glyph)
            {
                for (int i = 0; i < 3; ++i)
                {
                    const auto y = b.getY() + b.getHeight() * (0.2f + 0.3f * (float) i);
                    g.fillRect (b.getX(), y, b.getWidth(), 1.6f);
                    g.fillEllipse (b.getX() + b.getWidth() * (0.2f + 0.3f * (float) i) - 2.0f,
                                   y - 1.5f, 4.0f, 4.0f);
                }
                break;
            }
            case Kind::file:        // waveform bars (audio)
            {
                static const float hts[] = { 0.35f, 0.7f, 1.0f, 0.55f, 0.8f };
                const auto n = (int) (sizeof (hts) / sizeof (float));
                const auto bw = b.getWidth() / (float) (n * 2 - 1);
                for (int i = 0; i < n; ++i)
                {
                    const auto bh = b.getHeight() * hts[i];
                    g.fillRoundedRectangle (b.getX() + (float) (i * 2) * bw,
                                            b.getCentreY() - bh * 0.5f, bw, bh, bw * 0.4f);
                }
                break;
            }
        }
    }

    void BrowserPanel::rebuildTagFilter()
    {
        const auto prev = tagFilter;
        tagFilterBox.clear (dontSendNotification);
        tagFilterBox.addItem ("All tags", 1);
        int id = 2, selId = 1;
        auto availableTags = settings.getAllTags();
        if (prev.isNotEmpty() && ! availableTags.contains (prev))
            availableTags.add (prev); // retain a saved query whose tag currently has no files
        for (const auto& t : availableTags)
        {
            tagFilterBox.addItem (t, id);
            if (t == prev) selId = id;
            ++id;
        }
        tagFilterBox.setSelectedId (selId, dontSendNotification);
        if (selId == 1) tagFilter.clear();
        resized();   // a longer tag may need the filter's own row
    }

    void BrowserPanel::showTagMenu (int row)
    {
        const auto path = rows[(size_t) row].file.getFullPathName();
        const auto name = rows[(size_t) row].file.getFileName();
        const auto current = settings.getFileTags (path);
        reloadSavedItems();

        PopupMenu menu;
        menu.addSectionHeader (name);
        if (mode == Mode::samples && onChopFile != nullptr)
        {
            menu.addItem (6, "Chop into samples...");
            menu.addSeparator();
        }
        std::map<int, String> idToTag;
        int id = 100;
        for (const auto& t : settings.getAllTags())
        {
            menu.addItem (id, t, true, current.contains (t));
            idToTag[id++] = t;
        }
        menu.addSeparator();
        menu.addItem (3, "Show waveforms in rows", true, showWaveforms);
        PopupMenu collectionMenu;
        std::map<int, String> idToCollection;
        int collectionId = 10000;
        for (const auto& item : savedItems)
            if (item.kind == browser::SavedKind::collection && item.mode == (int) mode)
            {
                collectionMenu.addItem (collectionId, item.name);
                idToCollection[collectionId++] = item.id;
            }
        menu.addItem (4, "New collection with this file...");
        menu.addSubMenu ("Add to collection", collectionMenu,
                         collectionMenu.getNumItems() > 0);
        if (const auto* active = browser::findById (savedItems, activeCollectionId);
            active != nullptr && active->kind == browser::SavedKind::collection)
            menu.addItem (5, "Remove from " + active->name);
        menu.addSeparator();
        menu.addItem (1, "New tag...");
        if (! current.isEmpty())
            menu.addItem (2, "Clear tags");

        menu.showMenuAsync (PopupMenu::Options(),
            [this, path, idToTag, idToCollection] (int result)
            {
                if (result == 0) return;
                if (result == 6) { if (onChopFile) onChopFile (File (path)); return; }
                if (result == 1) { promptNewTag (path); return; }
                if (result == 3) { showWaveforms = ! showWaveforms; list.repaint(); return; }
                if (result == 4) { createCollection (File (path)); return; }
                if (result == 5)
                {
                    removeFileFromCollection (activeCollectionId, File (path));
                    return;
                }
                if (const auto found = idToCollection.find (result);
                    found != idToCollection.end())
                {
                    addFileToCollection (found->second, File (path));
                    return;
                }

                auto tags = settings.getFileTags (path);
                if (result == 2)
                    tags.clear();
                else if (auto it = idToTag.find (result); it != idToTag.end())
                {
                    if (tags.contains (it->second)) tags.removeString (it->second);
                    else                            tags.add (it->second);
                }
                settings.setFileTags (path, tags);
                rebuildTagFilter();
                refreshRows();
            });
    }

    void BrowserPanel::promptNewTag (const String& path)
    {
        auto* aw = new AlertWindow ("New tag", "Tag for " + File (path).getFileName(),
                                    MessageBoxIconType::NoIcon);
        aw->addTextEditor ("tag", {});
        aw->addButton ("Add",    1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create (
            [this, aw, path] (int r)
            {
                if (r == 1)
                {
                    const auto tag = aw->getTextEditorContents ("tag").trim();
                    if (tag.isNotEmpty())
                    {
                        auto tags = settings.getFileTags (path);
                        tags.addIfNotAlreadyThere (tag);
                        settings.setFileTags (path, tags);
                        rebuildTagFilter();
                        refreshRows();
                    }
                }
            }), true);
    }

    juce::AudioThumbnail* BrowserPanel::thumbnailFor (const File& file)
    {
        const auto key = file.getFullPathName();
        if (auto it = thumbnails.find (key); it != thumbnails.end())
            return it->second.get();
        if (! file.existsAsFile())
            return nullptr;

        auto thumb = std::make_unique<AudioThumbnail> (256, metaFormats, thumbCache);
        thumb->addChangeListener (this);
        thumb->setSource (new FileInputSource (file));
        auto* ptr = thumb.get();
        thumbnails[key] = std::move (thumb);
        return ptr;
    }

    // "0:03  44k  st  WAV" - the four facts that decide whether a sample is
    // even a candidate, before you play it.
    String BrowserPanel::metaFor (const File& f)
    {
        const auto key = f.getFullPathName();
        if (auto it = metaCache.find (key); it != metaCache.end())
            return it->second;

        String meta;
        if (std::unique_ptr<AudioFormatReader> r { metaFormats.createReaderFor (f) })
        {
            const double secs = r->sampleRate > 0 ? (double) r->lengthInSamples / r->sampleRate : 0.0;
            const int    m    = (int) (secs / 60.0);
            meta << m << ":" << String ((int) secs % 60).paddedLeft ('0', 2)
                 << "  " << String (r->sampleRate / 1000.0,
                                     roundToInt (r->sampleRate) == 44100 ? 1 : 0) << "k"
                 << "  " << (r->numChannels >= 2 ? "st" : "mono")
                 << "  " << f.getFileExtension().substring (1).toUpperCase();

            // Tempo, when the LENGTH says one clearly. Only shown for a clean
            // fit: a hedged number ("~119?") on every one-shot in the folder
            // would be noise, and a wrong tempo is worse than no tempo.
            if (const auto t = audioedit::guessTempoFromLength (secs); t.isConfident)
                meta << "  " << String (juce::roundToInt (t.bpm)) << " bpm";
        }
        metaCache[key] = meta;   // unreadable files cache empty, so one failed read stays one
        return meta;
    }

    void BrowserPanel::paintListBoxItem (int row, Graphics& g, int w, int h, bool selected)
    {
        if (row < 0 || row >= (int) rows.size())
            return;
        const auto& item = rows[(size_t) row];
        lastRowWidth = w;

        if (selected)
        {
            g.setGradientFill ({ c::surface3.brighter (0.05f), 0.0f, 0.0f,
                                 c::surface2, (float) w, 0.0f, false });
            g.fillRect (0, 0, w, h);
            g.setGradientFill ({ c::accent2, 0.0f, 0.0f,
                                 c::accent, 0.0f, (float) h, false });
            g.fillRect (0.0f, 2.0f, 2.0f, (float) h - 4.0f);
        }

        // Hairline rows read as a file browser rather than a stack of cards.
        g.setColour (selected ? c::line : c::lineSoft);
        g.fillRect (0.0f, (float) h - 1.0f, (float) w, 1.0f);

        Colour colour = c::text;
        switch (item.kind)
        {
            case RowItem::Kind::favourite: colour = c::accent2; break;
            case RowItem::Kind::upDir:     colour = c::dim;     break;
            case RowItem::Kind::folder:    colour = c::dim;     break;
            case RowItem::Kind::preset:    colour = c::accent2; break;
            case RowItem::Kind::file:      colour = c::text;    break;
        }

        // Indent by tree depth; expandable folders get a disclosure triangle in
        // the gutter that indent creates.
        const float indent = (float) item.depth * 12.0f;
        if (item.kind == RowItem::Kind::folder)
        {
            const bool open = expandedFolders.count (item.file.getFullPathName()) > 0;
            auto t = twistyBounds (item.depth, h).reduced (4.0f, (float) h * 0.5f - 4.0f);
            Path tri;
            if (open) tri.addTriangle (t.getX(), t.getY(), t.getRight(), t.getY(), t.getCentreX(), t.getBottom());
            else      tri.addTriangle (t.getX(), t.getY(), t.getX(), t.getBottom(), t.getRight(), t.getCentreY());
            g.setColour (c::dim);
            g.fillPath (tri);
        }

        // The icon keeps its own proportions however tall the row is.
        drawTypeIcon (g, Rectangle<float> (6.0f + indent + (item.kind == RowItem::Kind::folder ? 14.0f : 0.0f),
                                           ((float) h - 26.0f) * 0.5f, 22.0f, 26.0f), item.kind, colour);

        // Audio rows get a play/stop control on the right; ■ on the one playing.
        const bool auditionable = (item.kind == RowItem::Kind::file);
        int textRight = w - 4;
        if (auditionable)
        {
            const auto pb = playButtonBounds (w, h);
            const bool playing = (row == lastAuditionedRow);
            g.setColour (playing ? c::accent : c::dim);
            const auto glyph = pb.withSizeKeepingCentre (12.0f, 12.0f);
            if (playing)
                g.fillRect (glyph.reduced (1.0f));                   // stop square
            else
            {
                Path tri;                                            // play triangle
                tri.addTriangle (glyph.getX(), glyph.getY(), glyph.getX(), glyph.getBottom(),
                                 glyph.getRight(), glyph.getCentreY());
                g.fillPath (tri);
            }
            textRight = (int) pb.getX();
        }

        // Files and presets carry an options button: tags, collections and,
        // for samples, chopping. It is what a right-click on the row opens.
        if (item.kind == RowItem::Kind::file || item.kind == RowItem::Kind::preset)
        {
            const auto ob = optionsButtonBounds (w, h, auditionable);
            g.setColour (c::dim);
            for (int dot = -1; dot <= 1; ++dot)
                g.fillEllipse (ob.getCentreX() + (float) dot * 5.0f - 1.5f, ob.getCentreY() - 1.5f, 3.0f, 3.0f);
            textRight = (int) ob.getX();
        }

        // Tags (if any) sit dim and right-aligned, just left of the play button.
        if (! item.tags.isEmpty())
        {
            const auto tagsText = item.tags.joinIntoString (", ");
            const auto tagFont = theme::type::ui (11.0f);
            const int wanted = (int) GlyphArrangement::getStringWidth (tagFont, tagsText) + 6;
            const int tagW = jmin ((textRight - 34) / 2, wanted);
            g.setColour (c::dim);
            g.setFont (tagFont);
            g.drawText (tagsText, textRight - tagW, 0, tagW, h, Justification::centredRight);
            textRight -= (tagW + 6);
        }

        // Sample rows are two lines: the name, then a dim metadata line
        // (duration / rate / channels / format, plus the subfolder when the
        // recursive listing is on). Everything else stays a centred single line.
        if (item.kind == RowItem::Kind::file)
        {
            g.setColour (c::text);
            g.setFont (theme::type::ui (13.0f));
            const int textX = 34 + (int) indent;
            g.drawText (item.file.getFileName(), textX, 5, textRight - textX, 18,
                        Justification::centredLeft);

            // Waveform behind the text, dim: it answers "is this the long one /
            // the one with the gap" at a glance, which no amount of naming
            // does. Behind rather than beside, because a 200 px row cannot
            // afford a column and the shape reads fine as a backdrop.
            if (showWaveforms)
                if (auto* thumb = thumbnailFor (item.file); thumb != nullptr && thumb->getTotalLength() > 0.0)
                {
                    const Rectangle<int> wave (34 + (int) indent, 2,
                                               textRight - 34 - (int) indent - 4, h - 4);
                    if (wave.getWidth() > 20)
                    {
                        Graphics::ScopedSaveState ss (g);
                        g.setColour (c::accent2.withAlpha (selected ? 0.30f : 0.18f));
                        thumb->drawChannels (g, wave, 0.0, thumb->getTotalLength(), 1.0f);
                    }
                }

            String metaLine = metaFor (item.file);
            if (item.subPath.isNotEmpty())
                metaLine << (metaLine.isEmpty() ? "" : "   ") << item.subPath << "/";
            g.setColour (c::dim);
            g.setFont (theme::type::mono (10.5f));
            g.drawText (metaLine, textX, 23, textRight - textX, 16,
                        Justification::centredLeft);
        }
        else
        {
            g.setColour (c::text);
            g.setFont (theme::type::ui (13.0f));
            const int textX = 34 + (int) indent
                            + (item.kind == RowItem::Kind::folder ? 14 : 0);
            g.drawText (item.kind == RowItem::Kind::upDir ? ".." : item.file.getFileName(),
                        textX, 0, textRight - textX, h, Justification::centredLeft);
        }
    }

    // Both are full-size press targets, centred in the row's height.
    juce::Rectangle<float> BrowserPanel::playButtonBounds (int w, int h) const
    {
        const float size = (float) theme::metrics::control;
        return { (float) w - size - 2.0f, ((float) h - size) * 0.5f, size, size };
    }

    juce::Rectangle<float> BrowserPanel::optionsButtonBounds (int w, int h, bool hasPlay) const
    {
        const float size = (float) theme::metrics::control;
        return { (float) w - size - 2.0f - (hasPlay ? size : 0.0f), ((float) h - size) * 0.5f, size, size };
    }

    void BrowserPanel::listBoxItemClicked (int row, const MouseEvent& e)
    {
        if (row < 0 || row >= (int) rows.size())
            return;
        const auto& item = rows[(size_t) row];

        // The options button at the end of a file or preset row, or a
        // right-click anywhere on it: tags, collections, chop.
        const bool hasOptions = item.kind == RowItem::Kind::file || item.kind == RowItem::Kind::preset;
        const bool onOptions = hasOptions
            && optionsButtonBounds (lastRowWidth > 0 ? lastRowWidth : list.getVisibleRowWidth(),
                                    list.getRowHeight(), item.kind == RowItem::Kind::file)
                   .contains (e.position.toFloat());
        if (e.mods.isPopupMenu() || onOptions)
        {
            if (hasOptions)
                showTagMenu (row);
            return;
        }

        switch (item.kind)
        {
            case RowItem::Kind::folder:
                // The triangle expands in place; the name still navigates, so
                // the old one-click-to-enter habit is untouched.
                if (twistyHitBounds (item.depth, list.getRowHeight()).contains (e.position.toFloat()))
                {
                    const auto path = item.file.getFullPathName();
                    if (expandedFolders.count (path)) expandedFolders.erase (path);
                    else                              expandedFolders.insert (path);
                    refreshRows();
                }
                else
                {
                    expandedFolders.clear();   // a new folder starts collapsed
                    setFolder (item.file);
                }
                break;

            case RowItem::Kind::favourite:
            case RowItem::Kind::upDir:
                expandedFolders.clear();
                setFolder (item.file);
                break;

            case RowItem::Kind::preset:
                break;   // presets don't audition (drag them onto a plugin/track)

            case RowItem::Kind::file:
                // When Auto is on, JUCE fires selectedRowsChanged() right before
                // listBoxItemClicked() on the same click. Consume that paired
                // click so Auto doesn't immediately stop the preview it just started.
                if (row == autoAuditionedRow)
                {
                    autoAuditionedRow = -1;
                    break;
                }
                autoAuditionedRow = -1;
                // Click anywhere on the row (incl. the play/stop button) toggles
                // the single preview voice; the glyph follows lastAuditionedRow.
                if (row == lastAuditionedRow)
                {
                    lastAuditionedRow = -1;
                    if (onStopAudition) onStopAudition();
                }
                else
                {
                    lastAuditionedRow = row;
                    if (onAudition) onAudition (item.file);
                }
                list.repaint();   // refresh play/stop glyphs across rows
                break;
        }
    }

    // The file you are looking at, analysed properly: the meta line plus its
    // musical key. Cheap enough for one file, and the answer is worth having -
    // "what key is this loop in" is the second question after "what tempo".
    void BrowserPanel::showDetailFor (const File& f)
    {
        if (! f.existsAsFile())
        {
            detailLabel.setText ({}, dontSendNotification);
            return;
        }

        const auto path = f.getFullPathName();
        auto it = keyCache.find (path);
        if (it == keyCache.end())
        {
            String key;
            if (std::unique_ptr<AudioFormatReader> r { metaFormats.createReaderFor (f) })
            {
                // Read at most 30 s and sum to mono: a key is established in
                // the first few bars, and reading a whole track to confirm it
                // is time spent for nothing.
                const int n = (int) juce::jmin (r->lengthInSamples,
                                                (juce::int64) (30.0 * r->sampleRate));
                if (n > 4096)
                {
                    juce::AudioBuffer<float> buf ((int) juce::jmax (1u, r->numChannels), n);
                    r->read (&buf, 0, n, 0, true, r->numChannels > 1);
                    if (buf.getNumChannels() > 1)
                    {
                        buf.addFrom (0, 0, buf, 1, 0, n);
                        buf.applyGain (0, 0, n, 0.5f);
                    }
                    const auto k = dsp::detectKey (buf.getReadPointer (0), n, r->sampleRate);
                    // Below a clear margin it says nothing: a wrong key is
                    // worse than no key, exactly as with the tempo guess.
                    if (k.isValid() && k.confidence > 0.15f)
                        key = dsp::keyName (k);
                }
            }
            it = keyCache.emplace (path, key).first;
        }

        String text = f.getFileName() + "   " + metaFor (f);
        if (it->second.isNotEmpty())
            text << "   key " << it->second;
        detailLabel.setText (text, dontSendNotification);
    }

    void BrowserPanel::selectedRowsChanged (int row)
    {
        if (row >= 0 && row < (int) rows.size() && rows[(size_t) row].kind == RowItem::Kind::file)
            showDetailFor (rows[(size_t) row].file);

        if (! autoPlay || row < 0 || row >= (int) rows.size())
            return;
        if (rows[(size_t) row].kind != RowItem::Kind::file || row == lastAuditionedRow)
            return;
        lastAuditionedRow = row;
        autoAuditionedRow = row;
        if (onAudition) onAudition (rows[(size_t) row].file);
        list.repaint();
    }

    var BrowserPanel::getDragSourceDescription (const SparseSet<int>& selectedRows)
    {
        if (selectedRows.size() == 1)
        {
            const int row = selectedRows[0];
            if (row >= 0 && row < (int) rows.size())
            {
                const auto& item = rows[(size_t) row];
                if (item.kind == RowItem::Kind::file)
                    return "file:" + item.file.getFullPathName();
                if (item.kind == RowItem::Kind::preset)
                    return "preset:" + item.file.getFullPathName();
            }
        }
        return {};
    }

    void BrowserPanel::paint (Graphics& g)
    {
        theme::chrome::panel (g, getLocalBounds().toFloat(), c::surface);

        // A cool edge identifies the browser as a source panel; it also gives
        // the resize seam a clear target without adding visual weight.
        g.setGradientFill ({ c::accent2.withAlpha (0.48f), (float) getWidth(), 0.0f,
                             c::accent.withAlpha (0.12f), (float) getWidth(), (float) getHeight(), false });
        g.fillRect ((float) getWidth() - 2.0f, 0.0f, 1.0f, (float) getHeight());
        g.setColour (c::line);
        g.fillRect (getWidth() - 1, 0, 1, getHeight());
    }

    void BrowserPanel::paintOverChildren (Graphics& g)
    {
        if (! rows.empty())
            return;

        const bool searching = searchBox.getText().isNotEmpty();
        const String title = searching ? "No matching files"
                                       : (mode == Mode::samples ? "No samples here" : "No presets yet");
        const String msg = searching
            ? "Try a shorter search, another tag, or include subfolders."
            : (mode == Mode::samples ? "Browse to a sample folder or pin a favorite location."
                                     : "Save a preset from a plugin window and it will appear here.");
        paintEmptyState (g, list.getBounds().reduced (8), EmptyStateIcon::library, title, msg);
    }

    void BrowserPanel::resized()
    {
        static constexpr int control = theme::metrics::control, gap = 4, minimumFolderW = 64;
        auto r = getLocalBounds().reduced (s::sm);
        const auto nextRow = [&r] { auto line = r.removeFromTop (control);
                                    r.removeFromTop (gap);
                                    return line; };

        modeTabs.setBounds (nextRow());
        searchBox.setBounds (nextRow());

        {
            // Home, Sub, Pin and Saved share a row, each at least as wide as
            // the longest label it shows, so "Unpin" and "Saved •" fit and the
            // row doesn't move when they change. Spare room is shared evenly.
            // In the narrowest column Saved drops to a row of its own.
            const std::pair<ShellTextButton*, int> buttons[] {
                { &homeButton,  ShellTextButton::widthFor ("Home") },
                { &subButton,   ShellTextButton::widthFor ("Sub") },
                { &pinButton,   juce::jmax (ShellTextButton::widthFor ("Pin"),
                                            ShellTextButton::widthFor ("Unpin")) },
                { &savedButton, juce::jmax (ShellTextButton::widthFor ("Saved"),
                                            ShellTextButton::widthFor (savedActiveLabel())) } };
            const auto layOut = [] (Rectangle<int> row, const std::pair<ShellTextButton*, int>* first,
                                       int count)
            {
                int wanted = gap * (count - 1);
                for (int i = 0; i < count; ++i)
                    wanted += first[i].second;
                const int spare = juce::jmax (0, row.getWidth() - wanted);
                for (int i = 0; i < count; ++i)
                {
                    const int width = first[i].second + spare / count + (i < spare % count ? 1 : 0);
                    first[i].first->setBounds (i == count - 1 ? row : row.removeFromLeft (width));
                    row.removeFromLeft (gap);
                }
            };

            int allFour = gap * 3;
            for (const auto& button : buttons)
                allFour += button.second;
            if (r.getWidth() >= allFour)
                layOut (nextRow(), buttons, 4);
            else
            {
                layOut (nextRow(), buttons, 3);
                layOut (nextRow(), buttons + 3, 1);
            }
        }
        {
            // The folder's name heads the list, with the tag filter beside it
            // when both fit; otherwise the filter takes a row of its own.
            const int filterW = text_fit::comboBoxWidth (tagFilterBox, control);
            if (r.getWidth() - filterW - gap >= minimumFolderW)
            {
                auto line = nextRow();
                tagFilterBox.setBounds (line.removeFromRight (filterW));
                line.removeFromRight (gap);
                folderLabel.setBounds (line);
            }
            else
            {
                tagFilterBox.setBounds (nextRow());
                folderLabel.setBounds (r.removeFromTop (22));
                r.removeFromTop (gap);
            }
        }

        // Under the list: what the selected file is, then the preview controls.
        {
            auto line = r.removeFromBottom (control);
            r.removeFromBottom (gap);
            autoButton.setBounds (line.removeFromRight (autoButton.preferredWidth()));
            line.removeFromRight (gap);
            syncButton.setBounds (line.removeFromRight (syncButton.preferredWidth()));
            line.removeFromRight (gap);
            previewCaption.setBounds (line.removeFromLeft (52));
            volSlider.setBounds (line);
        }
        detailLabel.setBounds (r.removeFromBottom (18));
        list.setBounds (r);
    }
}
