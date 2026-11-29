#pragma once

#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

#include "theme/BrandArt.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    // The rail down the left edge of the main window: the main menu, the three
    // workspaces, the Sounds / Devices side panel and the computer-keyboard
    // toggle. Each item is an icon over a label at theme::metrics::railItem
    // tall, so every one is a full-size press target and none needs a tooltip
    // to be understood.
    //
    // The rail holds no state of its own. MainComponent tells it what is
    // showing and it reports presses back.
    class ShellRail : public juce::Component
    {
    public:
        std::function<void()>      onMenu;
        std::function<void (int)>  onViewChange;   // 0 Arrange, 1 Mix, 2 Edit
        std::function<void (int)>  onSidePanel;    // 0 Sounds, 1 Devices: pressed (opens, or closes if showing)
        std::function<void (bool)> onKeys;         // the state being asked for
        std::function<void()>      onAgent;

        ShellRail()
        {
            setTitle ("Workspaces and panels");
            setFocusContainerType (FocusContainerType::focusContainer);

            menu.logo = brand::markSmall();   // drawn at 26 px: the cut made for small sizes
            add (menu,    "Menu",    {}, "Menus: File, Edit, Track, Help");
            add (arrange, "Arrange", icons::arrange(), "Arrange: build the song on the timeline");
            add (mix,     "Mix",     icons::mix(),     "Mix: give the channels the whole window");
            add (edit,    "Edit",    icons::edit(),    "Edit: give the MIDI editor the whole window");
            add (sounds,  "Sounds",  icons::sounds(),  "Browse samples, presets and saved collections");
            add (devices, "Devices", icons::devices(), "Show the selected track's channel controls and devices");
            add (agent,   "Agent",   icons::agent(),   {});
            add (keys,    "Keys",    icons::keys(),
                 "Play the active MIDI track from the computer keyboard (Z/X = octave)");
            agent.setVisible (false);
            menu.setTitle ("Main menu");
            agent.setTitle ("Agent access");

            menu.onClick    = [this] { if (onMenu) onMenu(); };
            arrange.onClick = [this] { if (onViewChange) onViewChange (0); };
            mix.onClick     = [this] { if (onViewChange) onViewChange (1); };
            edit.onClick    = [this] { if (onViewChange) onViewChange (2); };
            sounds.onClick  = [this] { if (onSidePanel) onSidePanel (0); };
            devices.onClick = [this] { if (onSidePanel) onSidePanel (1); };
            keys.onClick    = [this] { if (onKeys) onKeys (! keys.getToggleState()); };
            agent.onClick   = [this] { if (onAgent) onAgent(); };
        }

        // Which workspace is showing: 0 Arrange, 1 Mix, 2 Edit.
        void setView (int view)
        {
            arrange.setOn (view == 0);
            mix.setOn (view == 1);
            edit.setOn (view == 2);
        }

        // Which side panel is showing: 0 Sounds, 1 Devices, anything else none.
        void setSidePanel (int panel)
        {
            sounds.setOn (panel == 0);
            devices.setOn (panel == 1);
        }

        // The side panel belongs to Arrange and Mix; elsewhere its items rest.
        void setSidePanelEnabled (bool enabled)
        {
            sounds.setEnabled (enabled);
            devices.setEnabled (enabled);
        }

        void setKeysOn (bool on)   { keys.setOn (on); }

        // The agent item only appears while agent access is listening.
        void setAgent (bool listening, bool connected, const juce::String& tooltip)
        {
            agent.setOn (connected);
            agent.setTooltip (tooltip);
            if (agent.isVisible() != listening)
            {
                agent.setVisible (listening);
                resized();
            }
        }

        juce::Component& menuAnchor() noexcept    { return menu; }
        juce::Component& agentAnchor() noexcept   { return agent; }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            g.fillAll (c::surface);
            g.setColour (c::line);
            g.fillRect (getWidth() - 1, 0, 1, getHeight());
            for (const int y : dividers)
                g.fillRect ((getWidth() - 32) / 2, y, 32, 1);
        }

        void resized() override
        {
            namespace m = theme::metrics;
            namespace s = theme::space;
            const int inset = s::xs;
            const int gap = s::xs;
            auto r = getLocalBounds().reduced (inset, 0);
            r.removeFromTop (6);
            r.removeFromBottom (s::sm);
            dividers.clear();

            auto place = [&] (Item& item)
            {
                item.setBounds (r.removeFromTop (m::railItem));
                r.removeFromTop (gap);
            };
            auto divide = [&]
            {
                dividers.push_back (r.getY() + 2);
                r.removeFromTop (5 + gap);
            };

            place (menu);
            divide();
            place (arrange);
            place (mix);
            place (edit);
            divide();
            place (sounds);
            place (devices);

            keys.setBounds (r.removeFromBottom (m::railItem));
            r.removeFromBottom (gap);
            if (agent.isVisible())
                agent.setBounds (r.removeFromBottom (m::railItem));
        }

    private:
        // 24 x 24 outline icons, drawn with a round 1.75 px stroke.
        struct icons
        {
            static juce::Path svg (const char* d)   { return juce::Drawable::parseSVGPath (d); }

            static juce::Path arrange()
            {
                juce::Path p;
                p.addRoundedRectangle (3.0f, 4.5f, 11.0f, 4.0f, 1.5f);
                p.addRoundedRectangle (8.0f, 10.0f, 13.0f, 4.0f, 1.5f);
                p.addRoundedRectangle (3.0f, 15.5f, 8.0f, 4.0f, 1.5f);
                return p;
            }
            static juce::Path mix()      { return svg ("M6 4v16M12 4v16M18 4v16M3.5 14.5h5M9.5 8.5h5M15.5 12h5"); }
            static juce::Path edit()     { return svg ("M4 20l1-4.2L16.3 4.5a2.1 2.1 0 0 1 3 3L8.2 19zM14.5 6.5l3 3"); }
            static juce::Path sounds()   { return svg ("M4 10v4M8 6v12M12 3v18M16 7v10M20 10v4"); }
            static juce::Path devices()
            {
                juce::Path p;
                p.addRoundedRectangle (3.5f, 4.5f, 17.0f, 6.0f, 1.5f);
                p.addRoundedRectangle (3.5f, 13.5f, 17.0f, 6.0f, 1.5f);
                p.addPath (svg ("M12 10.5v3"));
                return p;
            }
            static juce::Path keys()
            {
                juce::Path p;
                p.addRoundedRectangle (3.0f, 5.0f, 18.0f, 14.0f, 2.0f);
                p.addPath (svg ("M9 12v7M15 12v7M7.5 5v7h3V5M13.5 5v7h3V5"));
                return p;
            }
            static juce::Path agent()
            {
                juce::Path p;
                p.addRoundedRectangle (7.0f, 7.0f, 10.0f, 10.0f, 2.0f);
                p.addPath (svg ("M10 3v4M14 3v4M10 17v4M14 17v4M3 10h4M3 14h4M17 10h4M17 14h4"));
                return p;
            }
        };

        // One rail item: an icon (or the brand mark) over a label.
        class Item : public juce::Button
        {
        public:
            Item() : juce::Button ({}) {}

            juce::Path icon;
            std::unique_ptr<juce::Drawable> logo;

            void setOn (bool shouldBeOn)
            {
                if (getToggleState() != shouldBeOn)
                    setToggleState (shouldBeOn, juce::dontSendNotification);
            }

            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                namespace c = theme::colour;
                const bool on = getToggleState();
                const auto area = getLocalBounds().toFloat();
                const float alpha = isEnabled() ? 1.0f : 0.38f;

                if (on)
                    g.setColour (c::accent.withAlpha (0.18f));
                else if (isEnabled() && (over || down))
                    g.setColour (c::surface3);
                else
                    g.setColour (juce::Colours::transparentBlack);
                g.fillRoundedRectangle (area, theme::radius::lg);

                if (hasKeyboardFocus (true))
                {
                    g.setColour (c::focusRing);
                    g.drawRoundedRectangle (area.reduced (1.0f), theme::radius::lg, 2.0f);
                }

                const auto ink = (on || over ? c::text : c::dim).withMultipliedAlpha (alpha);
                const float iconSize = 22.0f;
                const float labelHeight = 14.0f;
                const float top = area.getY() + (area.getHeight() - iconSize - 3.0f - labelHeight) * 0.5f;
                const juce::Rectangle<float> iconArea (area.getCentreX() - iconSize * 0.5f, top, iconSize, iconSize);

                if (logo != nullptr)
                {
                    logo->drawWithin (g, iconArea.expanded (2.0f), juce::RectanglePlacement::centred, alpha);
                }
                else
                {
                    const float scale = iconSize / 24.0f;
                    auto shape = icon;
                    shape.applyTransform (juce::AffineTransform::scale (scale)
                                              .translated (iconArea.getX(), iconArea.getY()));
                    g.setColour ((on ? c::accent2 : ink).withMultipliedAlpha (on ? alpha : 1.0f));
                    g.strokePath (shape, juce::PathStrokeType (1.75f, juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
                }

                g.setColour (ink);
                g.setFont (theme::type::ui (11.0f));
                g.drawText (getButtonText(),
                            juce::Rectangle<float> (area.getX(), iconArea.getBottom() + 3.0f,
                                                    area.getWidth(), labelHeight),
                            juce::Justification::centred, false);
            }
        };

        void add (Item& item, const juce::String& label, juce::Path icon, const juce::String& tooltip)
        {
            item.setButtonText (label);
            item.setTitle (label);
            item.icon = std::move (icon);
            item.setTooltip (tooltip);
            item.setWantsKeyboardFocus (true);
            addAndMakeVisible (item);
        }

        Item menu, arrange, mix, edit, sounds, devices, agent, keys;
        std::vector<int> dividers;
    };
}
