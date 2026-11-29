#pragma once

#include <functional>
#include <juce_events/juce_events.h>

namespace dishsoap
{
    // The app's one-line status message, separated from the widget that shows
    // it. MainComponent posts here from a couple of hundred places and reads
    // the last message back as an error summary for exports and agent replies,
    // so the message has to outlive whatever is on screen. Where it is shown
    // (a line along the bottom, or a short-lived toast) is the listener's
    // business.
    //
    // setText keeps juce::Label's signature on purpose, so call sites written
    // against the old label keep compiling unchanged.
    class StatusLine
    {
    public:
        void setText (const juce::String& newText, juce::NotificationType)
        {
            // Always told, even when the words repeat: doing the same thing
            // twice should confirm it twice.
            text = newText;
            if (onChange != nullptr)
                onChange (text);
        }

        // Replace the remembered message without telling the listener: for
        // the standing summary (device, tracks, file) that used to sit in the
        // status bar between messages and is not news.
        void setTextQuietly (const juce::String& newText)   { text = newText; }

        const juce::String& getText() const noexcept   { return text; }

        // Called on the message thread with the new message whenever it changes.
        std::function<void (const juce::String&)> onChange;

    private:
        juce::String text;
    };
}
