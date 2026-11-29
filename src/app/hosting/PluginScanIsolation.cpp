#include "PluginScanIsolation.h"

#include <utility>

namespace dishsoap
{
    namespace plugin_scan
    {
        juce::File helperBesideCurrentExecutable()
        {
            auto executable = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
           #if JUCE_WINDOWS
            return executable.getSiblingFile ("Dish Soap Plugin Scanner.exe");
           #else
            return executable.getSiblingFile ("Dish Soap Plugin Scanner");
           #endif
        }

        std::unique_ptr<juce::XmlElement> makeResponse (
            const juce::OwnedArray<juce::PluginDescription>& descriptions,
            const juce::String& status, const juce::String& error)
        {
            auto root = std::make_unique<juce::XmlElement> (rootTag);
            root->setAttribute ("protocol", protocolVersion);
            root->setAttribute ("status", status);
            if (error.isNotEmpty()) root->setAttribute ("error", error);
            for (const auto* description : descriptions)
                if (description != nullptr)
                    root->addChildElement (description->createXml().release());
            return root;
        }

        juce::Result parseResponse (const juce::String& xml,
                                    const juce::String& expectedFormat,
                                    const juce::String& expectedFileOrIdentifier,
                                    juce::OwnedArray<juce::PluginDescription>& destination)
        {
            auto document = juce::XmlDocument::parse (xml);
            if (document == nullptr || ! document->hasTagName (rootTag))
                return juce::Result::fail ("Scanner returned an invalid response");
            if (document->getIntAttribute ("protocol") != protocolVersion)
                return juce::Result::fail ("Scanner protocol version mismatch");
            if (document->getStringAttribute ("status") != "ok")
                return juce::Result::fail (document->getStringAttribute ("error", "Plugin probe failed"));

            juce::OwnedArray<juce::PluginDescription> parsed;
            for (auto* child : document->getChildWithTagNameIterator ("PLUGIN"))
            {
                if (parsed.size() >= 512)
                    return juce::Result::fail ("Scanner returned too many plugin descriptions");
                auto description = std::make_unique<juce::PluginDescription>();
                if (! description->loadFromXml (*child))
                    return juce::Result::fail ("Scanner returned an invalid plugin description");
                if (description->pluginFormatName != expectedFormat)
                    return juce::Result::fail ("Scanner returned the wrong plugin format");
                if (description->fileOrIdentifier != expectedFileOrIdentifier)
                    return juce::Result::fail ("Scanner returned the wrong module identifier");
                parsed.add (description.release());
            }
            destination.addArray (parsed);
            parsed.clear (false);
            return juce::Result::ok();
        }

        ProbeResult runHelper (const juce::File& helper, const juce::String& format,
                               const juce::String& fileOrIdentifier, int timeoutMs,
                               const std::function<bool()>& shouldCancel,
                               const juce::String& testMode)
        {
            ProbeResult result;
            if (! helper.existsAsFile())
            {
                result.error = "Plugin scanner helper is missing: " + helper.getFullPathName();
                return result;
            }

            const auto output = juce::File::getSpecialLocation (juce::File::tempDirectory)
                .getNonexistentChildFile ("dishsoap-plugin-probe", ".xml", false);
            juce::StringArray arguments { helper.getFullPathName(), "--format", format,
                                          "--plugin", fileOrIdentifier,
                                          "--output", output.getFullPathName() };
            if (testMode.isNotEmpty()) arguments.addArray ({ "--test-mode", testMode });

            juce::ChildProcess process;
            result.launched = process.start (arguments, 0);
            if (! result.launched)
            {
                result.error = "Could not launch plugin scanner helper";
                return result;
            }

            const auto started = juce::Time::getMillisecondCounterHiRes();
            for (;;)
            {
                if (shouldCancel && shouldCancel())
                {
                    result.cancelled = true;
                    process.kill();
                    process.waitForProcessToFinish (1000);
                    break;
                }
                if (juce::Time::getMillisecondCounterHiRes() - started >= (double) timeoutMs)
                {
                    result.timedOut = true;
                    process.kill();
                    process.waitForProcessToFinish (1000);
                    break;
                }
                if (process.waitForProcessToFinish (20))
                    break;
            }

            if (! result.timedOut && ! result.cancelled)
                result.exitCode = (int) process.getExitCode();
            if (output.existsAsFile())
            {
                if (output.getSize() <= 1024 * 1024)
                    result.responseXml = output.loadFileAsString();
                else
                    result.error = "Plugin scanner response exceeded 1 MB";
                output.deleteFile();
            }
            if (result.timedOut) result.error = "Plugin probe exceeded " + juce::String (timeoutMs) + " ms";
            else if (result.cancelled) result.error = "Plugin scan cancelled";
            else if (result.exitCode != 0) result.error = "Plugin scanner exited with code " + juce::String (result.exitCode);
            else if (result.responseXml.isEmpty() && result.error.isEmpty())
                result.error = "Plugin scanner returned no response";
            return result;
        }
    }

    IsolatedPluginScanner::IsolatedPluginScanner (juce::File helperExecutable,
                                                  std::function<bool()> cancel,
                                                  int timeoutMilliseconds)
        : helper (std::move (helperExecutable)), shouldCancel (std::move (cancel)),
          timeoutMs (juce::jmax (100, timeoutMilliseconds))
    {}

    bool IsolatedPluginScanner::isAvailable() const { return helper.existsAsFile(); }

    bool IsolatedPluginScanner::findPluginTypesFor (
        juce::AudioPluginFormat& format,
        juce::OwnedArray<juce::PluginDescription>& destination,
        const juce::String& fileOrIdentifier)
    {
        const auto probe = plugin_scan::runHelper (helper, format.getName(), fileOrIdentifier,
                                                   timeoutMs, shouldCancel);
        // A user-requested scan cancellation is not evidence that the plugin is
        // defective. Report a completed empty probe so KnownPluginList does not
        // add the interrupted candidate to its crash blacklist.
        if (probe.cancelled)
        {
            const juce::ScopedLock lock (errorLock);
            lastError = probe.error;
            return true;
        }
        if (! probe.succeeded())
        {
            const juce::ScopedLock lock (errorLock);
            lastError = probe.error;
            return false;
        }
        const auto parsed = plugin_scan::parseResponse (probe.responseXml, format.getName(),
                                                        fileOrIdentifier, destination);
        if (parsed.failed())
        {
            const juce::ScopedLock lock (errorLock);
            lastError = parsed.getErrorMessage();
            return false;
        }
        return true;
    }

    juce::String IsolatedPluginScanner::takeLastError()
    {
        const juce::ScopedLock lock (errorLock);
        return std::exchange (lastError, {});
    }
}
