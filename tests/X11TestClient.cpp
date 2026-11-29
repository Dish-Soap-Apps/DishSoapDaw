// JUCE's X11 types and loaded symbols, for syncAppDisplay(). The test client
// itself is a separate, ordinary Xlib connection.
#define JUCE_GUI_BASICS_INCLUDE_XHEADERS 1
#include <juce_gui_basics/juce_gui_basics.h>

#include "X11TestClient.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <dlfcn.h>

namespace x11_test
{
    void syncAppDisplay()
    {
        if (auto* windowSystem = juce::XWindowSystem::getInstanceWithoutCreating())
            if (auto* display = windowSystem->getDisplay())
            {
                juce::XWindowSystemUtilities::ScopedXLock lock;
                juce::X11Symbols::getInstance()->xSync (display, False);
            }
    }

    namespace
    {
        // Requests about windows that vanished mid-test must not end the
        // process (Xlib's default handler exits).
        int ignoreXErrors (::Display*, ::XErrorEvent*) { return 0; }

        using FakeMotion = int (*) (::Display*, int screen, int x, int y, unsigned long delay);
        using FakeButton = int (*) (::Display*, unsigned int button, int isPress, unsigned long delay);
        using FakeKey = int (*) (::Display*, unsigned int keycode, int isPress, unsigned long delay);
    }

    void ignoreXErrorsLikeTheApp()
    {
        XSetErrorHandler (ignoreXErrors);
    }

    void createDesktopAtoms()
    {
        // Held open for the life of the process: an X server resets, and
        // forgets its atoms, when its last client disconnects.
        static ::Display* const display = XOpenDisplay (nullptr);
        if (display == nullptr)
            return;
        for (auto* name : { "WM_PROTOCOLS", "WM_DELETE_WINDOW", "WM_TAKE_FOCUS", "WM_STATE",
                            "WM_CHANGE_STATE", "_NET_WM_PING", "_NET_WM_STATE", "_NET_WM_STATE_HIDDEN",
                            "_NET_WM_STATE_ABOVE", "_NET_WM_STATE_SKIP_TASKBAR", "_NET_WM_STATE_FULLSCREEN",
                            "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_NORMAL", "_NET_WM_WINDOW_TYPE_COMBO",
                            "_NET_WM_ALLOWED_ACTIONS", "_NET_WM_ACTION_RESIZE", "_NET_WM_ACTION_MINIMIZE",
                            "_NET_WM_ACTION_CLOSE", "_NET_WM_ACTION_FULLSCREEN", "_NET_FRAME_EXTENTS",
                            "_NET_WORKAREA", "_MOTIF_WM_HINTS" })
            XInternAtom (display, name, False);
    }

    struct ForeignClient::Impl
    {
        ::Display* display = nullptr;
        ::Atom xdndAware = None, xdndEnter = None, xdndPosition = None, xdndStatus = None,
               xdndLeave = None, xdndDrop = None, xdndFinished = None, xdndSelection = None,
               xdndActionCopy = None, uriList = None, transfer = None;
        XErrorHandler previousHandler = nullptr;
        void* xtst = nullptr;
        FakeMotion fakeMotion = nullptr;
        FakeButton fakeButton = nullptr;
        FakeKey fakeKey = nullptr;

        ::KeyCode keycode (char key) const
        {
            const char name[] { key, 0 };
            return XKeysymToKeycode (display, XStringToKeysym (name));
        }

        ::Atom atom (const char* name) const { return XInternAtom (display, name, False); }

        void sendClientMessage (::Window to, ::Atom type, long l0, long l1, long l2, long l3, long l4)
        {
            XEvent event {};
            event.xclient.type = ClientMessage;
            event.xclient.display = display;
            event.xclient.window = to;
            event.xclient.message_type = type;
            event.xclient.format = 32;
            event.xclient.data.l[0] = l0;
            event.xclient.data.l[1] = l1;
            event.xclient.data.l[2] = l2;
            event.xclient.data.l[3] = l3;
            event.xclient.data.l[4] = l4;
            XSendEvent (display, to, False, NoEventMask, &event);
            XFlush (display);
        }
    };

    ForeignClient::ForeignClient() : impl (std::make_unique<Impl>()) {}

