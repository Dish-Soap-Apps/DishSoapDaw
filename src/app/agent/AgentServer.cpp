#include "AgentServer.h"

#include <juce_events/juce_events.h>
#include <algorithm>

namespace dishsoap::agent
{
    namespace
    {
        juce::String appVersion()
        {
           #ifdef JUCE_APPLICATION_VERSION_STRING
            return JUCE_APPLICATION_VERSION_STRING;
           #else
            return "dev";
           #endif
        }

        // A client name is shown in the app's chrome, so keep it short and
        // printable whatever the helper sent.
        juce::String sanitiseClientName (const juce::var& value)
        {
            juce::String name;
            for (auto c : value.toString().substring (0, 64))
                if (c >= 0x20 && c != 0x7f)
                    name += juce::String::charToString (c);
            name = name.trim();
            return name.isNotEmpty() ? name : juce::String ("Agent");
        }
    }

    struct AgentServer::Shared
    {
        Handler handler;
        std::function<void()> onClientsChanged;
        Dispatch dispatch = Dispatch::messageThread;
        std::atomic<bool> alive { true };
        std::atomic<int>* access = nullptr;

        mutable std::mutex mutex;
        std::vector<ClientInfo> clients;

        void notifyClientsChanged (const std::shared_ptr<Shared>& self)
        {
            if (dispatch == Dispatch::connectionThread)
            {
                if (alive.load() && onClientsChanged) onClientsChanged();
                return;
            }
            std::weak_ptr<Shared> weak = self;
            juce::MessageManager::callAsync ([weak]
            {
                if (auto s = weak.lock(); s != nullptr && s->alive.load() && s->onClientsChanged)
                    s->onClientsChanged();
            });
        }
    };

    // ── One helper connection ───────────────────────────────────────────────
    namespace
    {
        // Message thread only: the request whose handler is running.
        std::shared_ptr<const std::atomic<bool>> requestAbandoned;
    }

    std::shared_ptr<const std::atomic<bool>> currentRequestAbandoned()
    {
        return requestAbandoned;
    }

    class AgentServer::Connection final : public juce::Thread
    {
    public:
        Connection (std::shared_ptr<Shared> s, LocalSocket socket, int clientId)
            : juce::Thread ("Dish Soap agent connection"),
              shared (std::move (s)), connection (std::move (socket))
        {
            info.id = clientId;
        }

        ~Connection() override { stopThread (3000); }

        bool hasFinished() const noexcept { return finished.load(); }

        // Any thread: unblocks a pending read or write and ends the connection.
        void interrupt()
        {
            signalThreadShouldExit();
            const std::lock_guard<std::mutex> lock (socketMutex);
            if (! socketClosed)
                connection.interrupt();
        }

        void run() override
        {
            while (! threadShouldExit())
            {
                juce::String line;
                const auto status = connection.readLine (line, 200, maxRequestBytes);
                if (status == LocalSocket::ReadStatus::timeout)
                    continue;
                if (status == LocalSocket::ReadStatus::tooLong)
                    connection.writeLine (toJsonLine (makeRpcError ({}, rpc::invalidRequest,
                        "Request larger than " + juce::String (maxRequestBytes) + " bytes")), 1000);
                if (status != LocalSocket::ReadStatus::line)
                    break;
                if (line.trim().isEmpty())
                    continue;

                const auto reply = handleLine (line);
                if (! reply.isVoid() && ! connection.writeLine (toJsonLine (reply), 30000))
                    break;
            }

            {
                const std::lock_guard<std::mutex> lock (socketMutex);
                connection.close();
                socketClosed = true;
            }
            if (greeted)
            {
                {
                    const std::lock_guard<std::mutex> lock (shared->mutex);
                    auto& list = shared->clients;
                    list.erase (std::remove_if (list.begin(), list.end(),
                                                [this] (const ClientInfo& c) { return c.id == info.id; }),
                                list.end());
                }
                shared->notifyClientsChanged (shared);
            }
            finished.store (true);
        }

