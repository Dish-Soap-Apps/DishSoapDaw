#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include <memory>
#include "theme/Tokens.h"
#include "theme/BrandArt.h"
#include "StartCards.h"

namespace dishsoap
{
    // The first-run welcome: the brand mark + a one-click
    // starter-template chooser, so a beginner lands on something playable
    // instead of a blank document. Also reachable any time via "New...".
    class WelcomePanel : public juce::Component
    {
    public:
        // Fired with a template id ("blank"|"electronic"|"band"|"podcast"); the
        // owner applies it (ProjectModel::newFromTemplate) and closes the dialog.
        std::function<void (juce::String)> onChoose;

        WelcomePanel()
        {
            namespace c = theme::colour;

            logo = brand::icon();

            addAndMakeVisible (title);
            title.setText ("Welcome to Dish Soap DAW", juce::dontSendNotification);
            title.setFont (theme::type::ui (21.0f, true));
            title.setColour (juce::Label::textColourId, c::text);

            addAndMakeVisible (subtitle);
            subtitle.setText ("Pick a starting point - you can change anything later.",
                              juce::dontSendNotification);
            subtitle.setFont (theme::type::ui (13.0f));
            subtitle.setColour (juce::Label::textColourId, c::dim);

            for (const auto& starter : starterTemplates())
                addRow (starter.id, starter.name, starter.description);

            setSize (560, 430);
        }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            theme::chrome::studioBed (g, getLocalBounds().toFloat());

            auto layout = getLocalBounds().reduced (theme::space::lg);
            auto header = layout.removeFromTop (54).expanded (8, 5).toFloat();
            g.setGradientFill ({ c::surface3.brighter (0.045f), header.getX(), header.getY(),
                                 c::surface2, header.getRight(), header.getY(), false });
            g.fillRoundedRectangle (header, theme::radius::md);
            g.setColour (c::line);
            g.drawRoundedRectangle (header, theme::radius::md, 1.0f);

            layout.removeFromTop (theme::space::md);
            const juce::Colour rails[] { c::accent2, c::tDrum, c::tBass, c::tVox };
            for (int i = 0; i < (int) rows.size(); ++i)
            {
                auto row = layout.removeFromTop (62).toFloat();
                g.setGradientFill ({ c::surface2.brighter (0.035f), row.getX(), row.getY(),
                                     c::surface.darker (0.02f), row.getRight(), row.getY(), false });
                g.fillRoundedRectangle (row, theme::radius::md);
                g.setColour (c::line);
                g.drawRoundedRectangle (row, theme::radius::md, 1.0f);
                g.setColour (rails[i].withAlpha (0.82f));
                g.fillRoundedRectangle (row.getX() + 1.0f, row.getY() + 6.0f,
                                        3.0f, row.getHeight() - 12.0f, 1.5f);
                layout.removeFromTop (theme::space::xs);
            }
            if (logo != nullptr)
                logo->drawWithin (g, iconBounds, juce::RectanglePlacement::centred, 1.0f);
        }

        void resized() override
        {
            namespace sp = theme::space;
            auto r = getLocalBounds().reduced (sp::lg);

            auto header = r.removeFromTop (54);
            iconBounds = header.removeFromLeft (54).toFloat();
            header.removeFromLeft (sp::md);
            title.setBounds (header.removeFromTop (30));
            subtitle.setBounds (header.removeFromTop (20));

            r.removeFromTop (sp::md);
            for (auto& row : rows)
            {
                auto line = r.removeFromTop (62);
                row->button.setBounds (line.removeFromLeft (150).reduced (0, sp::sm));
                line.removeFromLeft (sp::md);
                row->desc.setBounds (line);
                r.removeFromTop (sp::xs);
            }
        }

    private:
        struct Row
        {
            juce::String id;
            juce::TextButton button;
            juce::Label      desc;
        };

        void addRow (const juce::String& id, const juce::String& name, const juce::String& description)
        {
            auto row = std::make_unique<Row>();
            row->id = id;

            row->button.setButtonText (name);
            row->button.onClick = [this, id] { if (onChoose) onChoose (id); };
            addAndMakeVisible (row->button);

            row->desc.setText (description, juce::dontSendNotification);
            row->desc.setFont (theme::type::ui (13.0f));
            row->desc.setColour (juce::Label::textColourId, theme::colour::dim);
            row->desc.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (row->desc);

            rows.push_back (std::move (row));
        }

        std::unique_ptr<juce::Drawable> logo;
        juce::Rectangle<float> iconBounds;
        juce::Label title, subtitle;
        std::vector<std::unique_ptr<Row>> rows;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WelcomePanel)
    };
}
