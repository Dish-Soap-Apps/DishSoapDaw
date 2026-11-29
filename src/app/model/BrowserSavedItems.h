#pragma once

#include <juce_data_structures/juce_data_structures.h>

#include <set>
#include <vector>

namespace dishsoap::browser
{
    enum class SavedKind { smartSearch, collection };

    struct SavedItem
    {
        juce::String id;
        juce::String name;
        SavedKind kind = SavedKind::smartSearch;
        int mode = 0;                 // 0 samples, 1 presets
        juce::String folder;
        juce::String query;
        juce::String tag;
        bool recursive = false;
        juce::StringArray files;      // ordered manual collection entries
    };

    inline constexpr int savedItemsProtocol = 1;
    inline constexpr int maximumSavedItems = 64;
    inline constexpr int maximumCollectionFiles = 512;

    inline juce::String bounded (juce::String value, int maximumCharacters)
    {
        value = value.trim();
        return value.substring (0, maximumCharacters);
    }

    inline bool isValid (const SavedItem& item)
    {
        return item.id.isNotEmpty() && item.name.isNotEmpty()
            && (item.mode == 0 || item.mode == 1)
            && (item.kind == SavedKind::collection || item.folder.isNotEmpty());
    }

    inline juce::String serialise (const std::vector<SavedItem>& items)
    {
        juce::XmlElement root ("BROWSER_SAVED_ITEMS");
        root.setAttribute ("protocol", savedItemsProtocol);
        int count = 0;
        std::set<juce::String> ids;
        for (auto item : items)
        {
            item.id = bounded (item.id, 128);
            item.name = bounded (item.name, 64);
            item.folder = bounded (item.folder, 4096);
            item.query = bounded (item.query, 256);
            item.tag = bounded (item.tag, 128);
            item.mode = juce::jlimit (0, 1, item.mode);
            if (! isValid (item) || ! ids.insert (item.id).second
                || count++ >= maximumSavedItems)
                continue;

            auto saved = std::make_unique<juce::XmlElement> ("ITEM");
            saved->setAttribute ("id", item.id);
            saved->setAttribute ("name", item.name);
            saved->setAttribute ("kind", item.kind == SavedKind::collection
                                               ? "collection" : "smart");
            saved->setAttribute ("mode", item.mode);
            if (item.kind == SavedKind::smartSearch)
            {
                saved->setAttribute ("folder", item.folder);
                saved->setAttribute ("query", item.query);
                saved->setAttribute ("tag", item.tag);
                saved->setAttribute ("recursive", item.recursive ? 1 : 0);
            }
            else
            {
                std::set<juce::String> paths;
                int fileCount = 0;
                for (auto path : item.files)
                {
                    path = bounded (path, 4096);
                    if (path.isEmpty() || ! paths.insert (path).second
                        || fileCount++ >= maximumCollectionFiles)
                        continue;
                    auto file = std::make_unique<juce::XmlElement> ("FILE");
                    file->setAttribute ("path", path);
                    saved->addChildElement (file.release());
                }
            }
            root.addChildElement (saved.release());
        }
        return root.toString (juce::XmlElement::TextFormat().singleLine());
    }

    inline std::vector<SavedItem> deserialise (const juce::String& xml)
    {
        std::vector<SavedItem> result;
        const auto root = juce::XmlDocument::parse (xml);
        if (root == nullptr || ! root->hasTagName ("BROWSER_SAVED_ITEMS")
            || root->getIntAttribute ("protocol") != savedItemsProtocol)
            return result;

        std::set<juce::String> ids;
        for (const auto* child : root->getChildWithTagNameIterator ("ITEM"))
        {
            if ((int) result.size() >= maximumSavedItems)
                break;
            SavedItem item;
            item.id = bounded (child->getStringAttribute ("id"), 128);
            item.name = bounded (child->getStringAttribute ("name"), 64);
            item.kind = child->getStringAttribute ("kind") == "collection"
                ? SavedKind::collection : SavedKind::smartSearch;
            item.mode = child->getIntAttribute ("mode", -1);
            if (item.kind == SavedKind::smartSearch)
            {
                item.folder = bounded (child->getStringAttribute ("folder"), 4096);
                item.query = bounded (child->getStringAttribute ("query"), 256);
                item.tag = bounded (child->getStringAttribute ("tag"), 128);
                item.recursive = child->getBoolAttribute ("recursive");
            }
            else
            {
                std::set<juce::String> paths;
                for (const auto* file : child->getChildWithTagNameIterator ("FILE"))
                {
                    if (item.files.size() >= maximumCollectionFiles)
                        break;
                    const auto path = bounded (file->getStringAttribute ("path"), 4096);
                    if (path.isNotEmpty() && paths.insert (path).second)
                        item.files.add (path);
                }
            }
            if (isValid (item) && ids.insert (item.id).second)
                result.push_back (std::move (item));
        }
        return result;
    }

    inline SavedItem* findById (std::vector<SavedItem>& items, const juce::String& id)
    {
        for (auto& item : items)
            if (item.id == id)
                return &item;
        return nullptr;
    }

    inline const SavedItem* findById (const std::vector<SavedItem>& items,
                                      const juce::String& id)
    {
        for (const auto& item : items)
            if (item.id == id)
                return &item;
        return nullptr;
    }
}
