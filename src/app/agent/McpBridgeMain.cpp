// dishsoap-mcp: the stdio MCP server that MCP clients launch. It relays tool
// calls to a running Dish Soap over the per-user local socket. It opens no
// network connection and keeps no state of its own; stdout carries only the
// protocol and diagnostics go to stderr. See docs/AGENT_ACCESS.md.

#include "AgentClient.h"
#include "McpSession.h"
#include "AgentSocket.h"

#include <iostream>
#include <string>

namespace
{
    void printUsage()
    {
        std::cerr << "Usage: dishsoap-mcp [--socket <path>]\n\n"
                     "An MCP server on stdin/stdout for the Dish Soap app running on this\n"
                     "computer. Turn on Settings > General > Agent access in Dish Soap first.\n"
                     "  --socket <path>  connect to this socket (an absolute path) instead of\n"
                     "                   the default (also DISHSOAP_AGENT_SOCKET)\n"
                     "  --print-socket   print the socket path that would be used and exit\n";
    }
}

int main (int argc, char* argv[])
{
    using namespace dishsoap::agent;

    std::ios::sync_with_stdio (false);
    juce::File socketPath = defaultSocketFile();
    for (int i = 1; i < argc; ++i)
    {
        const juce::String arg (argv[i]);
        if (arg == "--socket" && i + 1 < argc)
        {
            const juce::String path (argv[++i]);
            if (! juce::File::isAbsolutePath (path))
            {
                std::cerr << "dishsoap-mcp: --socket needs an absolute path\n";
                return 2;
            }
            socketPath = juce::File (path);
        }
        else if (arg == "--print-socket")
        {
            std::cout << socketPath.getFullPathName() << std::endl;
            return 0;
        }
        else if (arg == "--help" || arg == "-h")
        {
            printUsage();
            return 0;
        }
        else
        {
            std::cerr << "dishsoap-mcp: unknown argument " << arg << "\n";
            printUsage();
            return 2;
        }
    }

    if (! isLocalSocketSupported())
        std::cerr << "dishsoap-mcp: agent access is not available on this platform yet\n";

    AppConnection app (socketPath);
    McpSession session (
        [&app] (const juce::String& tool, const juce::var& arguments)
        {
            return app.callTool (tool, arguments);
        },
        [&app] (const juce::String& clientName)
        {
            app.setClientName (clientName);
            // Connect early so Dish Soap shows the agent as connected as soon
            // as the client starts; failing here is fine, calls retry.
            if (auto connected = app.connect(); connected.failed())
                std::cerr << "dishsoap-mcp: " << connected.getErrorMessage() << "\n";
        });

    std::string line;
    while (std::getline (std::cin, line))
    {
        if (line.find_first_not_of (" \t\r") == std::string::npos)
            continue;
        const auto reply = session.handleLine (juce::String::fromUTF8 (line.data(), (int) line.size()));
        if (! reply.isVoid())
            std::cout << toJsonLine (reply).toStdString() << '\n' << std::flush;
    }
    return 0;
}
