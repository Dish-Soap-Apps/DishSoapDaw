#pragma once

#include "AgentProtocol.h"
#include "AgentSocket.h"

namespace dishsoap::agent
{
    // The helper's connection to the running app. Connects lazily, introduces
    // itself with `hello`, and reconnects once when a call finds the
    // connection gone (the app restarted, or access was toggled).
    class AppConnection
    {
    public:
        struct CallResult
        {
            bool reachable = false;   // false: the app could not be reached at all
            bool ok = false;          // the tool ran and returned `value`
            juce::var value;
            juce::String error;       // why not, written for the agent
        };

        explicit AppConnection (juce::File socketPath);

        void setClientName (const juce::String& name) { clientName = name; }
        juce::Result connect();
        bool isConnected() const noexcept { return socket.isOpen(); }
        void disconnect() { socket.close(); }

        CallResult callTool (const juce::String& name, const juce::var& arguments,
                             int timeoutMilliseconds = 15 * 60 * 1000);

        // The app's hello reply (app, version, protocol, access).
        const juce::var& getHello() const noexcept { return hello; }

    private:
        juce::Result request (const juce::String& method, const juce::var& params,
                              int timeoutMilliseconds, juce::var& result);

        juce::File socketFile;
        juce::String clientName { "MCP client" };
        LocalSocket socket;
        juce::var hello;
        juce::int64 nextId = 1;
    };
}
