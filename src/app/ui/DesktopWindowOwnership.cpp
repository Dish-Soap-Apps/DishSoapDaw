// X11 calls go through JUCE's own loaded libX11 symbols (JUCE opens libX11 at
// run time), so the app gains no link dependency. These headers must be
// requested before the first juce_gui_basics include in this file.
#if defined (__linux__) || defined (__FreeBSD__) || defined (__NetBSD__) || defined (__OpenBSD__)
 #define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1
#endif

#include "DesktopWindowOwnership.h"

#include <algorithm>
#include <cstring>
#include <vector>

#if JUCE_LINUX || JUCE_BSD
 #include <dlfcn.h>
#elif JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#elif JUCE_MAC
 #include <objc/message.h>
 #include <objc/runtime.h>
#endif

namespace dishsoap::desktop_windows
{
    std::uint64_t nativeWindowId (const juce::Component& component)
    {
        if (auto* peer = component.getPeer())
            return (std::uint64_t) (std::uintptr_t) peer->getNativeHandle();
        return 0;
    }

    void restoreAboveInDesktopOrder (juce::Component& window)
    {
        // ComponentPeer::handleBroughtToFront only updates JUCE's bookkeeping
        // (and runs broughtToFront callbacks); it sends nothing to the window
        // manager, unlike Component::toFront, which on X11 always activates.
        if (window.isOnDesktop())
            if (auto* peer = window.getPeer())
                peer->handleBroughtToFront();
    }

   #if JUCE_LINUX || JUCE_BSD
    namespace
    {
        // Only an existing connection: these helpers never open a display.
        ::Display* display()
        {
            auto* windowSystem = juce::XWindowSystem::getInstanceWithoutCreating();
            return windowSystem != nullptr ? windowSystem->getDisplay() : nullptr;
        }
    }

    bool setOwnerWindowId (std::uint64_t window, std::uint64_t owner)
    {
        auto* d = display();
        if (d == nullptr || window == 0 || window == owner)
            return false;

        auto* x = juce::X11Symbols::getInstance();
        juce::XWindowSystemUtilities::ScopedXLock lock;
        if (owner == 0)
        {
            x->xDeleteProperty (d, (::Window) window, XA_WM_TRANSIENT_FOR);
        }
        else
        {
            const auto ownerWindow = (::Window) owner;
            x->xChangeProperty (d, (::Window) window, XA_WM_TRANSIENT_FOR, XA_WINDOW, 32,
                                PropModeReplace,
                                reinterpret_cast<const unsigned char*> (&ownerWindow), 1);
        }
        x->xFlush (d);
        return true;
    }

    std::uint64_t ownerWindowId (std::uint64_t window)
    {
        auto* d = display();
        if (d == nullptr || window == 0)
            return 0;

        juce::XWindowSystemUtilities::ScopedXLock lock;
        juce::XWindowSystemUtilities::GetXProperty property (d, (::Window) window, XA_WM_TRANSIENT_FOR,
                                                             0, 1, false, XA_WINDOW);
        if (! property.success || property.actualFormat != 32 || property.numItems != 1)
            return 0;

        unsigned long owner = 0;   // format-32 property items arrive as longs
        std::memcpy (&owner, property.data, sizeof (owner));
        return owner;
    }

    bool stopAcceptingDrops (std::uint64_t window)
    {
        auto* d = display();
        if (d == nullptr || window == 0)
            return false;

        auto* x = juce::X11Symbols::getInstance();
        juce::XWindowSystemUtilities::ScopedXLock lock;
        x->xDeleteProperty (d, (::Window) window,
                            juce::XWindowSystem::getInstance()->getAtoms().XdndAware);
        x->xFlush (d);
        return true;
    }

    bool acceptsDrops (std::uint64_t window)
    {
        auto* d = display();
        if (d == nullptr || window == 0)
            return false;

        juce::XWindowSystemUtilities::ScopedXLock lock;
        juce::XWindowSystemUtilities::GetXProperty property (
            d, (::Window) window, juce::XWindowSystem::getInstance()->getAtoms().XdndAware,
            0, 1, false, AnyPropertyType);
        return property.success && property.numItems > 0;
    }

