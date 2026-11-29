#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace dishsoap
{
    // X11 supplies lowercase key codes for unshifted letters. Reserve both
    // cases before checking app shortcuts, including during key auto-repeat.
    inline bool isMusicalTypingKey (const juce::KeyPress& key)
    {
        if (key.getModifiers().isCommandDown())
            return false;

        const auto code = key.getKeyCode();
        const auto upper = code >= 'a' && code <= 'z' ? code - 'a' + 'A' : code;
        for (const auto musicalKey : "AWSEDFTGYHUJKOLPZX")
            if (upper != 0 && upper == musicalKey)
                return true;
        return false;
    }
}
