#include "AgentGuide.h"
#include "AgentGuideData.h"

namespace dishsoap::agent
{
    std::vector<GuideSection> splitGuideSections (const juce::String& markdown)
    {
        std::vector<GuideSection> sections;
        bool inFence = false;
        for (const auto& line : juce::StringArray::fromLines (markdown))
        {
            if (line.trimStart().startsWith ("```"))
                inFence = ! inFence;
            const int level = inFence ? 0
                            : line.startsWith ("### ") ? 3
                            : line.startsWith ("## ") ? 2 : 0;
            if (level > 0)
            {
                GuideSection section;
                section.level = level;
                section.title = line.substring (level + 1).trim();
                section.text = line;
                sections.push_back (std::move (section));
            }
            else if (! sections.empty())
            {
                sections.back().text << "\n" << line;
            }
        }
        for (auto& section : sections)
            section.text = section.text.trimEnd();
        return sections;
    }

    const juce::String& guideText()
    {
        static const juce::String text = juce::String::fromUTF8 (AgentGuideData::AGENT_GUIDE_md,
                                                                AgentGuideData::AGENT_GUIDE_mdSize);
        return text;
    }

    const std::vector<GuideSection>& guideSections()
    {
        static const auto sections = splitGuideSections (guideText());
        return sections;
    }

    const GuideSection* findGuideSection (const std::vector<GuideSection>& sections, const juce::String& topic)
    {
        const auto wanted = topic.trim();
        if (wanted.isEmpty())
            return nullptr;
        auto withoutPrefix = [] (const juce::String& s)
        {
            return s.startsWithIgnoreCase ("Dish Soap ") ? s.substring (10) : s;
        };
        for (const auto& section : sections)
            if (section.title.equalsIgnoreCase (wanted))
                return &section;
        for (const auto& section : sections)
            if (withoutPrefix (section.title).equalsIgnoreCase (withoutPrefix (wanted)))
                return &section;
        const GuideSection* only = nullptr;
        for (const auto& section : sections)
            if (section.title.containsIgnoreCase (wanted))
            {
                if (only != nullptr)
                    return nullptr;
                only = &section;
            }
        return only;
    }

    juce::String pluginGuideEntry (const juce::String& product)
    {
        for (const auto& section : guideSections())
            if (section.level == 3 && section.title.equalsIgnoreCase (product.trim()))
                return section.text;
        return {};
    }
}
