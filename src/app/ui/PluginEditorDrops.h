#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace dishsoap::plugin_editor_drops
{
    // A plug-in's own editor runs its own toolkit (each bundled plug-in carries
    // its own copy of JUCE), so Dish Soap's in-app drags cannot see into it.
    // Where a sample drag crosses one, Dish Soap hands the drag to the system's
    // drag and drop, which delivers it to the plug-in's own window at the
    // pointer: Beats and DrumMachine load the pad under it, samplers take it
    // anywhere, and third-party editors that accept file drops get it too.
    //
    // The hand-off itself is the JUCE patch in cmake/JuceDragDropFixes.cmake. It
    // calls the native function stored under handOffProperty on the drag
    // container component with (screenX, screenY, drag description) and starts
    // a system file drag with the files it returns.
    inline constexpr const char* handOffProperty  = "dishsoapSystemDragHandOff";
    inline constexpr const char* dropZoneProperty = "dishsoapPluginEditorDropZone";

    // Marks the area showing a plug-in's custom editor (not Dish Soap's
    // generic controls, which take no files).
    inline void markDropZone (juce::Component& component, bool isDropZone)
    {
        if (isDropZone)
            component.getProperties().set (dropZoneProperty, true);
        else
            component.getProperties().remove (dropZoneProperty);
    }

    inline bool isInDropZone (const juce::Component* component)
    {
        for (; component != nullptr; component = component->getParentComponent())
            if ((bool) component->getProperties()[dropZoneProperty])
                return true;
        return false;
    }

    // The component a drag is over, found as JUCE finds drop targets. A drag
    // that may leave the window (the browser's) shows its image in a window
    // of its own under the pointer. Desktop::findComponentAt counts that
    // window as covering everything below it; this looks past windows that
    // take no clicks, such as that one.
    inline juce::Component* componentUnderDrag (juce::Point<int> screenPosition)
    {
        auto& desktop = juce::Desktop::getInstance();
        for (auto i = desktop.getNumComponents(); --i >= 0;)   // front to back
        {
            auto* window = desktop.getComponent (i);
            if (auto* peer = window->getPeer(); peer != nullptr && peer->isMinimised())
                continue;
            if (auto* hit = window->getComponentAt (window->getLocalPoint (nullptr, screenPosition)))
                return hit;
        }
        return nullptr;
    }

    // Whether a drag at this screen position is over a plug-in editor in one
    // of the app's own windows, docked or popped out.
    inline bool isOverMarkedEditor (juce::Point<int> screenPosition)
    {
        return isInDropZone (componentUnderDrag (screenPosition));
    }

    // What a drag offers a plug-in: a sample from the browser ("file:<path>")
    // that still exists. Presets and the app's own items stay in the app.
    inline juce::StringArray filesFor (const juce::var& description)
    {
        const auto text = description.toString();
        if (! text.startsWith ("file:"))
            return {};
        const juce::File file (text.substring (5));
        if (! file.existsAsFile())
            return {};
        return juce::StringArray (file.getFullPathName());
    }

    // What the system drag carries for a file. JUCE's X11 drag writes
    // "file://" + the raw path into its uri-list; a percent-encoded URI is
    // what every receiving toolkit (and JUCE's own decoder) reads correctly,
    // even for paths with spaces. Windows and macOS take plain paths.
    inline juce::String systemDragItem (const juce::String& path)
    {
       #if JUCE_LINUX || JUCE_BSD
        // Segment by segment: the separators must stay literal slashes.
        auto segments = juce::StringArray::fromTokens (path, "/", "");
        for (auto& segment : segments)
            segment = juce::URL::addEscapeChars (segment, false);
        return "file://" + segments.joinIntoString ("/");
       #else
        return path;
       #endif
    }

    // isOverPluginEditor (screen position) decides where the system takes over.
    inline void installHandOff (juce::Component& dragContainer,
                                std::function<bool (juce::Point<int>)> isOverPluginEditor)
    {
        juce::var::NativeFunction hook = [decide = std::move (isOverPluginEditor)]
            (const juce::var::NativeFunctionArgs& args) -> juce::var
        {
            if (args.numArguments < 3 || decide == nullptr)
                return {};
            const auto files = filesFor (args.arguments[2]);
            if (files.isEmpty()
                || ! decide ({ (int) args.arguments[0], (int) args.arguments[1] }))
                return {};
            juce::Array<juce::var> result;
            for (const auto& file : files)
                result.add (systemDragItem (file));
            return result;
        };
        dragContainer.getProperties().set (handOffProperty, juce::var (std::move (hook)));
    }
}
