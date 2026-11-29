#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <utility>
#include "theme/Tokens.h"

namespace dishsoap
{
    // Semantic button hierarchy shared by dialogs and utility panels. The role
    // survives live theme changes, unlike one-off constructor colour overrides.
    enum class ActionRole { secondary, primary, quiet, danger, quietDanger };

    inline juce::Colour actionInkFor (juce::Colour fill)
    {
        return fill.getPerceivedBrightness() >= 0.48f ? juce::Colours::black
                                                       : juce::Colours::white;
    }

    inline void applyActionRole (juce::Button& button, ActionRole role)
    {
        namespace c = theme::colour;
        auto fill = c::surface3;
        auto ink = c::text;

        switch (role)
        {
            case ActionRole::primary:     fill = c::accent; ink = c::accentInk; break;
            case ActionRole::danger:      fill = c::rec; ink = actionInkFor (c::rec); break;
            case ActionRole::quiet:       fill = juce::Colours::transparentBlack; ink = c::dim; break;
            case ActionRole::quietDanger: fill = juce::Colours::transparentBlack; ink = c::rec; break;
            case ActionRole::secondary:   break;
        }

        button.setColour (juce::TextButton::buttonColourId, fill);
        button.setColour (juce::TextButton::textColourOffId, ink);
        button.setColour (juce::TextButton::buttonOnColourId,
                          role == ActionRole::danger ? c::rec : c::accent);
        button.setColour (juce::TextButton::textColourOnId,
                          role == ActionRole::danger ? actionInkFor (c::rec) : c::accentInk);
    }

    class ActionButton : public juce::TextButton
    {
    public:
        explicit ActionButton (juce::String text = {},
                               ActionRole initialRole = ActionRole::secondary)
            : juce::TextButton (std::move (text)), role (initialRole)
        {
            applyActionRole (*this, role);
        }

        void setRole (ActionRole newRole)
        {
            role = newRole;
            applyActionRole (*this, role);
            repaint();
        }

        ActionRole getRole() const noexcept { return role; }
        void lookAndFeelChanged() override { applyActionRole (*this, role); }

    private:
        ActionRole role;
    };

    inline void applyAlertActionRole (juce::AlertWindow& window,
                                      const juce::String& buttonName,
                                      ActionRole role)
    {
        if (auto* button = window.getButton (buttonName))
            applyActionRole (*button, role);
    }
}
