#include "AgentClient.h"

namespace dishsoap::agent
{
    namespace
    {
        // A request that never left can safely be sent again on a fresh
        // connection (the usual case after the app restarted). One that was
        // sent may already have run, so it is never repeated automatically.
        constexpr const char* notSent = "The connection to Dish Soap was closed before the request was sent.";
        constexpr const char* connectionLost = "The connection to Dish Soap closed before it answered; "
                                               "check the project before repeating a change.";
    }

    AppConnection::AppConnection (juce::File socketPath) : socketFile (std::move (socketPath)) {}

    juce::Result AppConnection::connect()
    {
        socket.close();
        hello = juce::var();
        if (auto opened = LocalSocket::connectTo (socketFile, socket); opened.failed())
            return opened;

        juce::var reply;
        const auto greeted = request ("hello", Json()
                                          .set ("protocol", protocolVersion)
                                          .set ("client", clientName),
                                      5000, reply);
        if (greeted.failed())
        {
            socket.close();
            return greeted;
        }
        hello = reply;
        return juce::Result::ok();
    }

    juce::Result AppConnection::request (const juce::String& method, const juce::var& params,
                                         int timeoutMilliseconds, juce::var& result)
    {
        const auto id = nextId++;
        const auto line = toJsonLine (makeRpcRequest (id, method, params));
        // The app would refuse it and close; say why instead of failing to send.
        if ((int) line.getNumBytesAsUTF8() > maxRequestBytes)
            return juce::Result::fail ("The request is larger than Dish Soap accepts ("
                                       + juce::String (maxRequestBytes / (1024 * 1024)) + " MiB).");
        if (! socket.writeLine (line, 10000))
        {
            socket.close();
            return juce::Result::fail (notSent);
        }

        const auto deadline = juce::Time::getMillisecondCounterHiRes() + timeoutMilliseconds;
        for (;;)
        {
            const auto remaining = (int) (deadline - juce::Time::getMillisecondCounterHiRes());
            if (remaining <= 0)
            {
                // A late answer would be misattributed to the next request.
                socket.close();
                return juce::Result::fail ("Dish Soap did not answer in time.");
            }

            juce::String line;
            const auto status = socket.readLine (line, juce::jmin (remaining, 1000), maxResponseBytes);
            if (status == LocalSocket::ReadStatus::timeout)
                continue;
            if (status != LocalSocket::ReadStatus::line)
            {
                socket.close();
                return juce::Result::fail (status == LocalSocket::ReadStatus::tooLong
                                               ? "Dish Soap sent an oversized reply."
                                               : connectionLost);
            }

            juce::var message;
            if (juce::JSON::parse (line, message).failed() || message.getDynamicObject() == nullptr)
                continue;
            if (! message.getDynamicObject()->hasProperty ("id"))
                continue;
            const auto replyId = message.getProperty ("id", juce::var());
            if (replyId.isVoid())
            {
                // An error the app could not tie to a request (e.g. too many agents).
                if (const auto error = message.getProperty ("error", juce::var()); error.isObject())
                {
                    socket.close();
                    return juce::Result::fail (error.getProperty ("message", "Dish Soap refused the connection").toString());
                }
                continue;
            }
            if ((juce::int64) replyId != id)
                continue;

            if (const auto error = message.getProperty ("error", juce::var()); error.isObject())
                return juce::Result::fail (error.getProperty ("message", "Dish Soap reported an error").toString());
            result = message.getProperty ("result", juce::var());
            return juce::Result::ok();
        }
    }

    AppConnection::CallResult AppConnection::callTool (const juce::String& name,
                                                       const juce::var& arguments,
                                                       int timeoutMilliseconds)
    {
        CallResult call;
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            if (! socket.isOpen())
                if (auto connected = connect(); connected.failed())
                {
                    call.error = connected.getErrorMessage();
                    return call;
                }

            juce::var reply;
            const auto answered = request ("callTool", Json()
                                               .set ("name", name)
                                               .set ("arguments", arguments.isVoid() ? juce::var (Json()) : arguments),
                                           timeoutMilliseconds, reply);
            if (answered.failed())
            {
                if (answered.getErrorMessage() == notSent && attempt == 0)
                    continue;
                call.reachable = socket.isOpen();
                call.error = answered.getErrorMessage();
                return call;
            }

            call.reachable = true;
            call.ok = (bool) reply.getProperty ("ok", false);
            call.value = reply.getProperty ("value", juce::var());
            call.error = reply.getProperty ("error", juce::var()).toString();
            if (! call.ok && call.error.isEmpty())
                call.error = "Dish Soap reported an error.";
            return call;
        }
        call.error = notSent;
        return call;
    }
}
