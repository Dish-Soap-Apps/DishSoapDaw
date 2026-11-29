#pragma once

#include <juce_core/juce_core.h>
#include <vector>

// docs/AGENT_GUIDE.md, built into the app: how Dish Soap works for an agent,
// recipes for common requests, and an entry per bundled plug-in that says
// what it sounds like and how to use it. get_guide serves its sections and
// get_plugin_info adds a bundled plug-in's entry.
namespace dishsoap::agent
{
    struct GuideSection
    {
        juce::String title;   // the heading text, without the #s
        int level = 2;        // 2 for "## ", 3 for "### "
        juce::String text;    // the heading line and its body, up to the next heading
    };

    // Splits Markdown into its "## " and "### " sections, in order. Headings
    // inside fenced code blocks are ignored.
    std::vector<GuideSection> splitGuideSections (const juce::String& markdown);

    const juce::String& guideText();
    const std::vector<GuideSection>& guideSections();

    // A section by its title, case-insensitive: the exact title first, then the
    // title without a "Dish Soap " prefix ("guitar" finds "Dish Soap Guitar"),
    // then a single section whose title contains the text. nullptr when none
    // or several match the last way.
    const GuideSection* findGuideSection (const std::vector<GuideSection>&, const juce::String& topic);

    // A bundled plug-in's entry (its "### <product>" section), or empty.
    juce::String pluginGuideEntry (const juce::String& product);
}
