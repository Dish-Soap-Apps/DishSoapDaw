#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace dishsoap
{
    struct TrackSelectionBinding
    {
        static bool needsRebind (const juce::ValueTree& current,
                                 const juce::ValueTree& selected,
                                 bool hasChain, bool wantsChain)
        {
            return current != selected || hasChain != wantsChain;
        }

        static int indexInTracks (const juce::ValueTree& tracks,
                                  const juce::ValueTree& selected)
        {
            return tracks.isValid() ? tracks.indexOf (selected) : -1;
        }
    };
}