    std::uint64_t topLevelWindowUnderPointer()
    {
        auto* d = display();
        if (d == nullptr)
            return 0;

        // The app's own windows that take no clicks are looked past, as a
        // click would pass through them: above all the image of a drag in
        // progress, which JUCE shows in a window of its own under the pointer.
        std::vector<::Window> clickThrough;
        auto& desktop = juce::Desktop::getInstance();
        for (int i = 0; i < desktop.getNumComponents(); ++i)
            if (auto* peer = desktop.getComponent (i)->getPeer())
                if ((peer->getStyleFlags() & juce::ComponentPeer::windowIgnoresMouseClicks) != 0)
                    clickThrough.push_back ((::Window) (std::uintptr_t) peer->getNativeHandle());
        const auto passesClicks = [&clickThrough] (::Window w)
        {
            return std::find (clickThrough.begin(), clickThrough.end(), w) != clickThrough.end();
        };

        auto* x = juce::X11Symbols::getInstance();
        juce::XWindowSystemUtilities::ScopedXLock lock;
        const auto root = x->xRootWindow (d, x->xDefaultScreen (d));
        ::Window rootReturn = 0, child = 0;
        int rootX = 0, rootY = 0, windowX = 0, windowY = 0;
        unsigned int mask = 0;
        if (! x->xQueryPointer (d, root, &rootReturn, &child, &rootX, &rootY,
                                &windowX, &windowY, &mask))
            return 0;
        if (child == 0 || ! passesClicks (child))
            return child;   // the root's child: a window-manager frame or an unmanaged window

        // Under a click-through window: the next one down the stack that is
        // showing and contains the pointer.
        ::Window parent = 0;
        ::Window* children = nullptr;
        unsigned int count = 0;
        if (x->xQueryTree (d, root, &rootReturn, &parent, &children, &count) == 0)
            return 0;
        ::Window below = 0;
        for (auto i = (int) count; --i >= 0 && below == 0;)   // the stack lists the top last
        {
            const auto candidate = children[i];
            XWindowAttributes attributes {};
            if (passesClicks (candidate)
                || x->xGetWindowAttributes (d, candidate, &attributes) == 0
                || attributes.map_state != IsViewable)
                continue;
            const auto outer = 2 * attributes.border_width;
            if (rootX >= attributes.x && rootX < attributes.x + attributes.width + outer
                && rootY >= attributes.y && rootY < attributes.y + attributes.height + outer)
                below = candidate;
        }
        if (children != nullptr)
            x->xFree (children);
        return below;
    }

    std::uint64_t topLevelWindowOf (std::uint64_t window)
    {
        auto* d = display();
        if (d == nullptr || window == 0)
            return 0;

        auto* x = juce::X11Symbols::getInstance();
        juce::XWindowSystemUtilities::ScopedXLock lock;
        auto current = (::Window) window;
        for (int depth = 0; depth < 64; ++depth)
        {
            ::Window rootReturn = 0, parent = 0;
            ::Window* children = nullptr;
            unsigned int count = 0;
            if (x->xQueryTree (d, current, &rootReturn, &parent, &children, &count) == 0)
                return 0;   // the window is gone
            if (children != nullptr)
                x->xFree (children);
            if (parent == 0 || parent == rootReturn)
                return current;
            current = parent;
        }
        return 0;
    }

    bool isUnderPointer (std::uint64_t window)
    {
        if (window == 0)
            return false;
        const auto top = topLevelWindowUnderPointer();
        return top != 0 && topLevelWindowOf (window) == top;
    }

    namespace
    {
        // A window's parent; 0 for a top-level window or one that is gone.
        ::Window parentOf (::Display* d, ::Window window)
        {
            auto* x = juce::X11Symbols::getInstance();
            ::Window rootReturn = 0, parent = 0;
            ::Window* children = nullptr;
            unsigned int count = 0;
            if (x->xQueryTree (d, window, &rootReturn, &parent, &children, &count) == 0)
                return 0;
            if (children != nullptr)
                x->xFree (children);
            return parent == rootReturn ? 0 : parent;
        }

        bool isInputOnly (::Display* d, ::Window window)
        {
            XWindowAttributes attributes {};
            return juce::X11Symbols::getInstance()->xGetWindowAttributes (d, window, &attributes) != 0
                && attributes.c_class == InputOnly;
        }

        // The windows the app's JUCE draws: one per peer.
        std::vector<::Window> appWindows()
        {
            std::vector<::Window> windows;
            for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
                if (auto* peer = juce::ComponentPeer::getPeer (i))
                    windows.push_back ((::Window) (std::uintptr_t) peer->getNativeHandle());
            return windows;
        }

        template <typename Ids, typename Id>
        bool containsId (const Ids& ids, Id id)
        {
            return std::find (ids.begin(), ids.end(), id) != ids.end();
        }
    }

