#pragma once

#include "MixExporter.h"

#include <vector>

namespace dishsoap
{
    struct ExportPreset
    {
        juce::String name;
        bool forStems = false;
        ExportParams params;
    };

    inline juce::String serializeExportPresets (const std::vector<ExportPreset>& presets)
    {
        juce::XmlElement root ("ExportPresets");
        root.setAttribute ("version", 1);
        for (const auto& preset : presets)
        {
            const auto name = preset.name.trim();
            if (name.isEmpty())
                continue;

            auto* item = root.createNewChildElement ("Preset");
            const auto& p = preset.params;
            item->setAttribute ("name", name);
            item->setAttribute ("stems", preset.forStems);
            item->setAttribute ("loop", p.useLoopRegion);
            item->setAttribute ("selection", p.useSelection);
            item->setAttribute ("bits", p.bitDepth);
            item->setAttribute ("flac", p.flac);
            item->setAttribute ("ogg", p.ogg);
            item->setAttribute ("oggQuality", p.oggQuality);
            item->setAttribute ("dither", p.dither);
            item->setAttribute ("normalize", p.normalize);
            item->setAttribute ("tail", p.tail == TailMode::autoDetect ? 0
                                      : p.tail == TailMode::fixedThree ? 1 : 2);
            item->setAttribute ("rate", p.outRate);
            item->setAttribute ("companion", p.companion);
            item->setAttribute ("stemGroup", p.stemGroup);
            item->setAttribute ("stemName", p.stemNameTemplate);
        }
        return root.toString();
    }

    inline std::vector<ExportPreset> deserializeExportPresets (const juce::String& text)
    {
        std::vector<ExportPreset> result;
        auto root = juce::XmlDocument::parse (text);
        if (root == nullptr || ! root->hasTagName ("ExportPresets"))
            return result;

        for (auto* item : root->getChildWithTagNameIterator ("Preset"))
        {
            ExportPreset preset;
            preset.name = item->getStringAttribute ("name").trim();
            if (preset.name.isEmpty())
                continue;
            preset.forStems = item->getBoolAttribute ("stems", false);

            auto& p = preset.params;
            p.useLoopRegion = item->getBoolAttribute ("loop", false);
            p.useSelection  = item->getBoolAttribute ("selection", false);
            p.bitDepth = item->getIntAttribute ("bits", 24) == 16 ? 16 : 24;
            p.flac = item->getBoolAttribute ("flac", false);
            p.ogg  = ! p.flac && item->getBoolAttribute ("ogg", false);
            p.oggQuality = juce::jlimit (0, 10, item->getIntAttribute ("oggQuality", 8));
            p.dither = juce::jlimit (0, 2, item->getIntAttribute ("dither", 1));
            p.normalize = item->getBoolAttribute ("normalize", false);
            const int tail = juce::jlimit (0, 2, item->getIntAttribute ("tail", 0));
            p.tail = tail == 0 ? TailMode::autoDetect
                   : tail == 1 ? TailMode::fixedThree : TailMode::none;
            const double rate = item->getDoubleAttribute ("rate", 0.0);
            p.outRate = rate == 44100.0 || rate == 48000.0 || rate == 88200.0
                     || rate == 96000.0 ? rate : 0.0;
            p.companion = juce::jlimit (0, 3, item->getIntAttribute ("companion", 0));
            p.stemGroup = juce::jlimit (0, 2, item->getIntAttribute ("stemGroup", 0));
            p.stemNameTemplate = item->getStringAttribute (
                "stemName", "{index} {track}").trim();
            if (p.stemNameTemplate.isEmpty())
                p.stemNameTemplate = "{index} {track}";
            result.push_back (std::move (preset));
        }
        return result;
    }
}
