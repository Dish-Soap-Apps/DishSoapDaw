#pragma once

#include <juce_graphics/juce_graphics.h>
#include <cmath>

namespace dishsoap::test
{
    // WCAG 2 contrast ratio between two opaque colours.
    inline float contrastRatio (juce::Colour a, juce::Colour b)
    {
        const auto luminance = [] (juce::Colour colour)
        {
            const auto linear = [] (float channel)
            {
                return channel <= 0.04045f ? channel / 12.92f
                                           : std::pow ((channel + 0.055f) / 1.055f, 2.4f);
            };
            return 0.2126f * linear (colour.getFloatRed())
                 + 0.7152f * linear (colour.getFloatGreen())
                 + 0.0722f * linear (colour.getFloatBlue());
        };
        const auto light = juce::jmax (luminance (a), luminance (b));
        const auto dark  = juce::jmin (luminance (a), luminance (b));
        return (light + 0.05f) / (dark + 0.05f);
    }
}
