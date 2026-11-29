#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <algorithm>
#include <vector>
#include <limits>

namespace dishsoap::project_history
{
    inline constexpr const char* createdAttribute = "historyCreatedMilliseconds";
    inline constexpr const char* sequenceAttribute = "historySequence";

    struct Entry
    {
        juce::File file;
        juce::int64 created = 0, sequence = 0;
    };

    // Ownership comes from the restore metadata, never a filename prefix.
    // Unknown/malformed files are not ours to list or prune. Older history
    // remains supported and uses its timestamped filename for chronology.
    inline std::vector<Entry> entries (const juce::File& project, const juce::File& folder,
                                       bool versions)
    {
        std::vector<Entry> result;
        for (const auto& file : folder.findChildFiles (
                 juce::File::findFiles | juce::File::ignoreHiddenFiles, false, "*.dishsoap"))
        {
            const auto xml = juce::XmlDocument::parse (file);
            if (xml == nullptr || ! xml->hasTagName ("Project")
                || xml->getStringAttribute ("backupProjectFile") != project.getFileName()
                || ! xml->getBoolAttribute (versions ? "namedVersion" : "incrementalBackup")
                || xml->getBoolAttribute (versions ? "incrementalBackup" : "namedVersion"))
                continue;
            auto created = xml->getStringAttribute (createdAttribute).getLargeIntValue();
            if (! xml->hasAttribute (createdAttribute))
            {
                const auto prefix = project.getFileNameWithoutExtension() + " ";
                const auto stamp = file.getFileName().substring (prefix.length(), prefix.length() + 19);
                const int year = stamp.substring (0, 4).getIntValue();
                const int month = stamp.substring (5, 7).getIntValue();
                const int day = stamp.substring (8, 10).getIntValue();
                const int hour = stamp.substring (11, 13).getIntValue();
                const int minute = stamp.substring (14, 16).getIntValue();
                const int second = stamp.substring (17, 19).getIntValue();
                if (file.getFileName().startsWith (prefix) && stamp.length() == 19
                    && stamp[4] == '-' && stamp[7] == '-' && stamp[10] == ' '
                    && stamp[13] == '-' && stamp[16] == '-'
                    && stamp.retainCharacters ("0123456789").length() == 14
                    && year >= 1900 && year <= 9999 && month >= 1 && month <= 12
                    && day >= 1 && day <= 31 && hour <= 23 && minute <= 59 && second <= 59)
                    created = juce::Time (year, month - 1, day, hour, minute, second).toMilliseconds();
                else
                    created = file.getLastModificationTime().toMilliseconds();
            }
            result.push_back ({ file, created,
                xml->getStringAttribute (sequenceAttribute).getLargeIntValue() });
        }
        std::sort (result.begin(), result.end(), [] (const Entry& a, const Entry& b)
        {
            if (a.created != b.created) return a.created > b.created;
            if (a.sequence != b.sequence) return a.sequence > b.sequence;
            return a.file.getFileName().compareNatural (b.file.getFileName()) > 0;
        });
        return result;
    }

    inline void stamp (juce::XmlElement& xml, juce::Time timestamp, const std::vector<Entry>& history)
    {
        juce::int64 sequence = 0;
        for (const auto& entry : history) sequence = std::max (sequence, entry.sequence);
        // Metadata is untrusted; never overflow an imported sequence.
        if (sequence == std::numeric_limits<juce::int64>::max()) sequence = 0;
        xml.setAttribute (createdAttribute, juce::String (timestamp.toMilliseconds()));
        xml.setAttribute (sequenceAttribute, juce::String (sequence + 1));
    }
}