    KeyboardFocus keyboardFocus (const std::vector<std::uint64_t>& isolatedEditors)
    {
        const auto byForegroundProcess = []
        {
            return juce::Process::isForegroundProcess() ? KeyboardFocus::appWindow
                                                        : KeyboardFocus::otherApplication;
        };

        auto* d = display();
        if (d == nullptr)
            return byForegroundProcess();

        juce::XWindowSystemUtilities::ScopedXLock lock;
        ::Window focus = None;
        int revertTo = 0;
        juce::X11Symbols::getInstance()->xGetInputFocus (d, &focus, &revertTo);
        if (focus == None)
            return KeyboardFocus::otherApplication;
        if (focus == PointerRoot)   // focus follows the pointer (no window manager sets it)
            return byForegroundProcess();

        // Polled up to every few milliseconds, and the answer only changes
        // with the windows involved: keep it until one of them changes.
        const auto own = appWindows();
        static ::Window lastFocus = None;
        static std::vector<::Window> lastOwn;
        static std::vector<std::uint64_t> lastIsolated;
        static auto lastAnswer = KeyboardFocus::otherApplication;
        if (focus == lastFocus && own == lastOwn && isolatedEditors == lastIsolated)
            return lastAnswer;

        auto answer = KeyboardFocus::otherApplication;
        ::Window below = None;
        for (auto window = focus; window != 0; below = window, window = parentOf (d, window))
        {
            if (containsId (own, window))
            {
                // The app's window itself, or JUCE's key proxy: the 1x1
                // input-only window JUCE creates directly inside a window
                // that hosts plug-in editors and focuses in its place.
                const auto isJuces = window == focus || (below == focus && isInputOnly (d, focus));
                answer = isJuces ? KeyboardFocus::appWindow : KeyboardFocus::pluginEditor;
                break;
            }
            if (containsId (isolatedEditors, (std::uint64_t) window))
            {
                answer = KeyboardFocus::pluginEditor;
                break;
            }
        }

        lastFocus = focus;
        lastOwn = own;
        lastIsolated = isolatedEditors;
        lastAnswer = answer;
        return answer;
    }

    HeldKeys HeldKeys::read()
    {
        HeldKeys held;
        auto* d = display();
        if (d == nullptr)
            return held;

        // JUCE loads libX11 at run time and keeps no XQueryKeymap of its own:
        // take it from the copy JUCE loaded (a display exists, so it is).
        using QueryKeymap = int (*) (::Display*, char*);
        static const auto queryKeymap = [] () -> QueryKeymap
        {
            for (auto* name : { "libX11.so.6", "libX11.so" })
                if (auto* library = dlopen (name, RTLD_LAZY | RTLD_NOLOAD))
                    if (auto* symbol = dlsym (library, "XQueryKeymap"))
                        return reinterpret_cast<QueryKeymap> (symbol);
            return nullptr;
        }();
        if (queryKeymap == nullptr)
            return held;

        char keys[32] {};
        {
            juce::XWindowSystemUtilities::ScopedXLock lock;
            queryKeymap (d, keys);
        }
        std::memcpy (held.keymap.data(), keys, sizeof (keys));
        held.valid = true;
        return held;
    }

    bool HeldKeys::isDown (int keyCode) const
    {
        auto* d = display();
        if (! valid || d == nullptr)
            return false;

        // The key for a key code, exactly as JUCE's own
        // KeyPress::isKeyCurrentlyDown finds it (XWindowSystem::isKeyCurrentlyDown).
        constexpr int extendedKeyModifier = 0x10000000;   // JUCE's Keys::extendedKeyModifier
        auto keysym = (KeySym) keyCode;
        if ((keyCode & extendedKeyModifier) != 0)
            keysym = 0xff00 | (KeySym) (keyCode & 0xff);
        else if (keysym == (XK_Tab & 0xff) || keysym == (XK_Return & 0xff)
                 || keysym == (XK_Escape & 0xff) || keysym == (XK_BackSpace & 0xff))
            keysym |= 0xff00;

        juce::XWindowSystemUtilities::ScopedXLock lock;
        const auto keycode = (unsigned int) juce::X11Symbols::getInstance()->xKeysymToKeycode (d, keysym);
        if (keycode == 0 || keycode >= 256)
            return false;
        return (keymap[keycode >> 3] & (1u << (keycode & 7))) != 0;
    }

