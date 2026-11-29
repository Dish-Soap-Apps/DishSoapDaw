#include "PluginScanIsolation.h"
#include "ClapPluginFormat.h"

#include <juce_audio_utils/juce_audio_utils.h>

namespace
{
    juce::String valueAfter (const juce::StringArray& args, const juce::String& option)
    {
        const int index = args.indexOf (option);
        return juce::isPositiveAndBelow (index + 1, args.size()) ? args[index + 1] : juce::String();
    }

    int writeFailure (const juce::File& output, const juce::String& message, int exitCode)
    {
        juce::OwnedArray<juce::PluginDescription> none;
        output.replaceWithText (dishsoap::plugin_scan::makeResponse (none, "error", message)->toString());
        return exitCode;
    }
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (juce::String::fromUTF8 (argv[i]));
    const auto formatName = valueAfter (args, "--format");
    const auto identifier = valueAfter (args, "--plugin");
    const juce::File output (valueAfter (args, "--output"));
    const auto testMode = valueAfter (args, "--test-mode");
    if (output.getFullPathName().isEmpty()) return 2;
    if (testMode == "fail") return 86;
    if (testMode == "hang")
    {
        juce::Thread::sleep (10000);
        return 87;
    }
    if (formatName.isEmpty() || identifier.isEmpty())
        return writeFailure (output, "Missing format or plugin identifier", 3);

    try
    {
        juce::OwnedArray<juce::PluginDescription> found;
        if (testMode == "success")
        {
            auto description = std::make_unique<juce::PluginDescription>();
            description->name = "Isolation Test Plugin";
            description->descriptiveName = description->name;
            description->pluginFormatName = formatName;
            description->fileOrIdentifier = identifier;
            description->manufacturerName = "Dish Soap Tests";
            description->uniqueId = 0x44535054;
            found.add (description.release());
        }
        else
        {
            juce::AudioPluginFormatManager formats;
            juce::addDefaultFormatsToManager (formats);
            dishsoap::addClapFormatToManager (formats);
            juce::AudioPluginFormat* selected = nullptr;
            for (auto* format : formats.getFormats())
                if (format->getName() == formatName) selected = format;
            if (selected == nullptr)
                return writeFailure (output, "Unsupported plugin format: " + formatName, 4);
            selected->findAllTypesForFile (found, identifier);
        }
        if (! output.replaceWithText (dishsoap::plugin_scan::makeResponse (found)->toString()))
            return 5;
        return 0;
    }
    catch (const std::exception& error)
    {
        return writeFailure (output, "Plugin scanner exception: " + juce::String (error.what()), 6);
    }
    catch (...)
    {
        return writeFailure (output, "Unknown plugin scanner exception", 7);
    }
}
