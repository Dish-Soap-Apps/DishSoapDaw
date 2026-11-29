#include "ComputerKeyboardPlayer.h"

#include "DesktopWindowOwnership.h"

namespace dishsoap
{
    ComputerKeyboardPlayer::ComputerKeyboardPlayer (juce::MidiKeyboardState& stateToPlay)
        : state (stateToPlay)
    {
    }

    void ComputerKeyboardPlayer::setEnabled (bool shouldPlay)
    {
        enabled = shouldPlay;
        if (enabled)
        {
            startTimer (pollIntervalMs);
        }
        else
        {
            stopTimer();
            releaseAll();
        }
    }

    void ComputerKeyboardPlayer::releaseAll()
    {
        for (const auto& [key, note] : sounding)
            state.noteOff (1, note, 0.0f);
        sounding.clear();
        octaveDownHeld = octaveUpHeld = false;
    }

    void ComputerKeyboardPlayer::poll()
    {
        if (! enabled)
            return;

        using desktop_windows::KeyboardFocus;
        const auto focus = desktop_windows::keyboardFocus (
            isolatedEditorWindows != nullptr ? isolatedEditorWindows() : std::vector<std::uint64_t> {});

        // No key events reach the app while a plug-in's editor has the
        // keyboard, so only the timer sees the keys: keep it quick then.
        if (const auto interval = focus == KeyboardFocus::pluginEditor ? pluginEditorPollIntervalMs
                                                                       : pollIntervalMs;
            getTimerInterval() != interval)
            startTimer (interval);

        // Another application's keys are never played, and a text field of
        // the app's keeps its letters. The JUCE focus only says which field
        // is focused while the keyboard is in a window JUCE draws.
        const auto typingInTextField = focus == KeyboardFocus::appWindow
            && dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr;
        if (focus == KeyboardFocus::otherApplication || typingInTextField)
        {
            releaseAll();
            return;
        }

        const auto held = desktop_windows::HeldKeys::read();
        const auto isDown = [&held] (int keyCode)
        {
            return held.isValid() ? held.isDown (keyCode) : juce::KeyPress::isKeyCurrentlyDown (keyCode);
        };

        const bool octaveDown = isDown ('Z');
        const bool octaveUp   = isDown ('X');
        if (octaveDown && ! octaveDownHeld) baseNote = juce::jmax (0,   baseNote - 12);
        if (octaveUp   && ! octaveUpHeld)   baseNote = juce::jmin (108, baseNote + 12);
        octaveDownHeld = octaveDown;
        octaveUpHeld = octaveUp;

        // Two-row piano: A row = naturals, W/E/T/Y/U/O/P = sharps.
        static constexpr std::pair<int, int> layout[] = {
            { 'A', 0 }, { 'W', 1 }, { 'S', 2 }, { 'E', 3 }, { 'D', 4 }, { 'F', 5 },
            { 'T', 6 }, { 'G', 7 }, { 'Y', 8 }, { 'H', 9 }, { 'U', 10 }, { 'J', 11 },
            { 'K', 12 }, { 'O', 13 }, { 'L', 14 }, { 'P', 15 } };

        for (const auto& [keyCode, semitones] : layout)
        {
            const bool down = isDown (keyCode);
            const auto found = sounding.find (keyCode);
            if (down && found == sounding.end())
            {
                const int note = juce::jlimit (0, 127, baseNote + semitones);
                state.noteOn (1, note, 0.8f);
                sounding[keyCode] = note;
            }
            else if (! down && found != sounding.end())
            {
                state.noteOff (1, found->second, 0.0f);
                sounding.erase (found);
            }
        }
    }
}
