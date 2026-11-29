#pragma once

#include <juce_core/juce_core.h>
#include <string>

namespace dishsoap::agent
{
    // ── Where the app listens ────────────────────────────────────────────────
    // A per-user Unix domain socket inside a private (0700, owner-only)
    // directory:
    //   Linux: $XDG_RUNTIME_DIR/dishsoap-<uid>/agent.sock (else /tmp/...)
    //   macOS: $TMPDIR/dishsoap-<uid>/agent.sock          (else /tmp/...)
    // DISHSOAP_AGENT_SOCKET overrides the full path (tests, several installs).
    // No TCP port is ever opened.
    bool isLocalSocketSupported() noexcept;
    juce::File defaultSocketFile();

    // Creates `dir` owner-only if missing, tightens it if it is ours, and
    // refuses a directory that is a symlink or belongs to another user.
    juce::Result ensurePrivateDirectory (const juce::File& dir);
    // The client-side check: never connect through a directory someone else
    // could have prepared.
    juce::Result checkPrivateDirectory (const juce::File& dir);

    // One connected stream socket. Move-only; closes on destruction. Reads
    // and writes are bounded by timeouts so no thread can hang on a stalled
    // peer, and writes never raise SIGPIPE.
    class LocalSocket
    {
    public:
        LocalSocket() = default;
        explicit LocalSocket (int fileDescriptor);
        ~LocalSocket();
        LocalSocket (LocalSocket&&) noexcept;
        LocalSocket& operator= (LocalSocket&&) noexcept;
        LocalSocket (const LocalSocket&) = delete;
        LocalSocket& operator= (const LocalSocket&) = delete;

        // Client side. Verifies the directory and that the listening process
        // runs as the current user before returning an open socket.
        static juce::Result connectTo (const juce::File& socketPath, LocalSocket& result);

        bool isOpen() const noexcept { return fd >= 0; }
        void close() noexcept;
        // Makes a read or write blocked in another thread return at once. The
        // caller must ensure close() cannot run concurrently.
        void interrupt() noexcept;

        enum class ReadStatus { line, timeout, closed, tooLong, error };
        // Returns one '\n'-terminated line (without the newline). Bytes after
        // it stay buffered for the next call.
        ReadStatus readLine (juce::String& line, int timeoutMilliseconds, int maxBytes);
        // Writes `line` plus '\n'. False on error or when the peer has not
        // drained the socket within the timeout.
        bool writeLine (const juce::String& line, int timeoutMilliseconds);

        // True when the peer process runs as this process's effective user.
        bool peerIsCurrentUser() const;

        // True once the peer has closed its end (or the connection broke).
        // Does not wait and consumes nothing; buffered or pending request
        // bytes do not count as a hang-up.
        bool peerHasHungUp() const noexcept;

    private:
        int fd = -1;
        std::string inbox;
    };

    // The app's listening socket. Owns the socket file and removes it again.
    class LocalServerSocket
    {
    public:
        LocalServerSocket() = default;
        ~LocalServerSocket();
        LocalServerSocket (const LocalServerSocket&) = delete;
        LocalServerSocket& operator= (const LocalServerSocket&) = delete;

        // Fails (without touching it) when another live process already
        // listens on `socketPath`; a stale file left by a crash is replaced.
        juce::Result listen (const juce::File& socketPath);
        // Waits up to the timeout; returns a closed socket when nobody came.
        LocalSocket accept (int timeoutMilliseconds);
        void close() noexcept;
        bool isListening() const noexcept { return fd >= 0; }
        juce::File getFile() const { return file; }

    private:
        int fd = -1;
        juce::File file;
        unsigned long long inode = 0;
    };
}
