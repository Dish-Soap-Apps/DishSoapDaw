#include "McpSession.h"
#include "AgentToolCatalog.h"

namespace dishsoap::agent
{
    namespace
    {
        juce::var textContent (const juce::String& text)
        {
            juce::Array<juce::var> content;
            content.add (Json().set ("type", "text").set ("text", text));
            return content;
        }

        juce::var toolError (const juce::String& message)
        {
            return Json().set ("content", textContent (message)).set ("isError", true);
        }
    }

    McpSession::McpSession (CallApp app, std::function<void (const juce::String&)> initialized)
        : callApp (std::move (app)), onInitialize (std::move (initialized)),
          protocolVersion (supportedProtocolVersions()[0])
    {
    }

    const juce::StringArray& McpSession::supportedProtocolVersions()
    {
        // Newest first; the first entry is offered when the client asks for
        // one this helper does not know.
        static const juce::StringArray versions { "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05" };
        return versions;
    }

    juce::var McpSession::handleLine (const juce::String& line)
    {
        juce::var message;
        if (jsonNestingExceeds (line, 64))
            return makeRpcError ({}, rpc::invalidRequest, "Message nested too deeply");
        if (juce::JSON::parse (line, message).failed())
            return makeRpcError ({}, rpc::parseError, "Invalid JSON");

        if (const auto* batch = message.getArray())
        {
            if (batch->isEmpty())
                return makeRpcError ({}, rpc::invalidRequest, "Empty batch");
            juce::Array<juce::var> replies;
            for (const auto& item : *batch)
                if (auto reply = handleMessage (item); ! reply.isVoid())
                    replies.add (reply);
            return replies.isEmpty() ? juce::var() : juce::var (replies);
        }
        return handleMessage (message);
    }

    juce::var McpSession::handleMessage (const juce::var& message)
    {
        auto* object = message.getDynamicObject();
        if (object == nullptr)
            return makeRpcError ({}, rpc::invalidRequest, "Expected a JSON-RPC object");

        const bool isRequest = object->hasProperty ("id");
        const auto id = object->getProperty ("id");
        const auto method = object->getProperty ("method").toString();
        const auto params = object->getProperty ("params");

        if (! isRequest)
            return {};   // notifications (initialized, cancelled, ...) need no answer
        if (method.isEmpty())
            return makeRpcError (id, rpc::invalidRequest, "Missing method");

        if (method == "initialize") return initialize (id, params);
        if (method == "ping")       return makeRpcResult (id, Json());
        if (method == "tools/list")
        {
            juce::Array<juce::var> tools;
            for (const auto& tool : toolCatalog())
                tools.add (toolToMcp (tool));
            return makeRpcResult (id, Json().set ("tools", tools));
        }
        if (method == "tools/call") return callTool (id, params);
        return makeRpcError (id, rpc::methodNotFound, "Method not found: " + method);
    }

    juce::var McpSession::initialize (const juce::var& id, const juce::var& params)
    {
        const auto requested = params.getProperty ("protocolVersion", juce::var()).toString();
        protocolVersion = supportedProtocolVersions().contains (requested)
                              ? requested : supportedProtocolVersions()[0];

        const auto client = params.getProperty ("clientInfo", juce::var());
        auto name = client.getProperty ("title", juce::var()).toString();
        if (name.isEmpty())
            name = client.getProperty ("name", juce::var()).toString();
        if (onInitialize)
            onInitialize (name.isNotEmpty() ? name : juce::String ("MCP client"));

        return makeRpcResult (id, Json()
            .set ("protocolVersion", protocolVersion)
            .set ("capabilities", Json().set ("tools", Json().set ("listChanged", false)))
            .set ("serverInfo", Json()
                .set ("name", "dishsoap-mcp")
                .set ("title", "Dish Soap")
                .set ("version", "1"))
            .set ("instructions", serverInstructions()));
    }

    juce::var McpSession::callTool (const juce::var& id, const juce::var& params)
    {
        const auto name = params.getProperty ("name", juce::var()).toString();
        if (findTool (name) == nullptr)
            return makeRpcError (id, rpc::invalidParams, "Unknown tool: " + name);

        auto arguments = params.getProperty ("arguments", juce::var());
        if (! arguments.isVoid() && arguments.getDynamicObject() == nullptr)
            return makeRpcError (id, rpc::invalidParams, "Tool arguments must be an object");

        const auto call = callApp (name, arguments);
        if (! call.reachable)
        {
            auto message = "Dish Soap could not be reached. " + call.error;
            if (! call.error.containsIgnoreCase ("agent access"))
                message << " Dish Soap must be running with Settings > General > Agent access turned on.";
            return makeRpcResult (id, toolError (message));
        }
        if (! call.ok)
            return makeRpcResult (id, toolError (call.error));

        auto result = Json().set ("content", textContent (toJsonLine (call.value)))
                            .set ("isError", false);
        // Structured results arrived with the 2025-06-18 revision.
        if (call.value.isObject() && protocolVersion >= juce::String ("2025-06-18"))
            result.set ("structuredContent", call.value);
        return makeRpcResult (id, result);
    }
}
