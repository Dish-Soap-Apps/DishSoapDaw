#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#if JUCE_LINUX
 #include <dirent.h>
 #include <dlfcn.h>
 #include <sched.h>
 #include <signal.h>
 #include <sys/resource.h>
 #include <sys/syscall.h>
 #include <unistd.h>
#endif

// Realtime scheduling for the audio threads on desktop Linux.
//
// An audio thread that runs at ordinary priority shares the processor with
// everything else on the desktop, and playback cuts out when a compiler or a
// browser is busy. Asking the kernel directly for a realtime thread only
// works if the user's account has been given a realtime limit, which a stock
// desktop install does not do: the request is refused and the thread carries
// on at ordinary priority.
//
// Desktops ship RealtimeKit for exactly this. It is a system service that
// grants realtime scheduling to ordinary programs on request, within limits:
// a modest priority, and a cap on how long a realtime thread may run without
// pausing (the kernel enforces the cap). This is how a sound server's own
// clients get their priority. The functions here ask it.
//
// The request goes over the system message bus. The bus library is loaded at
// run time (it is part of systemd, and so present on every desktop that has
// RealtimeKit), so nothing is added to what the program links against; if the
// library, the bus or the service is missing, the request simply fails and
// the caller keeps its ordinary-priority fallback.
//
// The run-time cap is real: if a realtime thread runs past it without
// pausing, the kernel signals the program and, shortly after, stops it. So
// the first signal puts every thread promoted here back to ordinary
// scheduling at once (onBudgetExceeded), and budgetWasExceeded() tells the
// caller to stop depending on them.
//
// A grant is also not for keeps. Some desktops run a scheduler service that
// rewrites every process's scheduling a couple of seconds after it starts
// and again about once a minute (Pop!_OS's system76-scheduler does), which
// puts a promoted thread back to ordinary priority without telling anyone.
// A caller that depends on a thread being realtime therefore checks
// threadIsRealtime() when it matters, and asks again when it is not.
namespace dishsoap::realtime
{
   #if JUCE_LINUX
    inline int currentThreadId() noexcept   { return (int) ::syscall (SYS_gettid); }

    // Whether a thread of this process is still running.
    inline bool threadExists (int threadId) noexcept
    {
        return threadId > 0 && ::syscall (SYS_tgkill, (int) ::getpid(), threadId, 0) == 0;
    }

    inline bool threadIsRealtime (int threadId) noexcept
    {
        const int policy = ::sched_getscheduler (threadId) & ~SCHED_RESET_ON_FORK;
        return policy == SCHED_RR || policy == SCHED_FIFO;
    }

    namespace detail
    {
        // The threads promoted through RealtimeKit. Slot 0 is the device
        // callback thread (there is one at a time); the rest are workers.
        inline constexpr int maxThreads = 32;
        inline std::array<std::atomic<int>, maxThreads> promoted {};
        inline std::atomic<bool> budgetExceeded { false };

        // Back to ordinary scheduling. RealtimeKit grants realtime with the
        // reset-on-fork flag, and the kernel refuses to let a process without
        // privileges drop that flag: asking for plain SCHED_OTHER fails and
        // leaves the thread realtime. So keep the flag, and only try without
        // it for a thread that never had it.
        inline bool makeOrdinary (int threadId) noexcept
        {
            struct sched_param ordinary {};
            return ::syscall (SYS_sched_setscheduler, threadId, SCHED_OTHER | SCHED_RESET_ON_FORK, &ordinary) == 0
                || ::syscall (SYS_sched_setscheduler, threadId, SCHED_OTHER, &ordinary) == 0;
        }

        // Runs inside a signal handler: system calls and atomics only.
        inline void demoteAll() noexcept
        {
            for (auto& slot : promoted)
                if (const int threadId = slot.exchange (0, std::memory_order_acq_rel); threadId != 0)
                    makeOrdinary (threadId);
        }

        inline void onBudgetExceeded (int) noexcept
        {
            budgetExceeded.store (true, std::memory_order_release);
            demoteAll();
        }

        inline void installBudgetHandler() noexcept
        {
            static std::atomic<bool> installed { false };
            if (installed.exchange (true))
                return;
            struct sigaction action {};
            action.sa_handler = onBudgetExceeded;
            sigemptyset (&action.sa_mask);
            action.sa_flags = SA_RESTART;
            ::sigaction (SIGXCPU, &action, nullptr);
        }

