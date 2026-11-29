#pragma once

#include "dsp/SampleZoneMap.h"
#include <juce_core/juce_core.h>
#include <map>
#include <vector>

namespace dishsoap
{
    struct SfzRegionSpec
    {
        juce::String samplePath;
        dsp::SampleZoneSpec mapping;
        int sequenceLength = 1;
        int sequencePosition = 1;
        int sourceGroup = 0;
    };

    struct SfzParseResult
    {
        juce::String defaultPath;
        std::vector<SfzRegionSpec> regions;
        int regionsWithoutSamples = 0;
    };

    namespace sfz_detail
    {
        using Opcodes = std::map<juce::String, juce::String>;

        inline juce::String stripComments (const juce::String& input)
        {
            juce::String output;
            bool lineComment = false, blockComment = false;
            for (int i = 0; i < input.length(); ++i)
            {
                const auto c = input[i];
                const auto next = i + 1 < input.length() ? input[i + 1] : 0;
                if (lineComment)
                {
                    if (c == '\n' || c == '\r') { lineComment = false; output += c; }
                    continue;
                }
                if (blockComment)
                {
                    if (c == '*' && next == '/') { blockComment = false; ++i; }
                    else if (c == '\n' || c == '\r') output += c;
                    continue;
                }
                if (c == '/' && next == '/') { lineComment = true; ++i; continue; }
                if (c == '/' && next == '*') { blockComment = true; ++i; continue; }
                output += c;
            }
            return output;
        }

        inline int noteNumber (juce::String text, int fallback)
        {
            text = text.trim().toUpperCase();
            if (text.isEmpty()) return fallback;
            bool numeric = true;
            const int firstDigit = text.startsWithChar ('-') ? 1 : 0;
            if (firstDigit >= text.length()) numeric = false;
            for (int i = firstDigit; i < text.length(); ++i)
                numeric = numeric && juce::CharacterFunctions::isDigit (text[i]);
            if (numeric) return juce::jlimit (0, 127, text.getIntValue());

            int pitch = -1;
            switch (text[0])
            {
                case 'C': pitch = 0; break; case 'D': pitch = 2; break;
                case 'E': pitch = 4; break; case 'F': pitch = 5; break;
                case 'G': pitch = 7; break; case 'A': pitch = 9; break;
                case 'B': pitch = 11; break; default: return fallback;
            }
            int offset = 1;
            if (offset < text.length() && (text[offset] == '#' || text[offset] == 'B'))
            {
                pitch += text[offset] == '#' ? 1 : -1;
                ++offset;
            }
            const auto octave = text.substring (offset).trim();
            if (octave.isEmpty()) return fallback;
            return juce::jlimit (0, 127,
                (octave.getIntValue() + 1) * 12 + (pitch + 12) % 12);
        }

        inline int intValue (const Opcodes& opcodes, const juce::String& key, int fallback)
        {
            const auto found = opcodes.find (key);
            return found == opcodes.end() ? fallback : found->second.getIntValue();
        }

        inline float floatValue (const Opcodes& opcodes, const juce::String& key, float fallback)
        {
            const auto found = opcodes.find (key);
            return found == opcodes.end() ? fallback : found->second.getFloatValue();
        }

        inline void overlay (Opcodes& destination, const Opcodes& source)
        {
            for (const auto& [key, value] : source) destination[key] = value;
        }

        inline bool beginsOpcode (const juce::String& text, int position)
        {
            while (position < text.length()
                   && juce::CharacterFunctions::isWhitespace (text[position])) ++position;
            if (position >= text.length() || text[position] == '<') return true;
            const int start = position;
            while (position < text.length()
                   && (juce::CharacterFunctions::isLetterOrDigit (text[position])
                       || text[position] == '_')) ++position;
            if (position == start) return false;
            while (position < text.length()
                   && juce::CharacterFunctions::isWhitespace (text[position])) ++position;
            return position < text.length() && text[position] == '=';
        }

