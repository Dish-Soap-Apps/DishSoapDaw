#pragma once

#include "../io/VocalBackgroundWork.h"
#include "theme/Tokens.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace dishsoap
{
    template <typename Result>
    class VocalWorkPanel final : public juce::Component, private juce::Timer
    {
    public:
        std::function<void (std::unique_ptr<Result>, juce::String)> onComplete;

        VocalWorkPanel (juce::String title, std::function<Result (vocal_background::Context&)> operation)
            : progressBar (displayedProgress)
        {
            setTitle (title);
            setWantsKeyboardFocus (true);
            message.setText (title, juce::dontSendNotification);
            message.setFont (theme::type::body());
            message.setJustificationType (juce::Justification::centred);
            progressBar.setTitle ("Vocal processing progress");
            cancelButton.setTooltip ("Cancel this operation without changing the project (Escape)");
            cancelButton.onClick = [this] { finish ({}, "Vocal operation cancelled."); };
            addAndMakeVisible (message);
            addAndMakeVisible (progressBar);
            addAndMakeVisible (cancelButton);
            setSize (480, 150);
            work.start (std::move (operation));
            startTimerHz (24);
        }
        ~VocalWorkPanel() override { stopTimer(); work.cancel(); }
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key != juce::KeyPress::escapeKey) return false;
            finish ({}, "Vocal operation cancelled.");
            return true;
        }
        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
            g.setColour (theme::colour::line);
            g.drawRect (getLocalBounds());
        }
        void resized() override
        {
            auto area = getLocalBounds().reduced (16);
            message.setBounds (area.removeFromTop (34));
            area.removeFromTop (6);
            progressBar.setBounds (area.removeFromTop (22));
            cancelButton.setBounds (area.removeFromBottom (28).withSizeKeepingCentre (100, 28));
        }
        // Same non-blocking completion pump used by the timer; available to
        // headless integration callers without opening a native window.
        void poll()
        {
            displayedProgress = work.progress();
            if (work.done())
            {
                auto error = work.error();
                finish (work.take(), error);
            }
        }
    private:
        void timerCallback() override { poll(); }
        void finish (std::unique_ptr<Result> result, juce::String error)
        {
            stopTimer();
            work.clear();
            auto callback = std::move (onComplete);
            if (callback) callback (std::move (result), std::move (error));
            // The callback may destroy this panel. No member access afterward.
        }
        double displayedProgress = 0.0;
        juce::Label message;
        juce::ProgressBar progressBar;
        juce::TextButton cancelButton { "Cancel" };
        vocal_background::Work<Result> work;
    };
}
