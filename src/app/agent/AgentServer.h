#pragma once

#include "AgentProtocol.h"
#include "AgentSocket.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace dishsoap::agent
{
    // The app end of agent access: accepts helper connections on the local
    // socket, requires a `hello` first, then hands each `callTool` request to
    // the handler and writes back its reply.
    //
    // Threads: one listener plus one thread per connection. In the app the
    // handler runs on the message thread (requests are posted with
    // MessageManager::callAsync and the connection waits); tests may run it
    // on the connection thread instead. start()/stop() belong to the owner's
    // thread (the message thread in the app).
    class AgentServer
    {
    public:
        struct Reply
        {
            juce::var result;          // used when errorCode == 0
            int errorCode = 0;
            juce::String errorMessage;
        };

        struct ClientInfo
        {
            int id = 0;
            juce::String name;
        };

        using Handler = std::function<Reply (const ClientInfo&, const juce::String& method,
                                             const juce::var& params)>;

        enum class Dispatch { messageThread, connectionThread };

        AgentServer (Handler handler, std::function<void()> onClientsChanged,
                     Dispatch dispatch = Dispatch::messageThread);
        AgentServer (const AgentServer&) = delete;
        AgentServer& operator= (const AgentServer&) = delete;
        ~AgentServer();

        juce::Result start (const juce::File& socketPath);
        void stop();
        bool isRunning() const;
        juce::File getSocketFile() const;

        void setAccessLevel (AccessLevel level) noexcept { access.store ((int) level); }
        AccessLevel getAccessLevel() const noexcept { return sanitiseAccessLevel (access.load()); }

        // Clients that completed `hello`. Call on the owner's thread (the one
        // that calls start()/stop()).
        std::vector<ClientInfo> getClients() const;
        // Drops every open connection; the listener keeps running.
        void disconnectAll();

    private:
        class Connection;
        class Listener;
        struct Shared;

        Handler handler;
        std::function<void()> onClientsChanged;
        Dispatch dispatch;
        std::shared_ptr<Shared> shared;          // one per start()
        std::unique_ptr<Listener> listener;
        std::atomic<int> access { (int) AccessLevel::readOnly };
    };

    // While a request's handler runs on the message thread: a flag that turns
    // true if the client that sent the request hangs up before the reply, so
    // long work (an analysis render) can stop instead of running for nobody.
    // Null outside a handler, and when handlers run on the connection thread.
    std::shared_ptr<const std::atomic<bool>> currentRequestAbandoned();
}
