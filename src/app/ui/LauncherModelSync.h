#pragma once

#include "../model/Ids.h"
#include <juce_data_structures/juce_data_structures.h>

namespace dishsoap::launcher_model_sync
{
    // Ordinary edits arrive with Tracks/ClipLauncher as the parent. Loading a
    // project is different: ProjectModel replaces those top-level containers,
    // so the notification arrives with Project as the parent and the container
    // itself as the changed child. Both paths invalidate the launcher's cached
    // columns, track ids and row count.
    inline bool needsRebuild (const juce::ValueTree& parent,
                              const juce::ValueTree& child)
    {
        if (parent.hasType (ids::ClipLauncher) || parent.hasType (ids::Tracks))
            return true;

        return parent.hasType (ids::Project)
            && (child.hasType (ids::ClipLauncher) || child.hasType (ids::Tracks));
    }
}
