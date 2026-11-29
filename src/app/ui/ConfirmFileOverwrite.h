#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "ActionButton.h"
#include "core/SaveTarget.h"

namespace dishsoap
{
    inline void confirmFileOverwrite (const juce::File& resolved, std::function<void()> write)
    {
        if (resolved == juce::File()) return;
        if (! save_target::needsOverwriteConfirmation (resolved))
        {
            write();
            return;
        }
        auto* alert = new juce::AlertWindow ("Replace existing file?",
            "The file at the final save location already exists:\n\n"
                + resolved.getFullPathName() + "\n\nReplace it?",
            juce::MessageBoxIconType::WarningIcon);
        alert->addButton ("Replace", 1);
        alert->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        applyAlertActionRole (*alert, "Replace", ActionRole::danger);
        applyAlertActionRole (*alert, "Cancel", ActionRole::quiet);
        alert->enterModalState (true, juce::ModalCallbackFunction::create (
            [performWrite = std::move (write)] (int result) { if (result == 1) performWrite(); }), true);
    }
}
