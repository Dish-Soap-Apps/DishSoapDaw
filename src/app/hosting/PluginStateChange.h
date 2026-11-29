#pragma once

#include <juce_data_structures/juce_data_structures.h>

#include <functional>
#include <memory>

namespace dishsoap
{
    // One undo step that swaps a hosted plug-in's whole state, for edits the
    // host makes to a plug-in's own state (filling DrumMachine's pads). The
    // applier belongs to the host and is reached weakly: once the host is
    // gone, a step that outlived it does nothing.
    class PluginStateChange final : public juce::UndoableAction
    {
    public:
        using Applier = std::function<bool (const juce::String& nodeId, const juce::MemoryBlock& state)>;

        PluginStateChange (std::weak_ptr<Applier> applierToUse, juce::String pluginNodeId,
                           juce::MemoryBlock stateBefore, juce::MemoryBlock stateAfter)
            : applier (std::move (applierToUse)), nodeId (std::move (pluginNodeId)),
              before (std::move (stateBefore)), after (std::move (stateAfter)) {}

        bool perform() override
        {
            // The first perform must land, or the undo manager drops the step;
            // a redo after the plug-in has gone is harmless.
            const bool applied = apply (after);
            const bool keep = applied || performedOnce;
            performedOnce = performedOnce || applied;
            return keep;
        }

        bool undo() override
        {
            apply (before);
            return true;
        }

    private:
        bool apply (const juce::MemoryBlock& state)
        {
            if (auto target = applier.lock(); target != nullptr && *target != nullptr)
                return (*target) (nodeId, state);
            return false;
        }

        std::weak_ptr<Applier> applier;
        juce::String nodeId;
        juce::MemoryBlock before, after;
        bool performedOnce = false;
    };
}
