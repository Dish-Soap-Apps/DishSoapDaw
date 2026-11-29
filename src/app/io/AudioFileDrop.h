#pragma once

#include "ProjectMedia.h"

namespace dishsoap::audio_file_drop
{
    // Finder/Explorer may mix folders and unsupported files into one drag.
    // Keep only existing audio files, preserve the OS-provided order, and
    // de-duplicate identical paths so a multi-drop is deterministic.
    inline juce::StringArray acceptedFiles (const juce::StringArray& paths)
    {
        juce::StringArray accepted;
        for (const auto& path : paths)
        {
            const juce::File file (path);
            if (file.existsAsFile() && project_media::isManagedAudioFile (file))
                accepted.addIfNotAlreadyThere (file.getFullPathName());
        }
        return accepted;
    }
}
