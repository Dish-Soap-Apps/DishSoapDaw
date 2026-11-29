#pragma once

#include <juce_core/juce_core.h>

namespace dishsoap
{
    inline juce::String launcherCellAccessibilityText (const juce::String& trackName,
                                                        int sceneIndex,
                                                        const juce::String& clipName,
                                                        bool midiTrack,
                                                        bool playing,
                                                        bool queued)
    {
        juce::String text = (trackName.isNotEmpty() ? trackName : "Unnamed track")
                          + ", scene " + juce::String (sceneIndex + 1);
        if (clipName.isEmpty())
            return text + (midiTrack ? ", empty MIDI cell; activate to create a clip"
                                     : ", empty audio cell; drop an audio clip here");

        text << ", " << clipName;
        if (playing)     text << ", playing";
        else if (queued) text << ", queued";
        else             text << ", stopped";
        return text;
    }
}
