#pragma once

#include "dsp/SampleZoneMap.h"
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cstring>
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace dishsoap
{
    struct ExsSampleSpec
    {
        int id = 0;
        juce::String name, filePath, fileName;
        int sampleRate = 0, bitDepth = 0, channels = 0;
        bool compressed = false;
    };

    struct ExsGroupSpec
    {
        int id = 0;
        juce::String name;
        int volumeDb = 0, pan = 0;
        int velocityLow = 0, velocityHigh = 127;
        int keyLow = 0, keyHigh = 127;
        int roundRobinPosition = -1;
        bool muted = false, releaseTrigger = false, roundRobin = false;
    };

    struct ExsZoneSpec
    {
        juce::String name;
        dsp::SampleZoneSpec mapping;
        int groupIndex = 0, sampleIndex = -1;
        int sampleStart = 0, sampleEnd = 0;
        int loopStart = 0, loopEnd = 0, loopCrossfadeMs = 0;
        int pan = 0, loopDirection = 0;
        bool pitchTracking = true, oneShot = false, reverse = false, loop = false;
        bool loopPlayToEndOnRelease = false;
    };

    struct ExsParseResult
    {
        std::vector<ExsZoneSpec> zones;
        std::vector<ExsSampleSpec> samples;
        std::map<int, ExsGroupSpec> groups;
        int malformedBlocks = 0, unknownBlocks = 0;
        juce::String error;

        bool succeeded() const noexcept { return error.isEmpty() && ! zones.empty(); }
    };

    namespace exs_detail
    {
        inline std::uint32_t readU32 (const std::uint8_t* data, bool bigEndian) noexcept
        {
            if (bigEndian)
                return ((std::uint32_t) data[0] << 24) | ((std::uint32_t) data[1] << 16)
                     | ((std::uint32_t) data[2] << 8) | (std::uint32_t) data[3];
            return (std::uint32_t) data[0] | ((std::uint32_t) data[1] << 8)
                 | ((std::uint32_t) data[2] << 16) | ((std::uint32_t) data[3] << 24);
        }

        inline int signedByte (std::uint8_t value) noexcept
        {
            return value < 128 ? (int) value : (int) value - 256;
        }

        inline juce::String fixedString (const std::uint8_t* data, size_t size)
        {
            size_t length = 0;
            while (length < size && data[length] != 0) ++length;
            return juce::String::fromUTF8 ((const char*) data, (int) length).trim();
        }

        inline bool isMagic (const std::uint8_t* data, const char* text) noexcept
        {
            return std::memcmp (data, text, 4) == 0;
        }

        inline bool validMagic (const std::uint8_t* data, bool bigEndian) noexcept
        {
            return bigEndian ? isMagic (data, "SOBT") || isMagic (data, "SOBJ")
                             : isMagic (data, "TBOS") || isMagic (data, "JBOS");
        }

        inline ExsZoneSpec parseZone (const std::uint8_t* data, size_t size,
                                      bool bigEndian, juce::String name, int blockIndex)
        {
            ExsZoneSpec zone;
            zone.name = std::move (name);
            if (size < 96) return zone;
            const int options = data[0];
            zone.pitchTracking = (options & 2) == 0;
            zone.oneShot = (options & 1) != 0;
            zone.reverse = (options & 4) != 0;
            zone.mapping.rootNote = data[1];
            zone.mapping.tuneSemitones = (float) signedByte (data[80])
                                         + (float) signedByte (data[2]) / 100.0f;
            zone.pan = signedByte (data[3]);
            zone.mapping.gainDb = (float) signedByte (data[4]);
            zone.mapping.keyLow = data[6];
            zone.mapping.keyHigh = data[7];
            const bool velocityRange = (options & 8) != 0;
            zone.mapping.velocityLow = velocityRange ? juce::jmax (1, (int) data[9]) : 1;
            zone.mapping.velocityHigh = velocityRange ? juce::jmax (1, (int) data[10]) : 127;
            zone.sampleStart = (int) readU32 (data + 12, bigEndian);
            zone.sampleEnd = (int) readU32 (data + 16, bigEndian);
            zone.loopStart = (int) readU32 (data + 20, bigEndian);
            zone.loopEnd = (int) readU32 (data + 24, bigEndian);
            zone.loopCrossfadeMs = (int) readU32 (data + 28, bigEndian);
            zone.loop = (data[33] & 1) != 0;
            zone.loopPlayToEndOnRelease = (data[33] & 4) != 0;
            zone.loopDirection = data[34];
            zone.groupIndex = (int) readU32 (data + 88, bigEndian);
            const auto sampleIndex = readU32 (data + 92, bigEndian);
            zone.sampleIndex = sampleIndex > 0x7fffffffu ? blockIndex : (int) sampleIndex;
            zone.mapping.normalize();
            return zone;
        }

        inline ExsSampleSpec parseSample (const std::uint8_t* data, size_t size,
                                          bool bigEndian, juce::String name, int id)
        {
            ExsSampleSpec sample;
            sample.id = id;
            sample.name = std::move (name);
            if (size < 336) return sample;
            sample.sampleRate = (int) readU32 (data + 8, bigEndian);
            sample.bitDepth = (int) readU32 (data + 12, bigEndian);
            sample.channels = (int) readU32 (data + 16, bigEndian);
            sample.compressed = readU32 (data + 36, bigEndian) != 0;
            sample.filePath = fixedString (data + 80, 256);
            sample.fileName = size >= 592 ? fixedString (data + 336, 256) : sample.name;
            if (sample.fileName.isEmpty()) sample.fileName = sample.name;
            return sample;
        }

        inline ExsGroupSpec parseGroup (const std::uint8_t* data, size_t size,
                                        bool bigEndian, juce::String name, int id)
        {
            ExsGroupSpec group;
            group.id = id;
            group.name = std::move (name);
            if (size < 76) return group;
            group.volumeDb = signedByte (data[0]);
            group.pan = signedByte (data[1]);
            group.muted = (data[3] & 16) != 0;
            group.velocityLow = data[5];
            group.velocityHigh = data[6];
            group.releaseTrigger = data[73] != 0;
            if (size >= 85)
            {
                const auto rr = readU32 (data + 80, bigEndian);
                group.roundRobinPosition = rr > 0x7fffffffu ? -1 : (int) rr;
                group.roundRobin = data[84] == 2;
                if (data[84] == 1 && size >= 90)
                {
                    group.keyLow = data[88];
                    group.keyHigh = data[89];
                }
            }
            return group;
        }

        inline juce::File caseInsensitiveChild (const juce::File& folder,
                                                const juce::String& name)
        {
            if (! folder.isDirectory() || name.isEmpty()) return {};
            const auto exact = folder.getChildFile (name);
            if (exact.existsAsFile()) return exact;
            for (const auto& child : folder.findChildFiles (juce::File::findFiles, false))
                if (child.getFileName().equalsIgnoreCase (name)) return child;
            return {};
        }

        inline juce::File recursiveFind (const juce::File& folder, const juce::String& name,
                                         int depth, int& visited, int maxVisited)
        {
            if (depth < 0 || visited >= maxVisited || ! folder.isDirectory()) return {};
            if (auto found = caseInsensitiveChild (folder, name); found.existsAsFile()) return found;
            for (const auto& child : folder.findChildFiles (juce::File::findDirectories, false))
            {
                if (++visited >= maxVisited) break;
                if (child.isHidden() || child.getFileName().startsWithChar ('.')) continue;
                if (auto found = recursiveFind (child, name, depth - 1, visited, maxVisited);
                    found.existsAsFile()) return found;
            }
            return {};
        }
    }

    inline ExsParseResult parseExs (const void* sourceData, size_t sourceSize)
    {
        ExsParseResult result;
        if (sourceData == nullptr || sourceSize < 84)
        {
            result.error = "The EXS file is empty or shorter than one block header.";
            return result;
        }

        const auto* bytes = static_cast<const std::uint8_t*> (sourceData);
        size_t position = 0;
        while (position < sourceSize)
        {
            if (sourceSize - position < 84)
            {
                ++result.malformedBlocks;
                break;
            }
            const auto* header = bytes + position;
            const bool bigEndian = header[0] == 0;
            if (! exs_detail::validMagic (header + 16, bigEndian))
            {
                result.error = "The file contains an unsupported EXS block signature.";
                return result;
            }
            const auto contentSize = exs_detail::readU32 (header + 4, bigEndian);
            if ((size_t) contentSize > sourceSize - position - 84)
            {
                result.error = "An EXS block extends beyond the end of the file.";
                ++result.malformedBlocks;
                return result;
            }
            const int type = header[3] & 0x0f;
            const int index = (int) exs_detail::readU32 (header + 8, bigEndian);
            const auto name = exs_detail::fixedString (header + 20, 64);
            const auto* content = header + 84;
            switch (type)
            {
                case 1:
                    if (contentSize >= 96)
                        result.zones.push_back (exs_detail::parseZone (
                            content, contentSize, bigEndian, name, index));
                    else ++result.malformedBlocks;
                    break;
                case 2:
                    if (contentSize >= 76)
                    {
                        auto group = exs_detail::parseGroup (
                            content, contentSize, bigEndian, name, index);
                        result.groups[group.id] = std::move (group);
                    }
                    else ++result.malformedBlocks;
                    break;
                case 3:
                    if (contentSize >= 336)
                        result.samples.push_back (exs_detail::parseSample (
                            content, contentSize, bigEndian, name, index));
                    else ++result.malformedBlocks;
                    break;
                case 0: case 4: case 8: case 10: case 11:
                    break;
                default:
                    ++result.unknownBlocks;
                    break;
            }
            position += 84 + (size_t) contentSize;
        }

        if (result.zones.empty() && result.error.isEmpty())
            result.error = "No playable zone blocks were found in the EXS instrument.";
        return result;
    }

    inline ExsParseResult parseExs (const juce::MemoryBlock& data)
    {
        return parseExs (data.getData(), data.getSize());
    }

    inline juce::File resolveExsSampleFile (const juce::File& exsFile,
                                            const ExsSampleSpec& sample,
                                            const juce::File& previousFolder = {})
    {
        auto path = sample.filePath.replaceCharacter ('\\', juce::File::getSeparatorChar());
        auto name = sample.fileName.trim();
        if (name.isEmpty()) name = juce::File (path).getFileName();

        const auto instrumentFolder = exsFile.getParentDirectory();
        const auto recorded = juce::File::isAbsolutePath (path)
            ? juce::File (path) : instrumentFolder.getChildFile (path);
        const auto recordedFolder = recorded.isDirectory() ? recorded : recorded.getParentDirectory();
        for (const auto& candidate : {
                 recorded,
                 recordedFolder.getChildFile (name),
                 previousFolder.getChildFile (name),
                 instrumentFolder.getChildFile (name) })
            if (candidate.existsAsFile()) return candidate;

        for (const auto& folderName : { "Samples", "Sampler Samples", "EXS Samples" })
            if (auto found = exs_detail::caseInsensitiveChild (
                    instrumentFolder.getChildFile (folderName), name);
                found.existsAsFile()) return found;

        int visited = 0;
        if (auto found = exs_detail::recursiveFind (
                instrumentFolder, name, 4, visited, 4096);
            found.existsAsFile()) return found;
        visited = 0;
        return exs_detail::recursiveFind (
            instrumentFolder.getParentDirectory(), name, 3, visited, 4096);
    }
}