    bool takeKeyboardFromPluginEditor (const juce::Component& component)
    {
        auto* d = display();
        const auto window = (::Window) nativeWindowId (*component.getTopLevelComponent());
        if (d == nullptr || window == 0)
            return false;

        auto* x = juce::X11Symbols::getInstance();
        juce::XWindowSystemUtilities::ScopedXLock lock;
        ::Window focus = None;
        int revertTo = 0;
        x->xGetInputFocus (d, &focus, &revertTo);
        if (focus == None || focus == PointerRoot || focus == window)
            return false;

        // Only a window inside this one, and not JUCE's own key proxy.
        ::Window below = focus;
        auto inside = false;
        for (auto ancestor = parentOf (d, focus); ancestor != 0; below = ancestor, ancestor = parentOf (d, ancestor))
            if (ancestor == window)
            {
                inside = true;
                break;
            }
        if (! inside || (below == focus && isInputOnly (d, focus)))
            return false;

        // Where JUCE itself puts the focus in a window that hosts plug-in
        // editors: its key proxy, which gets the key events wherever the
        // pointer is. Focused, the window itself would pass them on to a
        // plug-in editor under the pointer.
        auto target = window;
        ::Window rootReturn = 0, parent = 0;
        ::Window* children = nullptr;
        unsigned int count = 0;
        if (x->xQueryTree (d, window, &rootReturn, &parent, &children, &count) != 0)
        {
            for (unsigned int i = 0; i < count; ++i)
                if (isInputOnly (d, children[i]))
                {
                    target = children[i];
                    break;
                }
            if (children != nullptr)
                x->xFree (children);
        }

        x->xSetInputFocus (d, target, RevertToParent, CurrentTime);
        x->xFlush (d);
        return true;
    }

    bool keepAboveOwner (juce::Component& window, const juce::Component& owner)
    {
        return setOwnerWindowId (nativeWindowId (window), nativeWindowId (owner));
    }

    void releaseFromOwner (juce::Component&) {}
   #else
    bool setOwnerWindowId (std::uint64_t, std::uint64_t)  { return false; }
    std::uint64_t ownerWindowId (std::uint64_t)           { return 0; }
    bool stopAcceptingDrops (std::uint64_t)               { return false; }
    bool acceptsDrops (std::uint64_t)                     { return false; }
    std::uint64_t topLevelWindowUnderPointer()            { return 0; }
    std::uint64_t topLevelWindowOf (std::uint64_t)        { return 0; }
    bool isUnderPointer (std::uint64_t)                   { return false; }

    KeyboardFocus keyboardFocus (const std::vector<std::uint64_t>&)
    {
        return juce::Process::isForegroundProcess() ? KeyboardFocus::appWindow
                                                    : KeyboardFocus::otherApplication;
    }

    HeldKeys HeldKeys::read()                 { return {}; }
    bool HeldKeys::isDown (int) const         { return false; }
    bool takeKeyboardFromPluginEditor (const juce::Component&) { return false; }

    bool keepAboveOwner (juce::Component& window, const juce::Component& owner)
    {
       #if JUCE_WINDOWS
        // An owned top-level window always stays above its owner and is
        // hidden with it. GWLP_HWNDPARENT is the documented way to change the
        // owner (SetParent would make it a child window instead).
        auto* hwnd = static_cast<HWND> (window.getWindowHandle());
        auto* ownerHwnd = static_cast<HWND> (owner.getWindowHandle());
        if (hwnd == nullptr || ownerHwnd == nullptr || hwnd == ownerHwnd)
            return false;
        SetLastError (0);
        const auto previous = SetWindowLongPtrW (hwnd, GWLP_HWNDPARENT, (LONG_PTR) ownerHwnd);
        return previous != 0 || GetLastError() == 0;
       #elif JUCE_MAC
        // Top-level NSWindows have no owner. A floating-level window that
        // hides while another app is active stays above this app's windows
        // only: the tool-palette convention. JUCE's always-on-top flag sets
        // the level and also keeps JUCE's own window order and alert windows
        // consistent with it.
        juce::ignoreUnused (owner);
        window.setAlwaysOnTop (true);
        auto view = static_cast<id> (window.getWindowHandle());
        if (view == nullptr)
            return false;
        auto nsWindow = reinterpret_cast<id (*) (id, SEL)> (objc_msgSend) (view, sel_registerName ("window"));
        if (nsWindow == nullptr)
            return false;
        reinterpret_cast<void (*) (id, SEL, BOOL)> (objc_msgSend) (
            nsWindow, sel_registerName ("setHidesOnDeactivate:"), (BOOL) 1);
        return true;
       #else
        juce::ignoreUnused (window, owner);
        return false;
       #endif
    }

    void releaseFromOwner (juce::Component& window)
    {
       #if JUCE_MAC
        window.setAlwaysOnTop (false);
       #else
        juce::ignoreUnused (window);
       #endif
    }
   #endif

    KeyboardReclaimer::KeyboardReclaimer()
    {
        juce::Desktop::getInstance().addGlobalMouseListener (this);
    }

    KeyboardReclaimer::~KeyboardReclaimer()
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
    }

    void KeyboardReclaimer::mouseDown (const juce::MouseEvent& e)
    {
        if (e.eventComponent != nullptr)
            takeKeyboardFromPluginEditor (*e.eventComponent);
    }
}
