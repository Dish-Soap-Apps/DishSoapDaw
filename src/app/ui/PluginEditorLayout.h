#pragma once

#include <juce_graphics/juce_graphics.h>

namespace dishsoap
{
    struct PluginEditorFramePlan
    {
        int width = 0;
        int height = 0;
        bool scrollsHorizontally = false;
        bool scrollsVertically = false;
    };

    inline PluginEditorFramePlan planPluginEditorFrame (int editorWidth,
                                                         int editorHeight,
                                                         int chromeHeight,
                                                         int maximumWidth,
                                                         int maximumHeight)
    {
        editorWidth = juce::jmax (260, editorWidth);
        editorHeight = juce::jmax (90, editorHeight);
        maximumWidth = juce::jmax (260, maximumWidth);
        maximumHeight = juce::jmax (chromeHeight + 90, maximumHeight);

        const int viewportHeight = juce::jmax (90, maximumHeight - chromeHeight);
        return {
            juce::jmin (editorWidth, maximumWidth),
            chromeHeight + juce::jmin (editorHeight, viewportHeight),
            editorWidth > maximumWidth,
            editorHeight > viewportHeight
        };
    }
}