        inline SfzRegionSpec makeRegion (const Opcodes& opcodes, int sourceGroup)
        {
            SfzRegionSpec region;
            if (const auto found = opcodes.find ("sample"); found != opcodes.end())
                region.samplePath = found->second.unquoted().trim();

            auto& mapping = region.mapping;
            if (const auto found = opcodes.find ("key"); found != opcodes.end())
            {
                const int key = noteNumber (found->second, 60);
                mapping.keyLow = mapping.keyHigh = mapping.rootNote = key;
            }
            if (const auto found = opcodes.find ("lokey"); found != opcodes.end())
                mapping.keyLow = noteNumber (found->second, mapping.keyLow);
            if (const auto found = opcodes.find ("hikey"); found != opcodes.end())
                mapping.keyHigh = noteNumber (found->second, mapping.keyHigh);
            if (const auto found = opcodes.find ("pitch_keycenter"); found != opcodes.end())
                mapping.rootNote = noteNumber (found->second, mapping.rootNote);
            mapping.velocityLow = intValue (opcodes, "lovel", mapping.velocityLow);
            mapping.velocityHigh = intValue (opcodes, "hivel", mapping.velocityHigh);
            mapping.tuneSemitones = floatValue (opcodes, "transpose", 0.0f)
                                    + floatValue (opcodes, "tune", 0.0f) / 100.0f;
            if (const auto found = opcodes.find ("volume"); found != opcodes.end())
                mapping.gainDb = found->second.getFloatValue();

            region.sequenceLength = juce::jmax (1, intValue (opcodes, "seq_length", 1));
            region.sequencePosition = juce::jlimit (
                1, region.sequenceLength, intValue (opcodes, "seq_position", 1));
            region.sourceGroup = sourceGroup;
            if (region.sequenceLength > 1)
                mapping.roundRobinGroup = 1 + ((juce::jmax (1, sourceGroup) - 1) % 16);
            mapping.normalize();
            return region;
        }
    }

    inline SfzParseResult parseSfz (const juce::String& sourceText)
    {
        using namespace sfz_detail;
        SfzParseResult result;
        const auto text = stripComments (sourceText);
        Opcodes global, group, region;
        enum class Header { none, control, global, group, region } header = Header::none;
        int sourceGroup = 0, regionGroup = 0;

        const auto finishRegion = [&]
        {
            if (header != Header::region) return;
            auto parsed = makeRegion (region, regionGroup);
            if (parsed.samplePath.isNotEmpty()) result.regions.push_back (std::move (parsed));
            else ++result.regionsWithoutSamples;
        };

        for (int i = 0; i < text.length();)
        {
            while (i < text.length() && juce::CharacterFunctions::isWhitespace (text[i])) ++i;
            if (i >= text.length()) break;
            if (text[i] == '<')
            {
                const int close = text.indexOfChar (i + 1, '>');
                if (close < 0) break;
                finishRegion();
                const auto tag = text.substring (i + 1, close).trim().toLowerCase();
                if (tag == "control") header = Header::control;
                else if (tag == "global") { header = Header::global; global.clear(); group.clear(); }
                else if (tag == "group") { header = Header::group; group.clear(); ++sourceGroup; }
                else if (tag == "region")
                {
                    header = Header::region;
                    region = global;
                    overlay (region, group);
                    regionGroup = sourceGroup;
                }
                else header = Header::none;
                i = close + 1;
                continue;
            }

            const int keyStart = i;
            while (i < text.length()
                   && (juce::CharacterFunctions::isLetterOrDigit (text[i]) || text[i] == '_')) ++i;
            const auto key = text.substring (keyStart, i).toLowerCase();
            while (i < text.length() && juce::CharacterFunctions::isWhitespace (text[i])) ++i;
            if (key.isEmpty() || i >= text.length() || text[i] != '=') { ++i; continue; }
            ++i;
            while (i < text.length() && juce::CharacterFunctions::isWhitespace (text[i])) ++i;
            juce::String value;
            if (i < text.length() && (text[i] == '"' || text[i] == '\''))
            {
                const auto quote = text[i++];
                const int end = text.indexOfChar (i, quote);
                const int valueEnd = end < 0 ? text.length() : end;
                value = text.substring (i, valueEnd);
                i = end < 0 ? text.length() : end + 1;
            }
            else
            {
                const int valueStart = i;
                while (i < text.length())
                {
                    if (text[i] == '<') break;
                    if (juce::CharacterFunctions::isWhitespace (text[i]) && beginsOpcode (text, i)) break;
                    ++i;
                }
                value = text.substring (valueStart, i).trim();
            }

            if (header == Header::control && key == "default_path") result.defaultPath = value;
            else if (header == Header::global) global[key] = value;
            else if (header == Header::group) group[key] = value;
            else if (header == Header::region) region[key] = value;
        }
        finishRegion();
        return result;
    }
}
