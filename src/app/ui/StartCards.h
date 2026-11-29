#pragma once

#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

#include "ShellButton.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    // The starting points a new project can begin from. The first-run cards
    // and the New Project chooser both list these.
    struct StarterTemplate
    {
        const char* id;            // what ProjectModel::newFromTemplate takes
        const char* name;
        const char* description;
    };

    inline const std::array<StarterTemplate, 4>& starterTemplates()
    {
        static const std::array<StarterTemplate, 4> all {{
            { "blank",      "Blank",            "One empty audio track." },
            { "electronic", "Electronic beat",  "Drums, bass & lead (MIDI) - plays instantly." },
            { "band",       "Band / recording", "Drums, bass, guitar & vocals - audio tracks." },
            { "podcast",    "Podcast",          "Two mic tracks: Host & Guest." } }};
        return all;
    }

    // The first thing a new user sees: the starting points as cards laid over
    // the empty timeline, where the work will happen, rather than a dialog in
    // front of it. Pressing a card starts that project; the cross keeps the
    // empty one. It holds no state: its owner shows it and takes it away.
    class StartCards : public juce::Component
    {
    public:
        std::function<void (juce::String templateId)> onChoose;
        std::function<void()> onDismiss;

        StartCards()
        {
            setTitle ("Pick a starting point");
            setFocusContainerType (FocusContainerType::focusContainer);

            const juce::Colour rails[] { theme::colour::accent2, theme::colour::tDrum,
                                         theme::colour::tBass, theme::colour::tVox };
            int index = 0;
            for (const auto& starter : starterTemplates())
            {
                auto* card = cards.add (new Card (starter.name, starter.description, rails[index++ % 4]));
                card->setTitle (juce::String ("Start with ") + starter.name);
                card->setDescription (starter.description);
                card->onClick = [this, id = juce::String (starter.id)] { if (onChoose) onChoose (id); };
                addAndMakeVisible (card);
            }

            dismiss.setIcon (juce::Drawable::parseSVGPath ("M6 6l12 12M18 6L6 18"));
            dismiss.setTitle ("Keep this empty project");
            dismiss.setTooltip ("Keep this empty project");
            dismiss.onClick = [this] { if (onDismiss) onDismiss(); };
            addAndMakeVisible (dismiss);
        }

        // How many cards sit side by side in a given width: four, two or one.
        static int columnsFor (int width) noexcept
        {
            const int room = width - 2 * padding;
            return room >= 4 * cardMinWidth + 3 * gap ? 4
                 : room >= 2 * cardMinWidth + gap     ? 2 : 1;
        }

        // The height the cards need at a width, heading included.
        static int heightFor (int width) noexcept
        {
            const int rows = (int) starterTemplates().size() / columnsFor (width);
            return 2 * padding + headingHeight + gap + rows * cardHeight + (rows - 1) * gap;
        }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            const auto area = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (c::shadowMd.withMultipliedAlpha (0.5f));
            g.fillRoundedRectangle (area.translated (0.0f, 3.0f), theme::radius::lg);
            g.setColour (c::surface2);
            g.fillRoundedRectangle (area, theme::radius::lg);
            g.setColour (c::line);
            g.drawRoundedRectangle (area, theme::radius::lg, 1.0f);

            auto heading = getLocalBounds().reduced (padding).removeFromTop (headingHeight)
                                           .withTrimmedRight (theme::metrics::control + gap);
            g.setColour (c::text);
            g.setFont (theme::type::ui (15.0f, true));
            g.drawText ("Pick a starting point", heading.removeFromTop (20), juce::Justification::centredLeft, true);
            g.setColour (c::dim);
            g.setFont (theme::type::ui (12.0f));
            g.drawText ("You can change anything later. Or just start: add a track, or drag a sound in.",
                        heading, juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (padding);
            auto heading = r.removeFromTop (headingHeight);
            dismiss.setBounds (heading.removeFromRight (theme::metrics::control)
                                      .withSizeKeepingCentre (theme::metrics::control, theme::metrics::control));
            r.removeFromTop (gap);

            const int columns = columnsFor (getWidth());
            const int width = (r.getWidth() - (columns - 1) * gap) / columns;
            for (int i = 0; i < cards.size(); ++i)
                cards[i]->setBounds (r.getX() + (i % columns) * (width + gap),
                                     r.getY() + (i / columns) * (cardHeight + gap),
                                     width, cardHeight);
        }

    private:
        static constexpr int padding = 12, gap = 8, headingHeight = 40;
        static constexpr int cardHeight = 56, cardMinWidth = 150;

        // One starting point: its name over a line that says what it holds.
        struct Card final : juce::Button
        {
            Card (const char* nameText, const char* detailText, juce::Colour railColour)
                : juce::Button (nameText), name (nameText), detail (detailText), rail (railColour) {}

            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                namespace c = theme::colour;
                const auto area = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (down ? c::surface3.brighter (0.06f) : over ? c::surface3 : c::surface);
                g.fillRoundedRectangle (area, theme::radius::md);
                g.setColour (over || down ? rail.withAlpha (0.8f) : c::line);
                g.drawRoundedRectangle (area, theme::radius::md, 1.0f);
                g.setColour (rail.withAlpha (0.85f));
                g.fillRoundedRectangle (area.getX() + 1.0f, area.getY() + 8.0f, 3.0f, area.getHeight() - 16.0f, 1.5f);
                if (hasKeyboardFocus (true))
                {
                    g.setColour (c::focusRing);
                    g.drawRoundedRectangle (area.reduced (1.0f), theme::radius::md, 2.0f);
                }

                auto text = getLocalBounds().reduced (14, 6);
                g.setColour (c::text);
                g.setFont (theme::type::ui (13.0f, true));
                g.drawText (name, text.removeFromTop (18), juce::Justification::centredLeft, true);
                g.setColour (c::dim);
                g.setFont (theme::type::ui (12.0f));
                g.drawFittedText (detail, text, juce::Justification::topLeft, 2, 0.9f);
            }

            juce::String name, detail;
            juce::Colour rail;
        };

        juce::OwnedArray<Card> cards;
        ShellTextButton dismiss;
    };
}
