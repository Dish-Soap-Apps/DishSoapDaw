#pragma once

#include <array>
#include "../model/ProjectModel.h"

namespace dishsoap::mixer_devices
{
    struct NativeLayout
    {
        std::array<ProjectModel::NativeModule, 3> modules {
            ProjectModel::NativeModule::eq,
            ProjectModel::NativeModule::compressor,
            ProjectModel::NativeModule::limiter
        };
        int count = 0;
    };

    inline NativeLayout nativeLayoutFor (const juce::ValueTree& owner)
    {
        NativeLayout layout;
        if (owner.hasType (ids::Master))
            layout.count = 3;
        return layout;
    }

    inline int userEffectCount (const juce::ValueTree& owner)
    {
        int count = 0;
        for (auto node : ProjectModel::getPlugins (owner))
            if (node[ids::slot].toString() != pluginslot::instrument)
                ++count;
        return count;
    }

    inline juce::String fxLabel (const juce::ValueTree& owner)
    {
        return "FX " + juce::String (userEffectCount (owner));
    }

    inline juce::String ownerName (const juce::ValueTree& owner)
    {
        if (owner.hasType (ids::Master))
            return "Master";
        const auto name = owner[ids::name].toString().trim();
        return name.isNotEmpty() ? name : juce::String ("Track");
    }

    inline juce::String moduleName (ProjectModel::NativeModule module)
    {
        return module == ProjectModel::NativeModule::eq ? juce::String ("EQ")
             : module == ProjectModel::NativeModule::compressor ? juce::String ("compressor")
                                                                 : juce::String ("limiter");
    }

    inline juce::String nativePowerTitle (const juce::ValueTree& owner,
                                          ProjectModel::NativeModule module)
    {
        return "Power " + moduleName (module) + " on " + ownerName (owner);
    }

    inline juce::String nativeEditorTitle (const juce::ValueTree& owner,
                                           ProjectModel::NativeModule module)
    {
        return "Open " + moduleName (module) + " for " + ownerName (owner);
    }

    inline juce::String nativePowerDescription (ProjectModel::NativeModule module,
                                                bool enabled)
    {
        return moduleName (module) + (enabled ? " is enabled. Press to bypass."
                                             : " is bypassed. Press to enable.");
    }

    inline juce::String nativeEditorDescription (ProjectModel::NativeModule module,
                                                 bool enabled)
    {
        return moduleName (module) + (enabled ? " is enabled. " : " is bypassed. ")
             + "Press to open its editor in Devices.";
    }

    inline juce::String fxAccessibilityTitle (const juce::ValueTree& owner)
    {
        const int count = userEffectCount (owner);
        return count == 0 ? "Add effects to " + ownerName (owner)
                          : "Open " + ownerName (owner) + " Devices, "
                              + juce::String (count) + " effect"
                              + (count == 1 ? juce::String() : juce::String ("s"));
    }
}