        // The few sd-bus functions used, found in the system's bus library.
        struct BusError { const char* name; const char* message; int needFree; };
        struct Bus
        {
            int (*openSystem) (void**) = nullptr;
            int (*callMethod) (void*, const char*, const char*, const char*, const char*,
                               BusError*, void**, const char*, ...) = nullptr;
            int (*getTrivial) (void*, const char*, const char*, const char*, const char*,
                               BusError*, char, void*) = nullptr;
            void* (*closeUnref) (void*) = nullptr;
            void (*errorFree) (BusError*) = nullptr;
            void* (*messageUnref) (void*) = nullptr;
            bool usable = false;
        };

        inline const Bus& bus() noexcept
        {
            static const Bus loaded = []
            {
                Bus b;
                void* library = nullptr;
                // systemd's library, or the libraries that offer the same
                // interface on desktops without systemd.
                for (const char* name : { "libsystemd.so.0", "libelogind.so.0", "libbasu.so.0" })
                    if ((library = ::dlopen (name, RTLD_NOW | RTLD_LOCAL)) != nullptr)
                        break;
                if (library == nullptr)
                    return b;
                b.openSystem   = reinterpret_cast<decltype (b.openSystem)>   (::dlsym (library, "sd_bus_open_system"));
                b.callMethod   = reinterpret_cast<decltype (b.callMethod)>   (::dlsym (library, "sd_bus_call_method"));
                b.getTrivial   = reinterpret_cast<decltype (b.getTrivial)>   (::dlsym (library, "sd_bus_get_property_trivial"));
                b.closeUnref   = reinterpret_cast<decltype (b.closeUnref)>   (::dlsym (library, "sd_bus_flush_close_unref"));
                b.errorFree    = reinterpret_cast<decltype (b.errorFree)>    (::dlsym (library, "sd_bus_error_free"));
                b.messageUnref = reinterpret_cast<decltype (b.messageUnref)> (::dlsym (library, "sd_bus_message_unref"));
                b.usable = b.openSystem != nullptr && b.callMethod != nullptr && b.getTrivial != nullptr
                        && b.closeUnref != nullptr && b.errorFree != nullptr && b.messageUnref != nullptr;
                return b;
            }();
            return loaded;
        }

        // The kernel will not let RealtimeKit promote a thread of a process
        // with no cap on realtime run time. Give this process one within the
        // service's maximum, with the soft limit below the hard one so the
        // warning signal comes before the kernel's stop.
        inline bool capRealtimeRunTime (std::int64_t serviceMaximumMicroseconds) noexcept
        {
            struct rlimit limit {};
            if (::getrlimit (RLIMIT_RTTIME, &limit) != 0)
                return false;
            const auto maximum = (rlim_t) juce::jmax<std::int64_t> (1000, serviceMaximumMicroseconds);
            const rlim_t hard = limit.rlim_max == RLIM_INFINITY ? maximum : juce::jmin (limit.rlim_max, maximum);
            const rlim_t wantedSoft = hard - hard / 4;
            const rlim_t soft = limit.rlim_cur == RLIM_INFINITY ? wantedSoft : juce::jmin (limit.rlim_cur, wantedSoft);
            limit.rlim_cur = soft;
            limit.rlim_max = hard;
            return ::setrlimit (RLIMIT_RTTIME, &limit) == 0;
        }
    }

