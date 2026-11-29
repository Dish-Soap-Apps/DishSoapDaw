#pragma once

#include <juce_core/juce_core.h>

#include "../model/MusicMath.h"

#include <string>
#include <vector>

namespace dishsoap::scorepdf
{
    enum class Paper { a4, letter };

    struct Options
    {
        Paper paper = Paper::a4;
        bool landscape = false;
        int measuresPerSystem = 4;
        std::string title = "Untitled score";
        std::string subtitle;
    };

    struct Note
    {
        int midi = 60;
        double startQuarter = 0.0;
        double lengthQuarters = 1.0;
        float velocity = 0.8f;
        int staff = -1; // -1 automatic, 0 treble, 1 bass
        std::string articulation;
        std::string dynamic;
        std::string text;
        bool textAbove = false;
        std::string tuplets;
        std::string slurs;
    };

    struct MeasureLayout
    {
        int number = 1;
        int page = 0;
        int system = 0;
        double startQuarter = 0.0;
        double endQuarter = 4.0;
        double x = 0.0;
        double width = 0.0;
    };

    struct SystemLayout
    {
        int page = 0;
        int index = 0;
        double y = 0.0; // distance from the top edge, in PDF points
        double height = 144.0;
        std::vector<int> measures;
    };

    struct Layout
    {
        double pageWidth = 595.28;
        double pageHeight = 841.89;
        int pageCount = 1;
        std::vector<MeasureLayout> measures;
        std::vector<SystemLayout> systems;
    };

    struct Result
    {
        Layout layout;
        std::string bytes;
        std::string error;
        bool ok() const noexcept { return error.empty() && ! bytes.empty(); }
    };

    Layout paginate (double scoreEndQuarter,
                     const music::TimeSignatureMap&,
                     const Options& = {});

    Result render (const std::vector<Note>&,
                   const music::TimeSignatureMap&,
                   const music::KeySignatureMap&,
                   const Options& = {});
}
