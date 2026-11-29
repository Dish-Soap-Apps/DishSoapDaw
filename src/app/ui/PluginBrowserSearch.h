#pragma once

#include <juce_core/juce_core.h>
#include <algorithm>

namespace dishsoap
{
    // Ranked fuzzy match used by every plugin-browser surface. Exact prefixes
    // beat substrings; compact, word-boundary subsequences still find names
    // such as "dsk" -> "Dish Soap Keys" without making unrelated hits noisy.
    inline int pluginBrowserFuzzyScore (const juce::String& name,
                                        const juce::String& vendor,
                                        const juce::String& category,
                                        const juce::String& query)
    {
        const auto needle = query.trim().toLowerCase();
        if (needle.isEmpty()) return 1;

        const auto scoreField = [&needle] (juce::String haystack, int weight)
        {
            haystack = haystack.toLowerCase();
            if (haystack.startsWith (needle)) return 1200 + weight;
            const int substring = haystack.indexOf (needle);
            if (substring >= 0) return 950 + weight - juce::jmin (substring, 80);

            int score = weight, previous = -2, matched = 0;
            for (int h = 0; h < haystack.length() && matched < needle.length(); ++h)
                if (haystack[h] == needle[matched])
                {
                    score += h == previous + 1 ? 18 : 5;
                    if (h == 0 || ! juce::CharacterFunctions::isLetterOrDigit (haystack[h - 1]))
                        score += 14;
                    previous = h;
                    ++matched;
                }
            return matched == needle.length() ? score : -1;
        };

        return std::max ({ scoreField (name, 260),
                           scoreField (vendor, 120),
                           scoreField (category, 40) });
    }
}
