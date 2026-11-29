#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "BinaryData.h"

namespace dishsoap::brand
{
    // Canonical, unmodified artwork from design/brand. The mark is the flat
    // dish soap bottle with a waveform on its label, for anything drawn at
    // 48 px or larger; the small cut is a chunkier drawing of the same bottle
    // for 32 px and under, where the thin nozzle and the bubbles would blur;
    // the wide wordmark is the name, outlined so it reads on graphite and
    // paper. Decode through ImageCache so multiple UI components share the
    // pixels.
    inline std::unique_ptr<juce::Drawable> imageDrawable (const void* data, int size)
    {
        const auto image = juce::ImageCache::getFromMemory (data, size);
        if (! image.isValid())
            return {};
        auto drawable = std::make_unique<juce::DrawableImage>();
        drawable->setImage (image);
        return drawable;
    }

    inline std::unique_ptr<juce::Drawable> mark()
    {
        return imageDrawable (BinaryData::DishSoapMark_png, BinaryData::DishSoapMark_pngSize);
    }

    // The small cut is kept as a drawing, not pixels, so it stays sharp at
    // every interface scale.
    inline std::unique_ptr<juce::Drawable> markSmall()
    {
        return juce::Drawable::createFromImageData (BinaryData::DishSoapMarkSmall_svg,
                                                    (size_t) BinaryData::DishSoapMarkSmall_svgSize);
    }

    inline std::unique_ptr<juce::Drawable> lockup()
    {
        return imageDrawable (BinaryData::DishSoapWordmark_png, BinaryData::DishSoapWordmark_pngSize);
    }

    // Shared name used by About and Welcome, which draw the mark at about 56 px.
    inline std::unique_ptr<juce::Drawable> icon() { return mark(); }
}
