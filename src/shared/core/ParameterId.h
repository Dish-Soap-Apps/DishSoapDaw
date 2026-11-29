#pragma once

#include <cstdio>

namespace dishsoap
{
    // A numbered parameter's id, built on the stack: ("op", 3, "mode") is
    // "op3mode". The audio thread reads numbered parameters every block, and
    // building the id as a juce::String there allocates memory each time.
    // This converts to a plain C string, which juce::StringRef and so
    // AudioProcessorValueTreeState::getRawParameterValue take without a copy.
    struct ParameterId
    {
        ParameterId (const char* prefix, int number, const char* suffix = "") noexcept
        {
            std::snprintf (text, sizeof (text), "%s%d%s", prefix, number, suffix);
        }
        operator const char*() const noexcept   { return text; }

        char text[48];
    };
}
