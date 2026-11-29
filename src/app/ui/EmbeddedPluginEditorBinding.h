#pragma once

#include <juce_core/juce_core.h>

namespace dishsoap
{
    // Pure identity rule shared by the sidebar and its regression tests. An
    // editor must be detached only when the exact live processor it references
    // is about to disappear; removing a neighbouring device must leave it open.
    struct EmbeddedPluginEditorBinding
    {
        static bool shouldDetach (const juce::String& openNodeId,
                                  const juce::String& disappearingNodeId) noexcept
        {
            return openNodeId.isNotEmpty() && openNodeId == disappearingNodeId;
        }
    };
}