    std::unique_ptr<ForeignClient> ForeignClient::open()
    {
        auto* display = XOpenDisplay (nullptr);
        if (display == nullptr)
            return nullptr;

        std::unique_ptr<ForeignClient> client (new ForeignClient());
        auto& d = *client->impl;
        d.display = display;
        d.previousHandler = XSetErrorHandler (ignoreXErrors);
        d.xdndAware      = d.atom ("XdndAware");
        d.xdndEnter      = d.atom ("XdndEnter");
        d.xdndPosition   = d.atom ("XdndPosition");
        d.xdndStatus     = d.atom ("XdndStatus");
        d.xdndLeave      = d.atom ("XdndLeave");
        d.xdndDrop       = d.atom ("XdndDrop");
        d.xdndFinished   = d.atom ("XdndFinished");
        d.xdndSelection  = d.atom ("XdndSelection");
        d.xdndActionCopy = d.atom ("XdndActionCopy");
        d.uriList        = d.atom ("text/uri-list");
        d.transfer       = d.atom ("DISHSOAP_TEST_DROP");

        int opcode = 0, firstEvent = 0, firstError = 0;
        if (XQueryExtension (display, "XTEST", &opcode, &firstEvent, &firstError))
            if ((d.xtst = dlopen ("libXtst.so.6", RTLD_NOW | RTLD_LOCAL)) != nullptr)
            {
                d.fakeMotion = reinterpret_cast<FakeMotion> (dlsym (d.xtst, "XTestFakeMotionEvent"));
                d.fakeButton = reinterpret_cast<FakeButton> (dlsym (d.xtst, "XTestFakeButtonEvent"));
                d.fakeKey    = reinterpret_cast<FakeKey>    (dlsym (d.xtst, "XTestFakeKeyEvent"));
            }
        return client;
    }

    ForeignClient::~ForeignClient()
    {
        if (impl->display != nullptr)
        {
            XCloseDisplay (impl->display);
            // Put back whoever handled errors before, unless JUCE has since
            // installed its own handler over ours.
            if (const auto current = XSetErrorHandler (impl->previousHandler); current != ignoreXErrors)
                XSetErrorHandler (current);
        }
        if (impl->xtst != nullptr)
            dlclose (impl->xtst);
    }

    std::uint64_t ForeignClient::createDropAwareChild (std::uint64_t parent, int x, int y, int w, int h)
    {
        auto& d = *impl;
        const auto window = XCreateSimpleWindow (d.display, (::Window) parent, x, y,
                                                 (unsigned int) w, (unsigned int) h, 0, 0, 0x2a6f5a);
        const long version = 5;
        XChangeProperty (d.display, window, d.xdndAware, XA_ATOM, 32, PropModeReplace,
                         reinterpret_cast<const unsigned char*> (&version), 1);
        XSelectInput (d.display, window, StructureNotifyMask);
        XMapWindow (d.display, window);
        XSync (d.display, False);
        records[window] = {};
        return window;
    }

    bool ForeignClient::isMapped (std::uint64_t window)
    {
        XWindowAttributes attributes {};
        if (XGetWindowAttributes (impl->display, (::Window) window, &attributes) == 0)
            return false;
        return attributes.map_state != IsUnmapped;
    }

    bool ForeignClient::hasProperty (std::uint64_t window, const char* atomName)
    {
        ::Atom type = None;
        int format = 0;
        unsigned long count = 0, remaining = 0;
        unsigned char* data = nullptr;
        const auto status = XGetWindowProperty (impl->display, (::Window) window, impl->atom (atomName),
                                                0, 1, False, AnyPropertyType, &type, &format,
                                                &count, &remaining, &data);
        if (data != nullptr)
            XFree (data);
        return status == Success && type != None;
    }

    juce::Rectangle<int> ForeignClient::screenBounds (std::uint64_t window)
    {
        XWindowAttributes attributes {};
        if (XGetWindowAttributes (impl->display, (::Window) window, &attributes) == 0)
            return {};
        int x = 0, y = 0;
        ::Window child = None;
        XTranslateCoordinates (impl->display, (::Window) window, attributes.root, 0, 0, &x, &y, &child);
        return { x, y, attributes.width, attributes.height };
    }

    void ForeignClient::moveWindow (std::uint64_t window, int screenX, int screenY)
    {
        XMoveWindow (impl->display, (::Window) window, screenX, screenY);
        XSync (impl->display, False);
    }

