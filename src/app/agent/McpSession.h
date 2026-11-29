#pragma once

#include "AgentClient.h"
#include <functional>

namespace dishsoap::agent
{
    // The MCP side of the dishsoap-mcp helper: answers initialize, ping and
    // tools/list itself (so an agent sees the tools even before Dish Soap is
    // running) and forwards tools/call to the app. Transport-free: feed it one
    // parsed JSON-RPC message and write back whatever it returns.
    class McpSession
    {
    public:
        using CallApp = std::function<AppConnection::CallResult (const juce::String& tool,
                                                                 const juce::var& arguments)>;

        McpSession (CallApp callApp, std::function<void (const juce::String& clientName)> onInitialize = {});

        // Returns the response, or a void var for notifications.
        juce::var handleMessage (const juce::var& message);
        // Parses one line first; a batch (JSON array) gets an array back.
        juce::var handleLine (const juce::String& line);

        static const juce::StringArray& supportedProtocolVersions();
        const juce::String& getProtocolVersion() const noexcept { return protocolVersion; }

    private:
        juce::var initialize (const juce::var& id, const juce::var& params);
        juce::var callTool (const juce::var& id, const juce::var& params);

        CallApp callApp;
        std::function<void (const juce::String&)> onInitialize;
        juce::String protocolVersion;
    };
}
