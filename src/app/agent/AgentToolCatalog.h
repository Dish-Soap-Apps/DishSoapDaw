#pragma once

#include <juce_core/juce_core.h>
#include <vector>

namespace dishsoap::agent
{
    // One tool an agent can call. The same list drives the helper's MCP
    // tools/list answer and the app's dispatcher, so the two cannot disagree.
    struct ToolSpec
    {
        const char* name;
        const char* title;
        const char* description;
        const char* inputSchemaJson;   // JSON Schema (draft 2020-12 subset)
        bool edits;                    // needs "Read and edit" access
        bool idempotent;
        bool destructive = false;      // removes something (still one undo step)
    };

    const std::vector<ToolSpec>& toolCatalog();
    const ToolSpec* findTool (const juce::String& name);

    // The MCP `tools/list` entry for a spec (name, title, description,
    // inputSchema, annotations).
    juce::var toolToMcp (const ToolSpec&);

    // Guidance returned in the MCP initialize result.
    juce::String serverInstructions();
}