    bool ForeignClient::canGrabPointer (std::uint64_t window)
    {
        const auto result = XGrabPointer (impl->display, (::Window) window, False, ButtonPressMask,
                                          GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
        if (result == GrabSuccess)
            XUngrabPointer (impl->display, CurrentTime);
        XSync (impl->display, False);
        return result == GrabSuccess;
    }

    void ForeignClient::handle (const void* raw)
    {
        const auto& event = *static_cast<const XEvent*> (raw);
        if (event.type != ClientMessage)
            return;

        auto& d = *impl;
        const auto& message = event.xclient;
        auto& record = records[message.window];
        const auto type = (::Atom) message.message_type;

        if (type == d.xdndEnter)
        {
            record.entered = true;
            record.source = (std::uint64_t) message.data.l[0];
        }
        else if (type == d.xdndPosition)
        {
            record.positioned = true;
            ++record.positions;
            // Accept (bit 0) and keep the positions coming (bit 1).
            d.sendClientMessage ((::Window) message.data.l[0], d.xdndStatus, (long) message.window,
                                 acceptDrops ? 3 : 2, 0, 0,
                                 acceptDrops ? (long) d.xdndActionCopy : (long) None);
        }
        else if (type == d.xdndLeave)
        {
            record.left = true;
        }
        else if (type == d.xdndDrop)
        {
            record.dropped = true;
            record.dropTime = (unsigned long) message.data.l[2];
        }
    }

    void ForeignClient::pump()
    {
        while (XPending (impl->display) > 0)
        {
            XEvent event {};
            XNextEvent (impl->display, &event);
            handle (&event);
        }
    }

    DropRecord ForeignClient::record (std::uint64_t window) const
    {
        const auto found = records.find (window);
        return found != records.end() ? found->second : DropRecord {};
    }

    juce::String ForeignClient::fetchDroppedUriList (std::uint64_t window, const std::function<void()>& pumpApp,
                                                     int timeoutMs)
    {
        auto& d = *impl;
        XConvertSelection (d.display, d.xdndSelection, d.uriList, d.transfer, (::Window) window,
                           (Time) record (window).dropTime);
        XFlush (d.display);

        const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
        while (juce::Time::getMillisecondCounter() < deadline)
        {
            if (pumpApp)
                pumpApp();

            while (XPending (d.display) > 0)
            {
                XEvent event {};
                XNextEvent (d.display, &event);
                if (event.type != SelectionNotify || event.xselection.requestor != (::Window) window)
                {
                    handle (&event);
                    continue;
                }
                if (event.xselection.property == None)
                    return {};

                ::Atom type = None;
                int format = 0;
                unsigned long count = 0, remaining = 0;
                unsigned char* data = nullptr;
                juce::String result;
                if (XGetWindowProperty (d.display, (::Window) window, d.transfer, 0, 1 << 16, True,
                                        AnyPropertyType, &type, &format, &count, &remaining, &data) == Success
                    && data != nullptr && format == 8)
                    result = juce::String::fromUTF8 (reinterpret_cast<const char*> (data), (int) count);
                if (data != nullptr)
                    XFree (data);
                return result;
            }
            juce::Thread::sleep (2);
        }
        return {};
    }

    void ForeignClient::finishDrop (std::uint64_t window)
    {
        auto& d = *impl;
        const auto source = record (window).source;
        if (source != 0)
            d.sendClientMessage ((::Window) source, d.xdndFinished, (long) window, 1,
                                 (long) d.xdndActionCopy, 0, 0);
    }

    bool ForeignClient::canFakeInput() const noexcept
    {
        return impl->fakeMotion != nullptr && impl->fakeButton != nullptr;
    }

    void ForeignClient::moveTo (int screenX, int screenY)
    {
        impl->fakeMotion (impl->display, -1, screenX, screenY, CurrentTime);
        XFlush (impl->display);
    }

    void ForeignClient::press()
    {
        impl->fakeButton (impl->display, 1, True, CurrentTime);
        XFlush (impl->display);
    }

    void ForeignClient::release()
    {
        impl->fakeButton (impl->display, 1, False, CurrentTime);
        XFlush (impl->display);
    }

    bool ForeignClient::canFakeKeys() const noexcept
    {
        return impl->fakeKey != nullptr;
    }

    void ForeignClient::pressKey (char key)
    {
        impl->fakeKey (impl->display, impl->keycode (key), True, CurrentTime);
        XFlush (impl->display);
    }

    void ForeignClient::releaseKey (char key)
    {
        impl->fakeKey (impl->display, impl->keycode (key), False, CurrentTime);
        XFlush (impl->display);
    }

    bool ForeignClient::isKeyDownOnServer (char key)
    {
        char keys[32] {};
        XQueryKeymap (impl->display, keys);
        const auto code = impl->keycode (key);
        return (keys[code >> 3] & (1 << (code & 7))) != 0;
    }

    std::uint64_t ForeignClient::inputFocus()
    {
        ::Window focus = None;
        int revert = 0;
        XGetInputFocus (impl->display, &focus, &revert);
        return focus == PointerRoot ? 0 : (std::uint64_t) focus;
    }

    void ForeignClient::setInputFocus (std::uint64_t window)
    {
        XSetInputFocus (impl->display, (::Window) window, RevertToParent, CurrentTime);
        XSync (impl->display, False);
    }

    std::uint64_t ForeignClient::createTopLevelWindow (int screenX, int screenY, int w, int h)
    {
        auto* display = impl->display;
        const auto screen = DefaultScreen (display);
        const auto window = XCreateSimpleWindow (display, RootWindow (display, screen), screenX, screenY,
                                                 (unsigned int) w, (unsigned int) h, 0,
                                                 BlackPixel (display, screen), WhitePixel (display, screen));
        XSelectInput (display, window, KeyPressMask | KeyReleaseMask | FocusChangeMask);
        XMapRaised (display, window);
        XSync (display, False);
        return (std::uint64_t) window;
    }

    void ForeignClient::destroyWindow (std::uint64_t window)
    {
        XDestroyWindow (impl->display, (::Window) window);
        XSync (impl->display, False);
    }
}
