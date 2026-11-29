#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace dishsoap::musicxml
{
    inline constexpr int divisionsPerQuarter = 960;
    inline constexpr size_t maxXmlBytes = 16u * 1024u * 1024u;
    inline constexpr size_t maxNotes = 500000u;
    inline constexpr int maxMeasures = 10000;

    struct Note
    {
        int midi = 60;
        double startQuarter = 0.0;
        double lengthQuarters = 1.0;
        float velocity = 0.8f;
        int channel = 1;
    };

    struct Document
    {
        juce::String title { "MIDI part" };
        double bpm = 120.0;
        int numerator = 4;
        int denominator = 4;
        std::vector<Note> notes;
    };

    struct ParseResult
    {
        Document document;
        juce::String error;
        bool ok() const noexcept { return error.isEmpty(); }
    };

    juce::String write (const Document&);
    ParseResult parse (const juce::String& xmlText);
}