    // Asks RealtimeKit to make a thread of this process realtime. Blocks for
    // the bus round trip (milliseconds): never call it from an audio thread.
    // `slot` says where to remember the thread: 0 for the device callback
    // thread, 1 and up for workers. Returns whether the thread is realtime
    // afterwards.
    inline bool makeThreadRealtime (int threadId, int slot, int wantedPriority = 20)
    {
        if (threadId <= 0 || slot < 0 || slot >= detail::maxThreads)
            return false;
        if (threadIsRealtime (threadId))
            return true;

        // Where the account does have a realtime limit, the kernel grants
        // it directly; this is also how such a thread is restored after a
        // scheduler service has reset it.
        {
            struct rlimit allowed {};
            if (::getrlimit (RLIMIT_RTPRIO, &allowed) == 0 && allowed.rlim_cur > 0)
            {
                struct sched_param wanted {};
                wanted.sched_priority = (int) juce::jmin<rlim_t> (79, allowed.rlim_cur);
                if (::syscall (SYS_sched_setscheduler, threadId, SCHED_RR | SCHED_RESET_ON_FORK, &wanted) == 0)
                    return true;
            }
        }

        // DISHSOAP_NO_REALTIMEKIT=1 leaves the service alone: the way out if
        // realtime threads ever cause trouble on some desktop.
        static const bool serviceDisabled = std::getenv ("DISHSOAP_NO_REALTIMEKIT") != nullptr;
        if (serviceDisabled)
            return false;

        static std::mutex oneRequestAtATime;
        const std::lock_guard<std::mutex> guard (oneRequestAtATime);

        const auto& bus = detail::bus();
        if (! bus.usable)
            return false;

        static constexpr const char* service = "org.freedesktop.RealtimeKit1";
        static constexpr const char* object  = "/org/freedesktop/RealtimeKit1";

        void* connection = nullptr;
        if (bus.openSystem (&connection) < 0 || connection == nullptr)
            return false;

        bool granted = false;
        detail::BusError error { nullptr, nullptr, 0 };
        std::int32_t maximumPriority = 0;
        std::int64_t maximumRunTime = 0;
        if (bus.getTrivial (connection, service, object, service, "MaxRealtimePriority", &error, 'i', &maximumPriority) >= 0
            && bus.getTrivial (connection, service, object, service, "RTTimeUSecMax", &error, 'x', &maximumRunTime) >= 0
            && maximumPriority > 0
            && detail::capRealtimeRunTime (maximumRunTime))
        {
            detail::installBudgetHandler();
            void* reply = nullptr;
            const auto priority = (std::uint32_t) juce::jlimit (1, (int) maximumPriority, wantedPriority);
            if (bus.callMethod (connection, service, object, service, "MakeThreadRealtime", &error, &reply,
                                "tu", (std::uint64_t) threadId, priority) >= 0)
                granted = threadIsRealtime (threadId);
            if (reply != nullptr)
                bus.messageUnref (reply);
        }
        if (std::getenv ("DISHSOAP_REALTIME_DEBUG") != nullptr)
            std::fprintf (stderr, "[realtime] thread %d slot %d: %s%s%s (service priority limit %d, run-time limit %lld us)\n",
                          threadId, slot, granted ? "granted" : "refused",
                          error.name != nullptr ? " - " : "", error.name != nullptr ? error.name : "",
                          (int) maximumPriority, (long long) maximumRunTime);
        bus.errorFree (&error);
        bus.closeUnref (connection);

        if (granted)
            detail::promoted[(size_t) slot].store (threadId, std::memory_order_release);
        return granted;
    }

    // A promoted thread that is about to exit, or has been replaced.
    inline void forget (int slot) noexcept
    {
        if (slot >= 0 && slot < detail::maxThreads)
            detail::promoted[(size_t) slot].store (0, std::memory_order_release);
    }

    // True once the kernel has signalled that a promoted thread used up its
    // realtime run time. Every promoted thread is ordinary again by then.
    inline bool budgetWasExceeded() noexcept   { return detail::budgetExceeded.load (std::memory_order_acquire); }
    inline void clearBudgetExceeded() noexcept { detail::budgetExceeded.store (false, std::memory_order_release); }

    // The sound server's client library runs a thread of its own inside this
    // process (PipeWire calls it "data-loop.N"), which hands each block to
    // the device thread. The library asks RealtimeKit for that thread itself,
    // once, and does not notice when a scheduler service resets it; with it at
    // ordinary priority a busy machine delays every block however well the
    // device thread is scheduled. This restores any that have been reset.
    // Message thread. Returns false if the service refused, so the caller
    // can leave it alone for a while.
    inline bool restoreSoundServerThreads()
    {
        bool allGranted = true;
        if (auto* tasks = ::opendir ("/proc/self/task"))
        {
            int slot = detail::maxThreads / 2;            // the upper half of the registry
            while (auto* entry = ::readdir (tasks))
            {
                const int threadId = std::atoi (entry->d_name);
                if (threadId <= 0 || slot >= detail::maxThreads)
                    continue;
                char path[64], name[32] {};
                std::snprintf (path, sizeof (path), "/proc/self/task/%d/comm", threadId);
                if (auto* file = std::fopen (path, "r"))
                {
                    if (std::fgets (name, sizeof (name), file) == nullptr) name[0] = 0;
                    std::fclose (file);
                }
                if (std::strncmp (name, "data-loop", 9) != 0)
                    continue;
                if (! threadIsRealtime (threadId) && ! makeThreadRealtime (threadId, slot))
                    allGranted = false;
                ++slot;
            }
            ::closedir (tasks);
        }
        return allGranted;
    }

