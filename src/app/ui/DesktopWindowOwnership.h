#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstdint>
#include <vector>

namespace dishsoap::desktop_windows
{
    // Native handle of the window a component's peer draws into (an X11
    // window id on Linux, HWND on Windows, NSView* on macOS); 0 without a peer.
    std::uint64_t nativeWindowId (const juce::Component&);

    // Popped-out plug-in editors are tool windows of the main window: the
    // window manager keeps them above it, but never above other applications.
    //   Linux (X11, and Wayland through XWayland, any window manager):
    //     WM_TRANSIENT_FOR = owner. Set it before the window is shown.
    //   Windows: the owner window (GWLP_HWNDPARENT).
    //   macOS: no owner relation exists between top-level windows, so the
    //     window floats above the app's windows and hides while another
    //     application is active, like a tool palette.
    // `window` must already be on the desktop. Returns false where nothing
    // could be applied (no peer, no X display).
    bool keepAboveOwner (juce::Component& window, const juce::Component& owner);

    // Undo keepAboveOwner's lasting component state before the window is
    // docked back into the app (macOS keeps it always-on-top otherwise).
    void releaseFromOwner (juce::Component& window);

    // JUCE keeps its own front-to-back list of desktop windows, used to find
    // what is under the mouse, and moves a window to its front whenever that
    // window is clicked or activated. The window manager meanwhile keeps owned
    // windows above their owner, so after a click on the owner the two
    // disagree. Re-front the owned window in JUCE's list only: no native
    // raise, no activation, no focus change.
    void restoreAboveInDesktopOrder (juce::Component& window);

    // ── X11 only (each returns false or 0 elsewhere) ─────────────────────────
    // The isolated plug-in worker owns its editor window in another process,
    // so these work on raw window ids.
    bool setOwnerWindowId (std::uint64_t window, std::uint64_t owner);
    std::uint64_t ownerWindowId (std::uint64_t window);

    // XDND (X11 drag and drop) senders look for the outermost window marked
    // XdndAware under the pointer. JUCE marks every window it creates, which
    // hides the plug-in's own drop-aware window inside it; dropping the mark
    // lets a drop reach the plug-in.
    bool stopAcceptingDrops (std::uint64_t window);
    bool acceptsDrops (std::uint64_t window);

    // The top-level window under the pointer in the X server's real stacking
    // order (which knows other processes' windows, unlike JUCE's list),
    // looking past the app's own click-through windows such as a drag's
    // image; and the top-level window that contains a given window.
    std::uint64_t topLevelWindowUnderPointer();
    std::uint64_t topLevelWindowOf (std::uint64_t window);

    // Whether the pointer is over the top-level window containing `window`
    // (which may belong to another process) and nothing covers it there.
    bool isUnderPointer (std::uint64_t window);

    // ── The keyboard ─────────────────────────────────────────────────────────
    // A plug-in's editor runs its own toolkit (each bundled plug-in carries
    // its own copy of JUCE) in a window of its own inside the app's window.
    // Once one of its controls takes the keyboard focus (a DrumMachine pad,
    // any button), key events go to that window. The app's JUCE never sees
    // them, and its KeyPress::isKeyCurrentlyDown keeps reporting the keys as
    // they were.
    enum class KeyboardFocus
    {
        otherApplication,   // another application's window, or none
        appWindow,          // a window the app's JUCE draws: key events reach the app
        pluginEditor        // a plug-in's editor window inside one of the app's
                            // windows, or one of `isolatedEditors` (owned by a
                            // worker process): key events go to the plug-in
    };

    // Where the keyboard focus is (X11). Elsewhere: appWindow while the app
    // is the foreground process, otherApplication otherwise.
    KeyboardFocus keyboardFocus (const std::vector<std::uint64_t>& isolatedEditors = {});

    // The keys held, read in one go from the X server's own record of the
    // keyboard, whichever window the key events went to. Not valid elsewhere
    // than X11: use juce::KeyPress::isKeyCurrentlyDown there.
    class HeldKeys
    {
    public:
        static HeldKeys read();
        bool isValid() const noexcept { return valid; }
        // Key codes as juce::KeyPress has them: 'A' for the A key.
        bool isDown (int keyCode) const;

    private:
        std::array<std::uint8_t, 32> keymap {};
        bool valid = false;
    };

    // After a plug-in's editor has taken the keyboard, a click on the app's
    // own controls in the same window leaves it there: JUCE counts its window
    // as focused while any window inside it is, so it does not ask for the
    // focus again. Space and the other shortcuts then go to the plug-in. This
    // hands the keyboard back to the app's JUCE when a plug-in editor inside
    // `component`'s window holds it (X11; false elsewhere, or when nothing
    // changed).
    bool takeKeyboardFromPluginEditor (const juce::Component& component);

    // Calls takeKeyboardFromPluginEditor on every mouse-down in the app's own
    // windows, for as long as it exists. Clicks on a plug-in's editor go to
    // the plug-in and never reach it.
    class KeyboardReclaimer final : private juce::MouseListener
    {
    public:
        KeyboardReclaimer();
        ~KeyboardReclaimer() override;

    private:
        void mouseDown (const juce::MouseEvent&) override;
    };
}
