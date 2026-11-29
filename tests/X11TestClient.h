#pragma once

#include <juce_graphics/juce_graphics.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>

// A second X11 connection for native window tests. It plays the part of a
// plug-in's own toolkit (which, in Dish Soap, is a separate copy of JUCE with
// its own X connection): it creates drop-aware windows inside the app's
// windows and answers the XDND (X11 drag and drop) protocol. It can also fake
// real mouse input through XTest, which drives the app exactly as a user does.
//
// Linux only. Kept in its own file so X11's macros never meet app headers.
namespace x11_test
{
    // Waits until the X server has handled every request the app's own
    // (JUCE's) connection has sent so far.
    void syncAppDisplay();

    // JUCE installs an X error handler that logs and carries on, but only in
    // a standalone app; without it Xlib ends the process on the first error.
    // Gives the test process the app's behaviour.
    void ignoreXErrorsLikeTheApp();

    // A desktop session's window manager and toolkits create the standard
    // window-manager atoms (WM_PROTOCOLS and the like); a bare Xvfb server
    // has none, and JUCE writes some of them unchecked on titled windows,
    // which ends processes without an X error handler (the plug-in worker).
    void createDesktopAtoms();

    struct DropRecord
    {
        bool entered = false, positioned = false, dropped = false, left = false;
        std::uint64_t source = 0;      // the sender's window, from XdndEnter
        int positions = 0;
        unsigned long dropTime = 0;
    };

    class ForeignClient
    {
    public:
        // nullptr without an X display.
        static std::unique_ptr<ForeignClient> open();
        ~ForeignClient();

        // A child window of `parent` (any client's window) that accepts drops.
        std::uint64_t createDropAwareChild (std::uint64_t parent, int x, int y, int w, int h);
        bool isMapped (std::uint64_t window);
        bool hasProperty (std::uint64_t window, const char* atomName);
        // Physical screen pixels.
        juce::Rectangle<int> screenBounds (std::uint64_t window);
        // Moves another client's top-level window, as a window manager would
        // when the user drags its title bar (physical pixels).
        void moveWindow (std::uint64_t window, int screenX, int screenY);
        // False while another client (the app, mid-drag) holds the pointer.
        bool canGrabPointer (std::uint64_t window);

        // Read pending events: records XDND messages and accepts every
        // position (XdndStatus) while acceptDrops is set.
        void pump();
        bool acceptDrops = true;
        DropRecord record (std::uint64_t window) const;

        // After a drop: ask the source for its text/uri-list, as a receiving
        // toolkit does, pumping the app (which owns the selection) meanwhile.
        juce::String fetchDroppedUriList (std::uint64_t window, const std::function<void()>& pumpApp,
                                          int timeoutMs = 3000);
        void finishDrop (std::uint64_t window);

        // XTest (libXtst, loaded at run time): false when unavailable.
        bool canFakeInput() const noexcept;
        void moveTo (int screenX, int screenY);
        void press();
        void release();

        // Keys, by the character on them ('a'), as typed on the keyboard.
        bool canFakeKeys() const noexcept;
        void pressKey (char key);
        void releaseKey (char key);
        // The X server's own record of the keyboard, whichever client the
        // keys went to.
        bool isKeyDownOnServer (char key);
        // The window holding the keyboard focus (0 for none).
        std::uint64_t inputFocus();
        // Moves the keyboard focus, as a window manager does when the user
        // clicks a window.
        void setInputFocus (std::uint64_t window);

        // A top-level window of this client's own: another application's.
        std::uint64_t createTopLevelWindow (int screenX, int screenY, int w, int h);
        void destroyWindow (std::uint64_t window);

    private:
        ForeignClient();
        void handle (const void* event);
        struct Impl;
        std::unique_ptr<Impl> impl;
        std::map<std::uint64_t, DropRecord> records;
    };
}
