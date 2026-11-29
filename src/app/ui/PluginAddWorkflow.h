#pragma once

#include "PluginBrowserPanel.h"
#include "../model/ProjectModel.h"

namespace dishsoap
{
    // One add/replace policy for the embedded browser, the focused chooser and
    // browser-to-chain drops. Ordinary additions are immediate; only replacing
    // the track's single instrument asks for confirmation.
    //
    // `settlePlacement` runs right after the insert, inside the same undo
    // step: the host loads the plug-in and may move it to the slot its MIDI
    // buses call for (see hosting/PluginRoles.h).
    inline void addPluginWithReplacementGuard (
        ProjectModel& model, AppSettings& settings, juce::ValueTree track,
        juce::PluginDescription description, juce::String slot,
        std::function<void()> onAdded = {},
        std::function<void (juce::ValueTree)> settlePlacement = {})
    {
        if ((slot == pluginslot::instrument || description.isInstrument)
            && ! ProjectModel::canAddInstrument (track))
            return;

        auto add = [&model, &settings, track, description, slot, onAdded, settlePlacement]
        {
            model.undo.beginNewTransaction (slot == pluginslot::instrument
                                                ? "Replace instrument" : "Add plugin");
            const auto node = model.addPlugin (track, PluginHost::descToXml (description),
                                               description.name, slot);
            if (! node.isValid())
                return;
            if (settlePlacement) settlePlacement (node);
            settings.noteRecentPlugin (description.createIdentifierString());
            if (onAdded) onAdded();
        };

        if (slot == pluginslot::instrument)
            if (auto current = ProjectModel::getInstrument (track); current.isValid())
            {
                const auto message = "This track already has \"" + current[ids::name].toString()
                                   + "\".\nReplace it with \"" + description.name + "\"?";
                juce::AlertWindow::showOkCancelBox (
                    juce::MessageBoxIconType::QuestionIcon, "Replace instrument?", message,
                    "Replace", "Cancel", nullptr,
                    juce::ModalCallbackFunction::create ([add] (int result)
                    {
                        if (result == 1) add();
                    }));
                return;
            }
        add();
    }
}
