#include <catch2/catch_test_macros.hpp>
#include "ui/MusicalTypingKeys.h"

using namespace dishsoap;

TEST_CASE ("Musical typing reserves native lowercase note and octave keys",
           "[musical-typing]")
{
    // Unshifted X11 events carry lowercase key codes. In particular S and L
    // must not fall through to Solo/Loop when playing or holding a chord.
    for (const auto letter : juce::String ("AWSEDFTGYHUJKOLPZX"))
    {
        const auto lower = juce::CharacterFunctions::toLowerCase (letter);
        CHECK (isMusicalTypingKey (juce::KeyPress ((int) lower, {}, lower)));
        CHECK (isMusicalTypingKey (juce::KeyPress ((int) letter, {}, letter)));
        CHECK (isMusicalTypingKey (juce::KeyPress (
            (int) letter, juce::ModifierKeys::shiftModifier, letter)));
    }
}

TEST_CASE ("Musical typing leaves command and non-musical shortcuts available",
           "[musical-typing]")
{
    CHECK_FALSE (isMusicalTypingKey (juce::KeyPress (
        's', juce::ModifierKeys::commandModifier, 's')));
    CHECK_FALSE (isMusicalTypingKey (juce::KeyPress (
        'Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 'Z')));
    CHECK_FALSE (isMusicalTypingKey (juce::KeyPress ('r')));
    CHECK_FALSE (isMusicalTypingKey (juce::KeyPress (juce::KeyPress::spaceKey)));
    CHECK_FALSE (isMusicalTypingKey (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK_FALSE (isMusicalTypingKey (juce::KeyPress()));
}