    private:
        juce::var handleLine (const juce::String& line)
        {
            juce::var message;
            if (jsonNestingExceeds (line, 64))
                return makeRpcError ({}, rpc::invalidRequest, "Request nested too deeply");
            if (juce::JSON::parse (line, message).failed() || message.getDynamicObject() == nullptr)
                return makeRpcError ({}, rpc::parseError, "Expected one JSON-RPC object per line");

            const auto id = message.getProperty ("id", juce::var());
            const auto method = message.getProperty ("method", juce::var()).toString();
            const auto params = message.getProperty ("params", juce::var());
            if (! message.getDynamicObject()->hasProperty ("id"))
                return {};   // a notification: nothing to answer
            if (method.isEmpty())
                return makeRpcError (id, rpc::invalidRequest, "Missing method");

            if (method == "hello")
                return hello (id, params);
            if (! greeted)
                return makeRpcError (id, rpc::notReady, "Send hello first");
            if (method == "ping")
                return makeRpcResult (id, Json());

            const auto reply = dispatch (method, params);
            return reply.errorCode != 0 ? makeRpcError (id, reply.errorCode, reply.errorMessage)
                                        : makeRpcResult (id, reply.result);
        }

        juce::var hello (const juce::var& id, const juce::var& params)
        {
            const auto protocol = params.getProperty ("protocol", juce::var());
            if (! (protocol.isInt() || protocol.isInt64()) || (int) protocol != protocolVersion)
                return makeRpcError (id, rpc::invalidRequest,
                    "This Dish Soap speaks agent protocol " + juce::String (protocolVersion)
                    + "; use the dishsoap-mcp helper built with it.");

            info.name = sanitiseClientName (params.getProperty ("client", juce::var()));
            if (! greeted)
            {
                greeted = true;
                {
                    const std::lock_guard<std::mutex> lock (shared->mutex);
                    shared->clients.push_back (info);
                }
                shared->notifyClientsChanged (shared);
            }
            return makeRpcResult (id, Json()
                .set ("app", "Dish Soap")
                .set ("version", appVersion())
                .set ("protocol", protocolVersion)
                .set ("access", accessLevelName (sanitiseAccessLevel (shared->access->load()))));
        }

        Reply dispatch (const juce::String& method, const juce::var& params)
        {
            if (shared->dispatch == Dispatch::connectionThread)
                return shared->alive.load() ? shared->handler (info, method, params)
                                            : Reply { {}, rpc::notReady, "Agent access is closing" };

            struct Pending
            {
                juce::WaitableEvent done;
                Reply reply;
                std::shared_ptr<std::atomic<bool>> abandoned = std::make_shared<std::atomic<bool>> (false);
            };
            auto pending = std::make_shared<Pending>();
            std::weak_ptr<Shared> weak = shared;
            const auto client = info;
            const bool posted = juce::MessageManager::callAsync (
                [weak, pending, client, method, params]
                {
                    // Saved and restored: a long handler runs a modal loop, in
                    // which another client's request can be handled.
                    const juce::ScopedValueSetter<std::shared_ptr<const std::atomic<bool>>>
                        scope (requestAbandoned, pending->abandoned);
                    if (auto s = weak.lock(); s != nullptr && s->alive.load())
                        pending->reply = s->handler (client, method, params);
                    else
                        pending->reply = { {}, rpc::notReady, "Agent access is closing" };
                    pending->done.signal();
                });
            if (! posted)
                return { {}, rpc::internalError, "Dish Soap is not processing requests" };

            // Rendering for analysis can take minutes; the wait is only
            // bounded by shutdown, which the owner signals, or by the client
            // hanging up. Then nobody will read the reply: the handler is told
            // to stop, and run() finds the closed socket and drops the client
            // at once rather than when the work ends.
            while (! pending->done.wait (50))
            {
                if (threadShouldExit())
                    return { {}, rpc::notReady, "Agent access is closing" };
                if (connection.peerHasHungUp())
                {
                    pending->abandoned->store (true);
                    return { {}, rpc::notReady, "The client disconnected" };
                }
            }
            return pending->reply;
        }

        std::shared_ptr<Shared> shared;
        LocalSocket connection;
        std::mutex socketMutex;     // guards close() against interrupt()
        bool socketClosed = false;
        ClientInfo info;
        bool greeted = false;
        std::atomic<bool> finished { false };
    };

