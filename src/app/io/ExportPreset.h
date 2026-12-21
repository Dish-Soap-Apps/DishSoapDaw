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
            item->setAttribute ("aiff", p.aiff);
            item->setAttribute ("mp3", p.mp3);
            item->setAttribute ("mp3Kbps", p.mp3Kbps);
            item->setAttribute ("oggQuality", p.oggQuality);
            item->setAttribute ("dither", p.dither);
            item->setAttribute ("normalize", p.effectiveNormalizeMode() != NormalizeMode::off);
            item->setAttribute ("normMode", static_cast<int> (p.effectiveNormalizeMode()));
            item->setAttribute ("targetLufs", p.targetLufs);
            item->setAttribute ("tpCeiling", p.truePeakCeilingDb);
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
            p.flac = item->getBoolAttribute ("flac", false);
            p.ogg  = ! p.flac && item->getBoolAttribute ("ogg", false);
            p.aiff = ! p.flac && ! p.ogg && item->getBoolAttribute ("aiff", false);
            p.mp3  = ! p.flac && ! p.ogg && ! p.aiff && item->getBoolAttribute ("mp3", false);
            p.mp3Kbps = item->getIntAttribute ("mp3Kbps", 320) <= 224 ? 192 : 320;
            const int rawBits = item->getIntAttribute ("bits", 24);
            const bool isWav = ! p.flac && ! p.ogg && ! p.aiff && ! p.mp3;
            p.bitDepth = (rawBits == 32 && isWav) ? 32 : (rawBits == 16 ? 16 : 24);
            p.oggQuality = juce::jlimit (0, 10, item->getIntAttribute ("oggQuality", 8));
            p.dither = juce::jlimit (0, 2, item->getIntAttribute ("dither", 1));
            const bool legacyNorm = item->getBoolAttribute ("normalize", false);
            const int rawNorm = item->getIntAttribute ("normMode", legacyNorm ? 1 : 0);
            p.normalizeMode = rawNorm == 2 ? NormalizeMode::lufs
                            : rawNorm == 1 ? NormalizeMode::truePeak
                                           : NormalizeMode::off;
            p.normalize = p.normalizeMode != NormalizeMode::off;
            p.targetLufs = juce::jlimit (-36.0, -5.0, item->getDoubleAttribute ("targetLufs", -14.0));
            p.truePeakCeilingDb = juce::jlimit (-6.0, 0.0, item->getDoubleAttribute ("tpCeiling", -1.0));
            const int tail = juce::jlimit (0, 2, item->getIntAttribute ("tail", 0));
            p.tail = tail == 0 ? TailMode::autoDetect
                   : tail == 1 ? TailMode::fixedThree : TailMode::none;
            const double rate = item->getDoubleAttribute ("rate", 0.0);
            p.outRate = rate == 44100.0 || rate == 48000.0 || rate == 88200.0
                     || rate == 96000.0 ? rate : 0.0;
            p.companion = juce::jlimit (0, 4, item->getIntAttribute ("companion", 0));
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
