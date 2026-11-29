#pragma once
#include <juce_core/juce_core.h>

namespace dishsoap::save_target
{
    inline juce::File project (const juce::File& chosen)
    {
        if (chosen == juce::File()) return {};
        const auto base = chosen.getFileNameWithoutExtension();
        const auto folder = chosen.getParentDirectory();
        return folder.getFileName() == base ? chosen.withFileExtension ("dishsoap")
            : folder.getChildFile (base).getChildFile (base + ".dishsoap");
    }

    inline juce::File audio (const juce::File& chosen)
    {
        if (chosen == juce::File()) return {};
        return chosen.hasFileExtension ("wav;wave;aif;aiff;flac")
            ? chosen : chosen.withFileExtension ("wav");
    }

    // Call only with the final resolved path, never the chooser's input path.
    inline bool needsOverwriteConfirmation (const juce::File& resolved)
    {
        return resolved != juce::File() && resolved.exists();
    }
}