    // ── Accept loop ─────────────────────────────────────────────────────────
    class AgentServer::Listener final : public juce::Thread
    {
    public:
        explicit Listener (std::shared_ptr<Shared> s)
            : juce::Thread ("Dish Soap agent listener"), shared (std::move (s)) {}

        ~Listener() override
        {
            stopThread (2000);
            stopConnections();
        }

        juce::Result listen (const juce::File& file) { return server.listen (file); }
        juce::File getFile() const { return server.getFile(); }

        void disconnectAll()
        {
            const std::lock_guard<std::mutex> lock (connectionsMutex);
            for (auto& c : connections)
                c->interrupt();
        }

        void stopConnections()
        {
            std::vector<std::unique_ptr<Connection>> stopping;
            {
                const std::lock_guard<std::mutex> lock (connectionsMutex);
                stopping.swap (connections);
            }
            for (auto& c : stopping) c->interrupt();
            stopping.clear();   // each destructor joins its thread
            server.close();
        }

        void run() override
        {
            int nextId = 0;
            while (! threadShouldExit())
            {
                auto client = server.accept (200);
                reapFinished();
                if (! client.isOpen())
                    continue;

                // Same-user check on top of the private folder: a socket that
                // was somehow reachable still only serves its owner.
                if (! client.peerIsCurrentUser())
                    continue;

                const std::lock_guard<std::mutex> lock (connectionsMutex);
                if ((int) connections.size() >= maxClients)
                {
                    client.writeLine (toJsonLine (makeRpcError ({}, rpc::invalidRequest,
                        "Too many agents are connected to Dish Soap")), 1000);
                    continue;
                }
                auto connection = std::make_unique<Connection> (shared, std::move (client), ++nextId);
                connection->startThread();
                connections.push_back (std::move (connection));
            }
        }

    private:
        void reapFinished()
        {
            std::vector<std::unique_ptr<Connection>> done;
            {
                const std::lock_guard<std::mutex> lock (connectionsMutex);
                for (auto it = connections.begin(); it != connections.end();)
                {
                    if ((*it)->hasFinished())
                    {
                        done.push_back (std::move (*it));
                        it = connections.erase (it);
                    }
                    else
                    {
                        ++it;
                    }
                }
            }
        }

        std::shared_ptr<Shared> shared;
        LocalServerSocket server;
        std::mutex connectionsMutex;
        std::vector<std::unique_ptr<Connection>> connections;
    };

    // ── AgentServer ─────────────────────────────────────────────────────────
    AgentServer::AgentServer (Handler h, std::function<void()> changed, Dispatch d)
        : handler (std::move (h)), onClientsChanged (std::move (changed)), dispatch (d)
    {
    }

    AgentServer::~AgentServer()
    {
        stop();
    }

    juce::Result AgentServer::start (const juce::File& socketPath)
    {
        stop();
        if (! isLocalSocketSupported())
            return juce::Result::fail ("Agent access is not available on this platform yet");

        // Fresh shared state per run: a request queued before a stop() can
        // never execute against a later start().
        auto state = std::make_shared<Shared>();
        state->handler = handler;
        state->onClientsChanged = onClientsChanged;
        state->dispatch = dispatch;
        state->access = &access;

        auto candidate = std::make_unique<Listener> (state);
        if (auto result = candidate->listen (socketPath); result.failed())
            return result;
        candidate->startThread();
        shared = std::move (state);
        listener = std::move (candidate);
        return juce::Result::ok();
    }

    void AgentServer::stop()
    {
        // Pending message-thread requests become no-ops from here on; the
        // connections notice the shutdown within one poll interval.
        if (shared != nullptr)
            shared->alive.store (false);
        listener.reset();
        shared.reset();
    }

    bool AgentServer::isRunning() const
    {
        return listener != nullptr && listener->isThreadRunning();
    }

    juce::File AgentServer::getSocketFile() const
    {
        return listener != nullptr ? listener->getFile() : juce::File();
    }

    std::vector<AgentServer::ClientInfo> AgentServer::getClients() const
    {
        if (shared == nullptr)
            return {};
        const std::lock_guard<std::mutex> lock (shared->mutex);
        return shared->clients;
    }

    void AgentServer::disconnectAll()
    {
        if (listener != nullptr)
            listener->disconnectAll();
    }
}
