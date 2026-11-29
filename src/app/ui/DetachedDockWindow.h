#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "theme/Tokens.h"

#include <functional>
#include <memory>
#include <utility>

namespace dishsoap
{
    // A real desktop window around one of MainComponent's live dock panels.
    // The panel remains owned by MainComponent; Content only re-parents it.
    class DetachedDockWindow final : public juce::DocumentWindow,
                                     private juce::Timer
    {
    public:
        DetachedDockWindow (const juce::String& panelName,
                            juce::Component& panel,
                            juce::Rectangle<int> defaultBounds,
                            const juce::String& savedState,
                            std::function<void()> redock,
                            std::function<void (juce::String)> stateChanged)
            : DocumentWindow (juce::String::fromUTF8 ("Dish Soap — ") + panelName,
                              theme::colour::surface,
                              DocumentWindow::closeButton | DocumentWindow::minimiseButton),
              redockCallback (std::move (redock)),
              stateCallback (std::move (stateChanged))
        {
            setUsingNativeTitleBar (false);   // themed JUCE chrome on every platform
            setResizable (true, true);
            setResizeLimits (480, 260, 10000, 10000);
            setContentOwned (new Content (panelName, panel, [this] { requestRedock(); }), true);
            setBounds (defaultBounds);
            if (savedState.isNotEmpty())
                restoreWindowStateFromString (savedState);   // JUCE clamps stale/off-screen displays
            ready = true;
            setVisible (true);
            toFront (true);

            scaleNotifier = std::make_unique<juce::NativeScaleFactorNotifier> (
                this, [safe = juce::Component::SafePointer<DetachedDockWindow> (this)] (float)
                {
                    if (safe != nullptr)
                    {
                        safe->sendLookAndFeelChange();
                        safe->repaint();
                    }
                });
        }

        void closeButtonPressed() override { requestRedock(); }

        std::function<bool (const juce::KeyPress&)> onUnhandledKey;
        std::function<void()> onKeyStateChanged;

        bool keyPressed (const juce::KeyPress& key) override
        {
            return onUnhandledKey ? onUnhandledKey (key) : false;
        }

        bool keyStateChanged (bool) override
        {
            if (onKeyStateChanged) onKeyStateChanged();
            return false;
        }

        void lookAndFeelChanged() override
        {
            DocumentWindow::lookAndFeelChanged();
            setBackgroundColour (theme::colour::surface);
        }

        void moved() override { scheduleStatePublish(); }
        void resized() override
        {
            DocumentWindow::resized();
            scheduleStatePublish();
        }

    private:
        class Content final : public juce::Component
        {
        public:
            Content (const juce::String& panelName, juce::Component& panelToHost,
                     std::function<void()> redock)
                : panel (panelToHost)
            {
                setOpaque (true);
                title.setText (panelName + " follows the current project", juce::dontSendNotification);
                title.setTooltip (title.getText());
                title.setMinimumHorizontalScale (0.75f);
                title.setFont (theme::type::caption());
                title.setColour (juce::Label::textColourId, theme::colour::dim);
                title.setInterceptsMouseClicks (false, false);
                addAndMakeVisible (title);

                redockButton.setTooltip ("Return this panel to the main window");
                redockButton.onClick = [cb = std::move (redock)] { cb(); };
                addAndMakeVisible (redockButton);
                addAndMakeVisible (panel);
            }

            void paint (juce::Graphics& g) override
            {
                theme::chrome::studioBed (g, getLocalBounds().toFloat());
                auto bar = getLocalBounds().removeFromTop (32).toFloat();
                theme::chrome::bar (g, bar, theme::colour::surface2);
                g.setGradientFill ({ theme::colour::accent2.withAlpha (0.52f), 0.0f, 31.0f,
                                     theme::colour::accent.withAlpha (0.18f), (float) getWidth(),
                                     31.0f, false });
                g.fillRect (0, 31, getWidth(), 1);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                auto bar = r.removeFromTop (32).reduced (8, 3);
                redockButton.setBounds (bar.removeFromRight (82));
                title.setBounds (bar);
                panel.setBounds (r);
            }

            void lookAndFeelChanged() override
            {
                title.setColour (juce::Label::textColourId, theme::colour::dim);
                repaint();
            }

        private:
            juce::Component& panel;
            juce::Label title;
            juce::TextButton redockButton { "Re-dock" };
        };

        void requestRedock()
        {
            if (redockPending) return;
            redockPending = true;
            stopTimer();
            if (ready && stateCallback)
                stateCallback (getWindowStateAsString());
            if (redockCallback)
                juce::MessageManager::callAsync ([cb = redockCallback] { cb(); });
        }

        void scheduleStatePublish()
        {
            if (ready)
                startTimer (250);
        }

        void timerCallback() override
        {
            stopTimer();
            if (stateCallback)
                stateCallback (getWindowStateAsString());
        }

        bool ready = false;
        bool redockPending = false;
        std::function<void()> redockCallback;
        std::function<void (juce::String)> stateCallback;
        std::unique_ptr<juce::NativeScaleFactorNotifier> scaleNotifier;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DetachedDockWindow)
    };
}
