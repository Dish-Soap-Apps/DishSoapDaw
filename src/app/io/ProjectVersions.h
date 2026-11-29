#pragma once

#include <algorithm>
#include <juce_data_structures/juce_data_structures.h>
#include "ProjectHistory.h"

namespace dishsoap::project_versions
{
    inline juce::File folderFor (const juce::File& projectFile)
    {
        return projectFile.getParentDirectory().getChildFile ("Versions");
    }

    inline void relativizeMedia (juce::XmlElement& element, const juce::File& projectRoot)
    {
        if (element.hasAttribute ("file"))
        {
            const juce::File media (element.getStringAttribute ("file"));
            if (media.isAChildOf (projectRoot))
                element.setAttribute ("file", media.getRelativePathFrom (projectRoot)
                                                .replaceCharacter ('\\', '/'));
        }
        for (auto* child : element.getChildIterator())
            relativizeMedia (*child, projectRoot);
    }

    inline juce::File create (const juce::File& projectFile,
                              const juce::ValueTree& state,
                              juce::String name,
                              juce::Time timestamp = juce::Time::getCurrentTime())
    {
        if (! projectFile.existsAsFile() || ! state.hasType ("Project"))
            return {};

        name = name.trim();
        if (name.isEmpty())
            name = "Version";
        const auto legalName = juce::File::createLegalFileName (name).substring (0, 80);
        if (legalName.isEmpty())
            return {};

        auto xml = state.createXml();
        if (xml == nullptr)
            return {};
        xml->setAttribute ("namedVersion", true);
        xml->setAttribute ("versionName", name);
        xml->setAttribute ("backupProjectFile", projectFile.getFileName());
        relativizeMedia (*xml, projectFile.getParentDirectory());

        auto folder = folderFor (projectFile);
        if (! folder.createDirectory())
            return {};
        project_history::stamp (*xml, timestamp, project_history::entries (projectFile, folder, true));
        const auto stem = projectFile.getFileNameWithoutExtension() + " "
                        + timestamp.formatted ("%Y-%m-%d %H-%M-%S") + " - " + legalName;
        const auto version = folder.getNonexistentChildFile (stem, ".dishsoap", false);
        return xml->writeTo (version) ? version : juce::File();
    }

    inline bool isVersion (const juce::File& file)
    {
        const auto xml = juce::XmlDocument::parse (file);
        return xml != nullptr && xml->getBoolAttribute ("namedVersion");
    }

    inline juce::String nameFor (const juce::File& file)
    {
        const auto xml = juce::XmlDocument::parse (file);
        return xml != nullptr && xml->getBoolAttribute ("namedVersion")
                 ? xml->getStringAttribute ("versionName") : juce::String();
    }

    inline juce::Array<juce::File> list (const juce::File& projectFile)
    {
        juce::Array<juce::File> files;
        for (const auto& entry : project_history::entries (projectFile, folderFor (projectFile), true))
            files.add (entry.file);
        return files;
    }
}
