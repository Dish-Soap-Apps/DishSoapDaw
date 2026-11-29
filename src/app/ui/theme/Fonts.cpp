#include "Tokens.h"
#include <BinaryData.h>

// Builds the app's two typefaces from the embedded font resources (see the
// juce_add_binary_data target in src/app/CMakeLists.txt). Inter is the UI face
// (Regular + SemiBold, used wherever a font asks for bold); Space Mono is the
// numeric/monospace face used for the time, tempo and level readouts. Both are
// SIL OFL 1.1.
//
// juce::Typeface::createSystemTypefaceFor mints a typeface from raw font bytes;
// we cache the result in function-local statics so each face is parsed once and
// reused for the life of the app (these are message-thread only).
namespace dishsoap::theme::type
{
    namespace
    {
        juce::Typeface::Ptr fromBinary (const void* data, int size)
        {
            return juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
        }

        juce::Typeface::Ptr interRegular()
        {
            static auto tf = fromBinary (BinaryData::InterRegular_ttf,
                                         BinaryData::InterRegular_ttfSize);
            return tf;
        }

        juce::Typeface::Ptr interSemiBold()
        {
            static auto tf = fromBinary (BinaryData::InterSemiBold_ttf,
                                         BinaryData::InterSemiBold_ttfSize);
            return tf;
        }

        juce::Typeface::Ptr spaceMono()
        {
            static auto tf = fromBinary (BinaryData::SpaceMonoRegular_ttf,
                                         BinaryData::SpaceMonoRegular_ttfSize);
            return tf;
        }
    }

    // Global readability scale: every app font is built through ui()/mono()
    // (the semantic display/heading/body/caption/meta helpers included), so
    // bumping this one factor makes text larger everywhere at once. JUCE sizes
    // fonts by line height; Inter's line is 1.21 em with a tall x-height, so
    // 1.2 gives body text roughly an 11 px em that reads like 12-13 px.
    static constexpr float kTextScale = 1.2f;

    // Build from the typeface-taking FontOptions ctor. (Going through
    // FontOptions().withTypeface() trips a JUCE assertion, because the default
    // options already carry a typeface NAME and withTypeface() asserts the name
    // is empty — a debug-build assert that, when fatal, can abort startup.)
    juce::Font ui (float height, bool bold)
    {
        return juce::Font (juce::FontOptions (bold ? interSemiBold() : interRegular())
                               .withHeight (height * kTextScale));
    }

    juce::Font mono (float height)
    {
        return juce::Font (juce::FontOptions (spaceMono())
                               .withHeight (height * kTextScale));
    }

    juce::Typeface::Ptr typeface (bool bold)
    {
        return bold ? interSemiBold() : interRegular();
    }
}
