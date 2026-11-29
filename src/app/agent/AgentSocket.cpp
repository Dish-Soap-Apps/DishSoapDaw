#include "AgentSocket.h"

#include <cstdlib>
#include <utility>

#if JUCE_LINUX || JUCE_MAC || JUCE_BSD
 #define DISHSOAP_AGENT_POSIX 1
 #include <cerrno>
 #include <cstring>
 #include <fcntl.h>
 #include <poll.h>
 #include <csignal>
 #include <signal.h>
 #include <sys/socket.h>
 #include <sys/stat.h>
 #include <sys/types.h>
 #include <sys/un.h>
 #include <unistd.h>
#else
 #define DISHSOAP_AGENT_POSIX 0
#endif

#if DISHSOAP_AGENT_POSIX && ! defined (MSG_NOSIGNAL)
 #define MSG_NOSIGNAL 0   // macOS: SO_NOSIGPIPE is set on each socket instead
#endif

namespace dishsoap::agent
{
   #if DISHSOAP_AGENT_POSIX
    namespace
    {
        juce::String errnoText()
        {
            return juce::String (std::strerror (errno));
        }

        bool fillAddress (const juce::File& path, sockaddr_un& address)
        {
            const auto utf8 = path.getFullPathName().toStdString();
            if (utf8.empty() || utf8.size() >= sizeof (address.sun_path))
                return false;
            std::memset (&address, 0, sizeof (address));
            address.sun_family = AF_UNIX;
            std::memcpy (address.sun_path, utf8.c_str(), utf8.size() + 1);
            return true;
        }

        // A terminating signal skips destructors, which would leave the socket
        // file behind until the next start clears it. While a socket is bound,
        // SIGTERM and SIGHUP first unlink it (unlink is async-signal-safe) and
        // then take whatever action they had before. A signal the process
        // ignores stays ignored. exit() without unwinding (Xlib does this when
        // the display goes away) is covered by an atexit hook.
        namespace exit_cleanup
        {
            char path[sizeof (sockaddr_un::sun_path)] {};
            volatile std::sig_atomic_t armed = 0;
            struct sigaction previousTerm {}, previousHup {};

            void onTerminate (int signal)
            {
                if (armed != 0)
                    ::unlink (path);
                ::sigaction (signal, signal == SIGTERM ? &previousTerm : &previousHup, nullptr);
                ::raise (signal);
            }

            // Installs (again) unless already in place: something else may
            // have replaced the handler since the last socket was bound.
            void install (int signal, struct sigaction& previous)
            {
                struct sigaction current {};
                if (::sigaction (signal, nullptr, &current) != 0 || current.sa_handler == SIG_IGN
                    || current.sa_handler == onTerminate)
                    return;
                struct sigaction action {};
                action.sa_handler = onTerminate;
                sigemptyset (&action.sa_mask);
                ::sigaction (signal, &action, &previous);
            }

            void unlinkAtExit()
            {
                if (armed != 0)
                    ::unlink (path);
            }

            void arm (const juce::String& socketPath)
            {
                static const bool atExitRegistered = std::atexit (unlinkAtExit) == 0;
                juce::ignoreUnused (atExitRegistered);
                armed = 0;
                const auto utf8 = socketPath.toStdString();
                if (utf8.empty() || utf8.size() >= sizeof (path))
                    return;
                std::memcpy (path, utf8.c_str(), utf8.size() + 1);
                install (SIGTERM, previousTerm);
                install (SIGHUP, previousHup);
                armed = 1;
            }

            void disarm() noexcept { armed = 0; }
        }

