#pragma once

#include <juce_core/juce_core.h>
#include <vector>

namespace dishsoap::autosampler
{
    // A compact, deterministic capture contract shared by the setup panel,
    // offline renderer and tests. Velocity zero is deliberately excluded:
    // in MIDI it is a note-off, never a usable sample layer.
    struct Settings
    {
        int lowNote = 36;
        int highNote = 84;
        int noteStep = 3;
        int velocityLayers = 2;
        double holdSeconds = 2.0;
        double releaseSeconds = 1.0;
        bool normalizeZones = false;
    };

    struct Zone
    {
        int rootNote = 60;
        int lowNote = 60;
        int highNote = 60;
        int triggerVelocity = 100;
        int lowVelocity = 1;
        int highVelocity = 127;
    };

    inline int captureCount (const Settings& settings) noexcept
    {
        if (settings.noteStep < 1 || settings.highNote < settings.lowNote
            || settings.velocityLayers < 1)
            return 0;
        const int rootCount = 1 + (settings.highNote - settings.lowNote)
                                    / settings.noteStep
                              + ((settings.highNote - settings.lowNote)
                                    % settings.noteStep != 0 ? 1 : 0);
        return rootCount * settings.velocityLayers;
    }

    inline juce::Result validate (const Settings& settings)
    {
        if (settings.lowNote < 0 || settings.highNote > 127
            || settings.lowNote > settings.highNote)
            return juce::Result::fail ("Choose a valid MIDI note range.");
        if (settings.noteStep < 1 || settings.noteStep > 24)
            return juce::Result::fail ("Note spacing must be between 1 and 24 semitones.");
        if (settings.velocityLayers < 1 || settings.velocityLayers > 8)
            return juce::Result::fail ("Choose between 1 and 8 velocity layers.");
        if (settings.holdSeconds < 0.05 || settings.holdSeconds > 30.0)
            return juce::Result::fail ("Note length must be between 0.05 and 30 seconds.");
        if (settings.releaseSeconds < 0.0 || settings.releaseSeconds > 30.0)
            return juce::Result::fail ("Release capture must be between 0 and 30 seconds.");
        if (captureCount (settings) > 128)
            return juce::Result::fail ("This setup exceeds the 128-zone capture limit.");
        return juce::Result::ok();
    }

    inline std::vector<Zone> makePlan (const Settings& settings)
    {
        if (validate (settings).failed())
            return {};

        std::vector<int> roots;
        for (int note = settings.lowNote; note <= settings.highNote;
             note += settings.noteStep)
            roots.push_back (note);
        if (roots.back() != settings.highNote)
            roots.push_back (settings.highNote); // never leave the requested top key extrapolated

        std::vector<Zone> result;
        result.reserve (roots.size() * (size_t) settings.velocityLayers);
        for (size_t rootIndex = 0; rootIndex < roots.size(); ++rootIndex)
        {
            const int keyLow = rootIndex == 0
                ? settings.lowNote
                : (roots[rootIndex - 1] + roots[rootIndex]) / 2 + 1;
            const int keyHigh = rootIndex + 1 == roots.size()
                ? settings.highNote
                : (roots[rootIndex] + roots[rootIndex + 1]) / 2;

            for (int layer = 0; layer < settings.velocityLayers; ++layer)
            {
                const int velocityLow = 1 + (127 * layer) / settings.velocityLayers;
                const int velocityHigh = (127 * (layer + 1)) / settings.velocityLayers;
                result.push_back ({ roots[rootIndex], keyLow, keyHigh,
                                    (velocityLow + velocityHigh) / 2,
                                    velocityLow, velocityHigh });
            }
        }
        return result;
    }
}