    // The device callback thread announces itself here, from the callback.
    // The first call on a thread stores its id; nothing else happens on the
    // audio thread. The message thread picks the id up with
    // takeDeviceThreadToPromote() and makes the request.
    namespace detail { inline std::atomic<int> deviceThreadToPromote { 0 }; }

    inline void noteDeviceThread() noexcept
    {
        static thread_local bool noted = false;
        if (noted)
            return;
        noted = true;
        detail::deviceThreadToPromote.store (currentThreadId(), std::memory_order_release);
    }

    inline int takeDeviceThreadToPromote() noexcept
    {
        return detail::deviceThreadToPromote.exchange (0, std::memory_order_acq_rel);
    }

    // The message-thread half for a program with one device callback thread.
    // The callback calls noteDeviceThread(); the message thread calls tick()
    // regularly (a UI timer). tick() makes the first request, asks again when
    // a grant has been reset, and looks after the sound server's own thread.
    class DeviceThreadKeeper
    {
    public:
        void tick()
        {
            const auto now = juce::Time::getMillisecondCounter();
            if (const int announced = takeDeviceThreadToPromote(); announced != 0)
            {
                threadId = announced;
                granted = makeThreadRealtime (announced, 0);
            }
            else if (granted && ! budgetWasExceeded() && now >= retryNotBefore
                     && ! threadIsRealtime (threadId) && threadExists (threadId))
            {
                if (! makeThreadRealtime (threadId, 0))
                    retryNotBefore = now + 5000;   // refused: leave the service alone for a while
            }

            if (granted && ! budgetWasExceeded() && now >= soundServerCheckAt)
                soundServerCheckAt = now + (restoreSoundServerThreads() ? 500u : 5000u);

            // DISHSOAP_REALTIME_DEBUG=1 logs each change to stderr, for working
            // out what a particular desktop does to the audio thread.
            static const bool log = std::getenv ("DISHSOAP_REALTIME_DEBUG") != nullptr;
            if (log)
            {
                const int state = budgetWasExceeded() ? 2 : isRealtime() ? 1 : 0;
                if (state != loggedState)
                {
                    loggedState = state;
                    std::fprintf (stderr, "[realtime] %.2f s: device thread %d is %s\n",
                                  juce::Time::getMillisecondCounterHiRes() * 0.001, threadId,
                                  state == 2 ? "ordinary: its realtime run-time budget was exceeded"
                                             : state == 1 ? "realtime" : "ordinary");
                }
            }
        }

        bool isRealtime() const noexcept   { return threadId != 0 && threadIsRealtime (threadId); }

        // For a read-out: "realtime", or why not.
        const char* describe() const noexcept
        {
            return budgetWasExceeded() ? "ordinary (realtime was withdrawn after an overload)"
                 : isRealtime()        ? "realtime"
                                       : "ordinary (the system did not grant realtime)";
        }

    private:
        int threadId = 0, loggedState = -1;
        bool granted = false;
        juce::uint32 retryNotBefore = 0, soundServerCheckAt = 0;
    };
   #else
    inline int  currentThreadId() noexcept                    { return 0; }
    inline bool threadExists (int) noexcept                   { return false; }
    inline bool threadIsRealtime (int) noexcept               { return false; }
    inline bool makeThreadRealtime (int, int, int = 20)       { return false; }
    inline void forget (int) noexcept                         {}
    inline bool restoreSoundServerThreads()                   { return true; }
    inline bool budgetWasExceeded() noexcept                  { return false; }
    inline void clearBudgetExceeded() noexcept                {}
    inline void noteDeviceThread() noexcept                   {}
    inline int  takeDeviceThreadToPromote() noexcept          { return 0; }

    class DeviceThreadKeeper
    {
    public:
        void tick() {}
        bool isRealtime() const noexcept       { return false; }
        const char* describe() const noexcept  { return ""; }
    };
   #endif
}
