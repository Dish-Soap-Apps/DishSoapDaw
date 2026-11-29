#pragma once

#include <juce_core/juce_core.h>
#include <cmath>

// ─────────────────────────────────────────────────────────────────────────────
//  Agent access: the private, local-only protocol between the running app and
//  the `dishsoap-mcp` helper that MCP clients launch over stdio.
//
//    MCP client ──stdio (MCP / JSON-RPC)──▶ dishsoap-mcp ──Unix socket──▶ app
//
//  The helper owns the MCP lifecycle (initialize, tools/list, ...). The app
//  only answers three methods on a per-user Unix domain socket:
//
//    hello    { protocol, client }      → { app, version, protocol, access }
//    callTool { name, arguments }       → { ok, value } | { ok:false, error }
//    ping     {}                        → {}
//
//  Framing is one compact JSON-RPC 2.0 object per line (UTF-8, '\n').
//  The app opens no network port; see docs/AGENT_ACCESS.md.
// ─────────────────────────────────────────────────────────────────────────────
namespace dishsoap::agent
{
    inline constexpr int protocolVersion = 1;

    // Largest single request the app accepts. Tool arguments are small (the
    // biggest is a MIDI clip's note list); anything larger is refused and the
    // connection closed rather than buffered.
    inline constexpr int maxRequestBytes = 1 << 20;
    // Largest response the helper accepts from the app.
    inline constexpr int maxResponseBytes = 32 << 20;
    // Simultaneous helper connections. One per MCP client session is normal.
    inline constexpr int maxClients = 4;

    // What connected agents may do. Stored in app settings; Off is the default.
    enum class AccessLevel { off = 0, readOnly = 1, readWrite = 2 };

    inline AccessLevel sanitiseAccessLevel (int value) noexcept
    {
        return value == 1 ? AccessLevel::readOnly
             : value == 2 ? AccessLevel::readWrite
                          : AccessLevel::off;
    }

    inline juce::String accessLevelName (AccessLevel level)
    {
        switch (level)
        {
            case AccessLevel::readOnly:  return "read";
            case AccessLevel::readWrite: return "edit";
            case AccessLevel::off:
            default:                     return "off";
        }
    }

    // JSON-RPC 2.0 error codes used on the app socket.
    namespace rpc
    {
        inline constexpr int parseError     = -32700;
        inline constexpr int invalidRequest = -32600;
        inline constexpr int methodNotFound = -32601;
        inline constexpr int invalidParams  = -32602;
        inline constexpr int internalError  = -32603;
        inline constexpr int notReady       = -32002;   // hello not sent yet / shutting down
    }

    // ── JSON helpers shared by both processes ────────────────────────────────

    // JUCE's JSON parser recurses per nesting level, so a hostile line of
    // a million '[' could exhaust a thread's stack. Real requests nest a few
    // levels; check before parsing. Strings are skipped exactly as JUCE reads
    // them, which includes single-quoted ones.
    inline bool jsonNestingExceeds (const juce::String& text, int maxDepth)
    {
        int depth = 0;
        juce::juce_wchar quote = 0;
        bool escaped = false;
        for (auto c : text)
        {
            if (quote != 0)
            {
                if (escaped)         escaped = false;
                else if (c == '\\') escaped = true;
                else if (c == quote) quote = 0;
                continue;
            }
            if (c == '"' || c == '\'')
                quote = c;
            else if (c == '[' || c == '{')
            {
                if (++depth > maxDepth)
                    return true;
            }
            else if (c == ']' || c == '}')
                depth = juce::jmax (0, depth - 1);
        }
        return false;
    }
    inline juce::String toJsonLine (const juce::var& value)
    {
        // Six decimals: results are rounded to at most that, and JUCE would
        // otherwise print -23.2 as -23.199999999999999.
        return juce::JSON::toString (value, juce::JSON::FormatOptions{}
                                                .withSpacing (juce::JSON::Spacing::none)
                                                .withMaxDecimalPlaces (6));
    }

    // Non-finite doubles have no JSON spelling; they become null.
    inline juce::var number (double value)
    {
        return std::isfinite (value) ? juce::var (value) : juce::var();
    }

    // Round for presentation, so a result does not carry 15 noisy digits.
    inline juce::var rounded (double value, int decimals = 3)
    {
        if (! std::isfinite (value))
            return {};
        const double scale = std::pow (10.0, decimals);
        return juce::var (std::round (value * scale) / scale);
    }

    class Json
    {
    public:
        Json() : object (new juce::DynamicObject()) {}

        Json& set (const juce::Identifier& key, const juce::var& value)
        {
            object->setProperty (key, value);
            return *this;
        }

        juce::var get() const { return juce::var (object.get()); }
        operator juce::var() const { return get(); }

    private:
        juce::DynamicObject::Ptr object;
    };

    inline juce::var makeRpcResult (const juce::var& id, const juce::var& result)
    {
        return Json().set ("jsonrpc", "2.0").set ("id", id).set ("result", result);
    }

    inline juce::var makeRpcError (const juce::var& id, int code, const juce::String& message)
    {
        return Json().set ("jsonrpc", "2.0").set ("id", id)
                     .set ("error", Json().set ("code", code).set ("message", message));
    }

    inline juce::var makeRpcRequest (const juce::var& id, const juce::String& method,
                                     const juce::var& params)
    {
        return Json().set ("jsonrpc", "2.0").set ("id", id)
                     .set ("method", method).set ("params", params);
    }
}
