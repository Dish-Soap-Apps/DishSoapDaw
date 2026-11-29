#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"
#include "WindowChrome.h"
#include "FloatingWindowLayout.h"
#include <functional>
#include <memory>

namespace dishsoap
{
    // A draggable, closable IN-APP window (a child of MainComponent's floating
    // layer) that wraps an arbitrary content Component — so every Dish Soap panel
    // (settings, about, plugin browser, FX chain, …) overlays the app instead of
    // popping a native OS window. Same in-app model as PluginWindow, generalised.
    //
    // Lifetime: set `onClose` to remove + delete the window (deleting it also
    // deletes the owned content). The X button and a host-driven close both route
    // through it.
    class FloatingWindow : public juce::Component
    {
    public:
        // Tall enough for a full-size close button and to take hold of when
        // dragging the window.
        static constexpr int kTitleH = theme::metrics::controlLarge;

        std::function<void()> onClose;   // host sets this to retire the window

        FloatingWindow (const juce::String& titleText,
                        std::unique_ptr<juce::Component> contentToOwn)
            : content (std::move (contentToOwn))
        {
            // Opaque: paint() fills every pixel below. This lets JUCE clip this
            // window OUT when a window beneath it repaints — without it, a lower
            // window's pixels (plugin meters, etc.) bleed up through this one.
            setOpaque (true);
            setTitle (titleText);
            setDescription ("Dish Soap dialog window");
            setFocusContainerType (FocusContainerType::keyboardFocusContainer);
            shadower.setOwner (this);   // soft elevation over the flat workspace
            addAndMakeVisible (titleBar);
            titleBar.title.setText (titleText, juce::dontSendNotification);
            titleBar.title.setTooltip (titleText);
            titleBar.title.setMinimumHorizontalScale (0.75f);
            titleBar.closeButton.onClick = [this]
            {
                // Defer so we're not torn down inside our child button's handler.
                if (onClose)
                    juce::MessageManager::callAsync ([cb = onClose] { cb(); });
            };
            if (content != nullptr)
            {
                preferredSize = { content->getWidth(), content->getHeight() + kTitleH };
                addAndMakeVisible (*content);
            }
        }

        juce::Component* getContent() const { return content.get(); }

        // Reapply the natural size on every host resize/zoom. In particular,
        // the close button must not remain outside a newly smaller host.
        void constrainToArea (juce::Rectangle<int> area)
        {
            auto& animator = juce::Desktop::getInstance().getAnimator();
            if (animator.isAnimating (this))
            {
                animator.cancelAnimation (this, false);
                setAlpha (1.0f);
            }
            setBounds (fitFloatingPanel (getBounds(), preferredSize, area));
        }

        void mouseDown (const juce::MouseEvent&) override { toFront (true); }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
            g.setColour (theme::colour::line);
            g.drawRect (getLocalBounds(), 1);
            g.setColour (juce::Colours::white.withAlpha (0.035f));
            g.drawRect (getLocalBounds().reduced (1), 1);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            titleBar.setBounds (r.removeFromTop (kTitleH));
            if (content != nullptr)
                content->setBounds (r);
        }

    private:
        struct TitleBar : public juce::Component
        {
            juce::Label       title;
            CloseGlyphButton  closeButton;

            TitleBar()
            {
                addAndMakeVisible (title);
                title.setColour (juce::Label::textColourId, theme::colour::text);
                title.setFont (theme::type::heading());
                title.setInterceptsMouseClicks (false, false);
                addAndMakeVisible (closeButton);
            }

            void lookAndFeelChanged() override
            {
                title.setColour (juce::Label::textColourId, theme::colour::text);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                theme::chrome::bar (g, getLocalBounds().toFloat(), theme::colour::surface2);
                g.setGradientFill ({ theme::colour::accent2, 0.0f, 0.0f,
                                     theme::colour::accent, (float) getWidth(), 0.0f, false });
                g.fillRect (0.0f, 0.0f, (float) getWidth(), 2.0f);
                g.setColour (theme::colour::accent2.withAlpha (0.20f));
                g.fillEllipse (8.0f, (float) getHeight() * 0.5f - 3.5f, 7.0f, 7.0f);
                // Hairline shadow under the bar separates it from the content.
                g.setColour (theme::colour::line);
                g.fillRect (0, getHeight() - 1, getWidth(), 1);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                closeButton.setBounds (r.removeFromRight (kTitleH).reduced (4));
                title.setBounds (r.withTrimmedLeft (18));
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                if (auto* win = getParentComponent())
                {
                    win->toFront (true);
                    dragger.startDraggingComponent (win, e);
                }
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                auto* win = getParentComponent();
                if (win == nullptr)
                    return;

                dragger.dragComponent (win, e, nullptr);

                if (auto* host = win->getParentComponent())
                {
                    auto b = win->getBounds();
                    b.setX (juce::jlimit (24 - b.getWidth(), host->getWidth() - 24, b.getX()));
                    b.setY (juce::jlimit (0, host->getHeight() - kTitleH, b.getY()));
                    win->setBounds (b);
                }
            }

            juce::ComponentDragger dragger;
        };

        TitleBar titleBar;
        std::unique_ptr<juce::Component> content;
        juce::Point<int> preferredSize { 520, 452 };

        // Soft drop shadow so the window lifts off the flat workspace.
        juce::DropShadower shadower { juce::DropShadow (theme::colour::shadow, 22, { 0, 7 }) };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FloatingWindow)
    };
}
