#pragma once

#include <algorithm>
#include <juce_data_structures/juce_data_structures.h>
#include "ProjectHistory.h"

namespace dishsoap::project_backups
{
    static constexpr int defaultRetention = 20;

    inline juce::File folderFor (const juce::File& projectFile)
    {
        return projectFile.getParentDirectory().getChildFile ("Backups");
    }

    // Preserve the PREVIOUS on-disk project, not the model about to replace it.
    // The marker tells ProjectModel that media paths remain relative to the
    // parent project folder even though the backup itself lives one level down.
    inline juce::File create (const juce::File& projectFile,
                              juce::Time timestamp = juce::Time::getCurrentTime(),
                              int retention = defaultRetention)
    {
        if (! projectFile.existsAsFile())
            return {};

        auto xml = juce::XmlDocument::parse (projectFile);
        if (xml == nullptr || ! xml->hasTagName ("Project"))
            return {};
        xml->setAttribute ("incrementalBackup", true);
        xml->setAttribute ("backupProjectFile", projectFile.getFileName());

        auto folder = folderFor (projectFile);
        if (! folder.createDirectory())
            return {};
        const auto history = project_history::entries (projectFile, folder, false);
        project_history::stamp (*xml, timestamp, history);

        const auto stem = projectFile.getFileNameWithoutExtension() + " "
                        + timestamp.formatted ("%Y-%m-%d %H-%M-%S");
        const auto backup = folder.getNonexistentChildFile (stem, ".dishsoap", false);
        if (! xml->writeTo (backup))
            return {};

        // Always retain the new safety copy, even if the clock moved backwards.
        // Only this project's previously verified backups are eligible to prune.
        const auto keepPrevious = (size_t) (juce::jmax (1, retention) - 1);
        for (size_t i = keepPrevious; i < history.size(); ++i)
            history[i].file.deleteFile();
        return backup;
    }

    // Opening a backup or named version is a RESTORE operation: if its original still exists,
    // subsequent Save should target that project and create another backup,
    // not overwrite history inside Backups/Backups.
    inline juce::File originalProjectFor (const juce::File& backup)
    {
        auto xml = juce::XmlDocument::parse (backup);
        if (xml == nullptr
            || (! xml->getBoolAttribute ("incrementalBackup")
                && ! xml->getBoolAttribute ("namedVersion")))
            return {};
        const auto name = juce::File::createLegalFileName (
            xml->getStringAttribute ("backupProjectFile"));
        if (name.isEmpty())
            return {};
        return backup.getParentDirectory().getParentDirectory().getChildFile (name);
    }
}
