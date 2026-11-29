#pragma once

#include <algorithm>
#include <set>
#include <vector>
#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

namespace dishsoap::project_media
{
    // Keep every media path seen in this document session, including paths in
    // removed Sources that Undo can restore. Reset only on document replacement.
    class SessionReferences final : private juce::ValueTree::Listener
    {
    public:
        explicit SessionReferences (juce::ValueTree document) : state (document)
        {
            reset();
            state.addListener (this);
        }
        ~SessionReferences() override { state.removeListener (this); }
        void protect (const juce::File& file)
        {
            if (file != juce::File()) paths.insert (file.getFullPathName());
        }
        void reset() { paths.clear(); remember (state); }
        std::vector<juce::File> files() const
        {
            std::vector<juce::File> result;
            for (const auto& path : paths) result.emplace_back (path);
            return result;
        }
    private:
        void remember (const juce::ValueTree& tree)
        {
            const auto path = tree["file"].toString();
            if (juce::File::isAbsolutePath (path)) protect (juce::File (path));
            for (const auto child : tree) remember (child);
        }
        void valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& key) override
        {
            if (key == juce::Identifier ("file")) remember (tree);
        }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree& child) override { remember (child); }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree& child, int) override { remember (child); }
        juce::ValueTree state;
        std::set<juce::String> paths;
        JUCE_DECLARE_NON_COPYABLE (SessionReferences)
    };

    inline void collectSavedReferences (const juce::XmlElement& xml,
                                        const juce::File& root,
                                        std::set<juce::String>& paths)
    {
        const auto path = xml.getStringAttribute ("file");
        if (path.isNotEmpty())
            paths.insert ((juce::File::isAbsolutePath (path) ? juce::File (path)
                                                           : root.getChildFile (path)).getFullPathName());
        for (const auto* child : xml.getChildIterator()) collectSavedReferences (*child, root, paths);
    }

    inline bool isManagedAudioFile (const juce::File& file)
    {
        static const juce::StringArray extensions {
            ".wav", ".wave", ".aif", ".aiff", ".flac", ".ogg", ".mp3", ".m4a", ".aac"
        };
        return extensions.contains (file.getFileExtension().toLowerCase());
    }

    inline bool isInManagedFolder (const juce::File& projectFile, const juce::File& file)
    {
        const auto root = projectFile.getParentDirectory();
        for (const auto& folderName : { "Audio", "Recordings", "Bounces" })
            if (file.isAChildOf (root.getChildFile (folderName)))
                return true;
        return false;
    }

    inline std::vector<juce::File> findUnused (
        const juce::File& projectFile, const std::vector<juce::File>& referenced,
        juce::StringArray* unreadableDocuments = nullptr)
    {
        std::set<juce::String> inUse;
        for (const auto& file : referenced)
            if (file != juce::File())
                inUse.insert (file.getFullPathName());

        std::vector<juce::File> unused;
        const auto root = projectFile.getParentDirectory();
        // Saved projects (including siblings sharing Audio/), crash recovery,
        // backups and named versions must remain reopenable after cleanup.
        bool historyReadable = true;
        for (const auto& folder : { root, root.getChildFile ("Backups"), root.getChildFile ("Versions") })
            for (const auto& document : folder.findChildFiles (juce::File::findFiles, false))
            {
                if (! document.hasFileExtension ("dishsoap;autosave")) continue;
                const auto xml = juce::XmlDocument::parse (document);
                if (xml == nullptr || ! xml->hasTagName ("Project"))
                {
                    historyReadable = false;
                    if (unreadableDocuments != nullptr) unreadableDocuments->add (document.getFullPathName());
                    continue;
                }
                const bool archived = xml->getBoolAttribute ("incrementalBackup")
                                   || xml->getBoolAttribute ("namedVersion");
                const auto mediaRoot = archived ? folder.getParentDirectory() : folder;
                collectSavedReferences (*xml, mediaRoot, inUse);
            }
        // An unreadable restore point cannot prove any of its media is unused.
        if (! historyReadable) return {};
        for (const auto& folderName : { "Audio", "Recordings", "Bounces" })
        {
            const auto folder = root.getChildFile (folderName);
            if (! folder.isDirectory())
                continue;
            for (const auto& file : folder.findChildFiles (
                     juce::File::findFiles | juce::File::ignoreHiddenFiles, true))
                if (isManagedAudioFile (file)
                    && inUse.find (file.getFullPathName()) == inUse.end())
                    unused.push_back (file);
        }
        std::sort (unused.begin(), unused.end(), [] (const auto& a, const auto& b)
        {
            return a.getFullPathName().compare (b.getFullPathName()) < 0;
        });
        return unused;
    }

    struct ArchiveResult
    {
        juce::File folder;
        int moved = 0;
        std::vector<juce::File> failed;
    };

    // Move rather than delete: cleanup should be reversible from Finder/Explorer
    // even after the model's undo history is gone. Relative subfolders are kept.
    inline ArchiveResult archiveUnused (const juce::File& projectFile,
                                        const std::vector<juce::File>& files)
    {
        ArchiveResult result;
        const auto root = projectFile.getParentDirectory();
        result.folder = root.getChildFile ("Unused Media");

        for (const auto& source : files)
        {
            if (! source.existsAsFile() || ! isInManagedFolder (projectFile, source)
                || ! isManagedAudioFile (source))
            {
                result.failed.push_back (source);
                continue;
            }

            auto target = result.folder.getChildFile (source.getRelativePathFrom (root));
            target.getParentDirectory().createDirectory();
            target = target.getNonexistentSibling (false);
            if (source.moveFileTo (target))
                ++result.moved;
            else
                result.failed.push_back (source);
        }
        return result;
    }
}