        // Plug-in workers and the audio editor are launched as child
        // processes; none of them may inherit an agent socket.
        void configureDescriptor (int fd)
        {
            ::fcntl (fd, F_SETFD, ::fcntl (fd, F_GETFD) | FD_CLOEXEC);
            ::fcntl (fd, F_SETFL, ::fcntl (fd, F_GETFL) | O_NONBLOCK);
           #ifdef SO_NOSIGPIPE
            int one = 1;
            ::setsockopt (fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
           #endif
        }

        // Close-on-exec from birth where the platform allows it, so a child
        // started on another thread in between can never inherit the fd.
        int makeSocket()
        {
           #ifdef SOCK_CLOEXEC
            return ::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
           #else
            const int fd = ::socket (AF_UNIX, SOCK_STREAM, 0);
            if (fd >= 0) ::fcntl (fd, F_SETFD, ::fcntl (fd, F_GETFD) | FD_CLOEXEC);
            return fd;
           #endif
        }

        int acceptClient (int listener)
        {
           #if defined (__linux__)
            return ::accept4 (listener, nullptr, nullptr, SOCK_CLOEXEC);
           #else
            return ::accept (listener, nullptr, nullptr);
           #endif
        }

        // What is at a socket path. Non-blocking, so a frozen owner whose
        // backlog is full reads as "unresponsive" instead of hanging the caller.
        enum class Endpoint { connected, absent, unresponsive, failed };

        Endpoint connectEndpoint (const sockaddr_un& address, int& connectedFd, juce::String& error)
        {
            connectedFd = -1;
            const int fd = makeSocket();
            if (fd < 0)
            {
                error = "Could not create a socket: " + errnoText();
                return Endpoint::failed;
            }
            configureDescriptor (fd);

            auto finish = [&] (Endpoint outcome)
            {
                if (outcome == Endpoint::connected) connectedFd = fd;
                else ::close (fd);
                return outcome;
            };

            if (::connect (fd, reinterpret_cast<const sockaddr*> (&address), sizeof (address)) == 0)
                return finish (Endpoint::connected);
            if (errno == ENOENT || errno == ECONNREFUSED)
                return finish (Endpoint::absent);
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return finish (Endpoint::unresponsive);   // Linux: the backlog is full
            if (errno != EINPROGRESS)
            {
                error = "Could not connect to Dish Soap: " + errnoText();
                return finish (Endpoint::failed);
            }

            pollfd waiting { fd, POLLOUT, 0 };
            if (::poll (&waiting, 1, 2000) <= 0)
                return finish (Endpoint::unresponsive);
            int socketError = 0;
            socklen_t length = sizeof (socketError);
            ::getsockopt (fd, SOL_SOCKET, SO_ERROR, &socketError, &length);
            if (socketError == 0)
                return finish (Endpoint::connected);
            if (socketError == ENOENT || socketError == ECONNREFUSED)
                return finish (Endpoint::absent);
            error = "Could not connect to Dish Soap: " + juce::String (std::strerror (socketError));
            return finish (Endpoint::failed);
        }

        bool peerUid (int fd, uid_t& uid)
        {
           #if defined (__linux__)
            ucred credentials {};
            socklen_t length = sizeof (credentials);
            if (::getsockopt (fd, SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0)
                return false;
            uid = credentials.uid;
            return true;
           #else
            gid_t gid {};
            return ::getpeereid (fd, &uid, &gid) == 0;
           #endif
        }

        juce::String environment (const char* name)
        {
            const char* value = std::getenv (name);
            return value != nullptr ? juce::String::fromUTF8 (value) : juce::String();
        }
    }

    bool isLocalSocketSupported() noexcept { return true; }

    juce::File defaultSocketFile()
    {
        // Absolute only: the app and the helper rarely share a working
        // directory, so a relative override would point them at different files.
        const auto overridePath = environment ("DISHSOAP_AGENT_SOCKET").trim();
        if (juce::File::isAbsolutePath (overridePath))
            return juce::File (overridePath);

       #if JUCE_MAC
        auto base = environment ("TMPDIR");
       #else
        auto base = environment ("XDG_RUNTIME_DIR");
       #endif
        if (base.isEmpty() || ! juce::File::isAbsolutePath (base)
            || ! juce::File (base).isDirectory())
            base = "/tmp";

        return juce::File (base)
            .getChildFile ("dishsoap-" + juce::String ((int) ::geteuid()))
            .getChildFile ("agent.sock");
    }

    juce::Result checkPrivateDirectory (const juce::File& dir)
    {
        struct stat info {};
        if (::lstat (dir.getFullPathName().toRawUTF8(), &info) != 0)
            return juce::Result::fail ("The agent socket folder does not exist: "
                                       + dir.getFullPathName());
        if (! S_ISDIR (info.st_mode))
            return juce::Result::fail ("The agent socket folder is not a plain folder: "
                                       + dir.getFullPathName());
        if (info.st_uid != ::geteuid())
            return juce::Result::fail ("The agent socket folder belongs to another user: "
                                       + dir.getFullPathName());
        if ((info.st_mode & 077) != 0)
            return juce::Result::fail ("The agent socket folder is readable by other users: "
                                       + dir.getFullPathName());
        return juce::Result::ok();
    }

    juce::Result ensurePrivateDirectory (const juce::File& dir)
    {
        const auto path = dir.getFullPathName();
        const bool created = ::mkdir (path.toRawUTF8(), 0700) == 0;
        if (! created && errno != EEXIST)
            return juce::Result::fail ("Could not create the agent socket folder "
                                       + path + ": " + errnoText());

        // Tighten only a folder that is unambiguously the socket's own (just
        // created, or the default dishsoap-<uid> one). Never change the mode of
        // some other folder an override happens to point into.
        struct stat info {};
        if ((created || dir.getFileName().startsWith ("dishsoap-"))
            && ::lstat (path.toRawUTF8(), &info) == 0 && S_ISDIR (info.st_mode)
            && info.st_uid == ::geteuid() && (info.st_mode & 077) != 0)
            ::chmod (path.toRawUTF8(), 0700);

        return checkPrivateDirectory (dir);
    }

    // ── LocalSocket ─────────────────────────────────────────────────────────
    LocalSocket::LocalSocket (int fileDescriptor) : fd (fileDescriptor) {}
    LocalSocket::~LocalSocket() { close(); }

    LocalSocket::LocalSocket (LocalSocket&& other) noexcept
        : fd (std::exchange (other.fd, -1)), inbox (std::move (other.inbox)) {}

    LocalSocket& LocalSocket::operator= (LocalSocket&& other) noexcept
    {
        if (this != &other)
        {
            close();
            fd = std::exchange (other.fd, -1);
            inbox = std::move (other.inbox);
        }
        return *this;
    }

    void LocalSocket::close() noexcept
    {
        if (fd >= 0)
        {
            ::shutdown (fd, SHUT_RDWR);
            ::close (fd);
        }
        fd = -1;
        inbox.clear();
    }

    juce::Result LocalSocket::connectTo (const juce::File& socketPath, LocalSocket& result)
    {
        result.close();
        const auto notListening = juce::Result::fail (
            "Dish Soap is not running, or its agent access is off "
            "(Settings > General > Agent access).");
        const auto folder = socketPath.getParentDirectory();
        if (! folder.exists())
            return notListening;   // the app has never listened here
        if (auto check = checkPrivateDirectory (folder); check.failed())
            return check;

        sockaddr_un address {};
        if (! fillAddress (socketPath, address))
            return juce::Result::fail ("The agent socket path is too long: "
                                       + socketPath.getFullPathName());

        int fd = -1;
        juce::String error;
        switch (connectEndpoint (address, fd, error))
        {
            case Endpoint::absent:       return notListening;
            case Endpoint::unresponsive: return juce::Result::fail ("Dish Soap is not responding to agent connections.");
            case Endpoint::failed:       return juce::Result::fail (error);
            case Endpoint::connected:    break;
        }

        LocalSocket socket (fd);
        if (! socket.peerIsCurrentUser())
            return juce::Result::fail ("The process on the agent socket runs as another user");

        result = std::move (socket);
        return juce::Result::ok();
    }

    bool LocalSocket::peerIsCurrentUser() const
    {
        uid_t uid {};
        return fd >= 0 && peerUid (fd, uid) && uid == ::geteuid();
    }

    void LocalSocket::interrupt() noexcept
    {
        if (fd >= 0)
            ::shutdown (fd, SHUT_RDWR);
    }

    bool LocalSocket::peerHasHungUp() const noexcept
    {
        if (fd < 0)
            return true;
        char probe = 0;
        const auto received = ::recv (fd, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
        if (received == 0)
            return true;   // orderly close
        return received < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR;
    }

    LocalSocket::ReadStatus LocalSocket::readLine (juce::String& line, int timeoutMilliseconds,
                                                   int maxBytes)
    {
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + timeoutMilliseconds;
        for (;;)
        {
            if (const auto newline = inbox.find ('\n'); newline != std::string::npos)
            {
                if (newline > (size_t) maxBytes)
                    return ReadStatus::tooLong;
                std::string raw = inbox.substr (0, newline);
                inbox.erase (0, newline + 1);
                if (! raw.empty() && raw.back() == '\r')
                    raw.pop_back();
                line = juce::String::fromUTF8 (raw.data(), (int) raw.size());
                return ReadStatus::line;
            }
            if ((int) inbox.size() > maxBytes)
                return ReadStatus::tooLong;
            if (fd < 0)
                return ReadStatus::closed;

            const auto remaining = (int) (deadline - juce::Time::getMillisecondCounterHiRes());
            if (remaining <= 0)
                return ReadStatus::timeout;

            pollfd waiting { fd, POLLIN, 0 };
            const int ready = ::poll (&waiting, 1, remaining);
            if (ready == 0)
                return ReadStatus::timeout;
            if (ready < 0)
            {
                if (errno == EINTR) continue;
                return ReadStatus::error;
            }

            char chunk[65536];
            const auto received = ::recv (fd, chunk, sizeof (chunk), 0);
            if (received == 0)
                return ReadStatus::closed;
            if (received < 0)
            {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                return ReadStatus::error;
            }
            inbox.append (chunk, (size_t) received);
        }
    }

    bool LocalSocket::writeLine (const juce::String& line, int timeoutMilliseconds)
    {
        if (fd < 0)
            return false;
        std::string bytes = line.toStdString();
        bytes.push_back ('\n');

        const auto deadline = juce::Time::getMillisecondCounterHiRes() + timeoutMilliseconds;
        size_t sent = 0;
        while (sent < bytes.size())
        {
            const auto result = ::send (fd, bytes.data() + sent, bytes.size() - sent, MSG_NOSIGNAL);
            if (result > 0)
            {
                sent += (size_t) result;
                continue;
            }
            if (result < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                return false;

            const auto remaining = (int) (deadline - juce::Time::getMillisecondCounterHiRes());
            if (remaining <= 0)
                return false;
            pollfd waiting { fd, POLLOUT, 0 };
            if (::poll (&waiting, 1, remaining) < 0 && errno != EINTR)
                return false;
        }
        return true;
    }

    // ── LocalServerSocket ───────────────────────────────────────────────────
    LocalServerSocket::~LocalServerSocket() { close(); }

    juce::Result LocalServerSocket::listen (const juce::File& socketPath)
    {
        close();
        if (auto folder = ensurePrivateDirectory (socketPath.getParentDirectory()); folder.failed())
            return folder;

        sockaddr_un address {};
        if (! fillAddress (socketPath, address))
            return juce::Result::fail ("The agent socket path is too long: "
                                       + socketPath.getFullPathName());

        const auto path = socketPath.getFullPathName();
        struct stat existing {};
        if (::lstat (path.toRawUTF8(), &existing) == 0)
        {
            if (! S_ISSOCK (existing.st_mode))
                return juce::Result::fail (path + " exists and is not a socket");

            // Only a file nobody answers on is stale. A live (or merely frozen)
            // owner keeps it; replacing it would strand that instance's agents.
            int probe = -1;
            juce::String error;
            const auto endpoint = connectEndpoint (address, probe, error);
            if (probe >= 0) ::close (probe);
            if (endpoint != Endpoint::absent)
                return juce::Result::fail ("Another Dish Soap window is already accepting agents");
            ::unlink (path.toRawUTF8());   // stale: its owner is gone
        }

        const int listener = makeSocket();
        if (listener < 0)
            return juce::Result::fail ("Could not create a socket: " + errnoText());
        configureDescriptor (listener);

        if (::bind (listener, reinterpret_cast<const sockaddr*> (&address), sizeof (address)) != 0)
        {
            const auto error = errnoText();
            ::close (listener);
            return juce::Result::fail ("Could not create the agent socket: " + error);
        }
        ::chmod (path.toRawUTF8(), 0600);

        if (::listen (listener, 8) != 0)
        {
            const auto error = errnoText();
            ::close (listener);
            ::unlink (path.toRawUTF8());
            return juce::Result::fail ("Could not listen on the agent socket: " + error);
        }

        struct stat bound {};
        inode = ::lstat (path.toRawUTF8(), &bound) == 0 ? (unsigned long long) bound.st_ino : 0;
        fd = listener;
        file = socketPath;
        exit_cleanup::arm (path);
        return juce::Result::ok();
    }

    LocalSocket LocalServerSocket::accept (int timeoutMilliseconds)
    {
        if (fd < 0)
            return {};
        pollfd waiting { fd, POLLIN, 0 };
        if (::poll (&waiting, 1, timeoutMilliseconds) <= 0)
            return {};
        const int client = acceptClient (fd);
        if (client < 0)
            return {};
        configureDescriptor (client);
        return LocalSocket (client);
    }

    void LocalServerSocket::close() noexcept
    {
        if (fd >= 0)
        {
            exit_cleanup::disarm();
            ::close (fd);
            fd = -1;
            // Remove the file only if it is still the one this object bound;
            // a newer instance may have replaced it after a stale-file check.
            const auto path = file.getFullPathName();
            struct stat current {};
            if (::lstat (path.toRawUTF8(), &current) == 0
                && (unsigned long long) current.st_ino == inode)
                ::unlink (path.toRawUTF8());
        }
        file = juce::File();
        inode = 0;
    }

   #else // ── Platforms without the local socket transport (phase 1) ─────────
    namespace
    {
        juce::Result unsupported()
        {
            return juce::Result::fail ("Agent access is not available on this platform yet");
        }
    }

    bool isLocalSocketSupported() noexcept { return false; }
    juce::File defaultSocketFile() { return {}; }
    juce::Result ensurePrivateDirectory (const juce::File&) { return unsupported(); }
    juce::Result checkPrivateDirectory (const juce::File&) { return unsupported(); }

    LocalSocket::LocalSocket (int fileDescriptor) : fd (fileDescriptor) {}
    LocalSocket::~LocalSocket() = default;
    LocalSocket::LocalSocket (LocalSocket&& other) noexcept
        : fd (std::exchange (other.fd, -1)), inbox (std::move (other.inbox)) {}
    LocalSocket& LocalSocket::operator= (LocalSocket&& other) noexcept
    {
        fd = std::exchange (other.fd, -1);
        inbox = std::move (other.inbox);
        return *this;
    }
    void LocalSocket::close() noexcept { fd = -1; inbox.clear(); }
    void LocalSocket::interrupt() noexcept {}
    juce::Result LocalSocket::connectTo (const juce::File&, LocalSocket&) { return unsupported(); }
    LocalSocket::ReadStatus LocalSocket::readLine (juce::String&, int, int) { return ReadStatus::error; }
    bool LocalSocket::writeLine (const juce::String&, int) { return false; }
    bool LocalSocket::peerIsCurrentUser() const { return false; }
    bool LocalSocket::peerHasHungUp() const noexcept { return true; }

    LocalServerSocket::~LocalServerSocket() = default;
    juce::Result LocalServerSocket::listen (const juce::File&) { return unsupported(); }
    LocalSocket LocalServerSocket::accept (int) { return {}; }
    void LocalServerSocket::close() noexcept {}
   #endif
}
