#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace dishsoap
{
    // The computer keyboard as a piano (Keys in the shell bar). The A row
    // plays the naturals from C, W E T Y U O P the sharps between them, and
    // Z and X move an octave down and up. Notes go to a MidiKeyboardState on
    // channel 1.
    //
    // Keys are read, not received: poll() compares the keys held with the
    // notes sounding, so it catches presses and releases whichever window the
    // key events went to. On X11 the keys come from the X server. A plug-in's
    // editor that has taken the keyboard focus (a DrumMachine pad, any
    // button) gets the key events itself, and JUCE's own key table never
    // sees them (DesktopWindowOwnership.h).
    //
    // Notes play while the keyboard focus is in any of the app's windows,
    // plug-in editors included, but not in a Dish Soap text field. Anything
    // held is released when the focus leaves. A plug-in's own text field
    // cannot be told apart from the rest of its editor: with Keys on, typing
    // there plays notes too.
    //
    // Call poll() on every key event the app gets, for the lowest latency.
    // A timer covers the rest: 30 times a second, and every 8 ms while a
    // plug-in's editor has the keyboard, since no key events reach the app
    // then.
    class ComputerKeyboardPlayer : private juce::Timer
    {
    public:
        explicit ComputerKeyboardPlayer (juce::MidiKeyboardState& stateToPlay);

        // Turning it off releases every note it started.
        void setEnabled (bool shouldPlay);
        bool isEnabled() const noexcept { return enabled; }

        void poll();
        void releaseAll();

        int getBaseNote() const noexcept { return baseNote; }
        int getPollIntervalMs() const noexcept { return getTimerInterval(); }

        // Isolated plug-ins' editor windows (native window ids). Worker
        // processes own them, but they count as the app's windows.
        std::function<std::vector<std::uint64_t>()> isolatedEditorWindows;

        static constexpr int pollIntervalMs = 33;
        static constexpr int pluginEditorPollIntervalMs = 8;

    private:
        void timerCallback() override { poll(); }

        juce::MidiKeyboardState& state;
        bool enabled = false;
        int baseNote = 60;                 // C4
        std::map<int, int> sounding;       // key code -> the note it started
        bool octaveDownHeld = false, octaveUpHeld = false;
    };
}
