#pragma once

#include <juce_core/juce_core.h>

namespace dishsoap::search
{
    // Subsequence ("fuzzy") matching for the search boxes.
    //
    // Substring matching makes you type the name the way it was spelled:
    // "tapedly" finds nothing in "Tape Delay", and "cmdplt" finds nothing in
    // "Command palette". Subsequence matching finds both, which is what people
    // actually type when they half-remember a name.
    //
    // Returns a score (higher = better) or -1 for no match, so callers can rank
    // rather than only filter. The scoring rewards, in order:
    //   • consecutive runs        - "delay" in "Tape Delay" beats scattered hits
    //   • matches at word starts  - "td" should find "Tape Delay", not "Toad"
    //   • a shorter haystack      - an exact-ish short name beats a long one
    //     that happens to contain the letters
    //
    // Deliberately not a full Smith-Waterman: this ranks a list of dozens, the
    // difference is invisible, and this version fits on a screen.
    inline int fuzzyScore (const juce::String& needleIn, const juce::String& haystackIn)
    {
        const auto needle   = needleIn.trim().toLowerCase();
        const auto haystack = haystackIn.toLowerCase();

        if (needle.isEmpty())
            return 1;                       // an empty query matches everything, weakly
        if (needle.length() > haystack.length())
            return -1;

        int score = 0, run = 0, ni = 0;
        bool prevWasSeparator = true;        // position 0 counts as a word start

        for (int hi = 0; hi < haystack.length() && ni < needle.length(); ++hi)
        {
            const auto hc = haystack[hi];
            if (hc == needle[ni])
            {
                ++run;
                score += 1 + run;            // consecutive letters are worth more
                if (prevWasSeparator)
                    score += 8;              // a word start is a strong signal
                ++ni;
            }
            else
            {
                run = 0;
            }

            prevWasSeparator = (hc == ' ' || hc == '-' || hc == '_' || hc == '.' || hc == '/');
        }

        if (ni < needle.length())
            return -1;                       // ran out of haystack before matching it all

        // Shorter names win ties, so "Delay" outranks "Tape Delay Feedback".
        return score * 100 - haystack.length();
    }

    inline bool fuzzyMatches (const juce::String& needle, const juce::String& haystack)
    {
        return fuzzyScore (needle, haystack) >= 0;
    }
}
