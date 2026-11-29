#pragma once

#include "AgentHost.h"
#include "AgentProtocol.h"

namespace dishsoap::agent
{
    struct ToolOutcome
    {
        bool ok = false;
        juce::var value;      // the tool's result when ok
        juce::String error;   // a message meant for the agent (and its user) otherwise
    };

    // Runs one catalogued tool against the host. Message thread in the app;
    // any thread in tests. Write tools are refused below AccessLevel::readWrite
    // and each successful write is exactly one undo transaction named
    // "Agent: <action>". Never throws.
    ToolOutcome callTool (AgentHost& host, AccessLevel access,
                          const juce::String& toolName, const juce::var& arguments);
}
