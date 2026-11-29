#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>

namespace dishsoap
{
    namespace plugin_scan
    {
        inline constexpr const char* rootTag = "DISHSOAP_PLUGIN_SCAN";
        inline constexpr int protocolVersion = 1;

        juce::File helperBesideCurrentExecutable();
        std::unique_ptr<juce::XmlElement> makeResponse (
            const juce::OwnedArray<juce::PluginDescription>& descriptions,
            const juce::String& status = "ok", const juce::String& error = {});
        juce::Result parseResponse (const juce::String& xml,
                                    const juce::String& expectedFormat,
                                    const juce::String& expectedFileOrIdentifier,
                                    juce::OwnedArray<juce::PluginDescription>& destination);

        struct ProbeResult
        {
            bool launched = false;
            bool timedOut = false;
            bool cancelled = false;
            int exitCode = -1;
            juce::String responseXml;
            juce::String error;

            bool succeeded() const noexcept
            {
                return launched && ! timedOut && ! cancelled && exitCode == 0
                    && responseXml.isNotEmpty();
            }
        };

        ProbeResult runHelper (const juce::File& helper, const juce::String& format,
                               const juce::String& fileOrIdentifier, int timeoutMs,
                               const std::function<bool()>& shouldCancel = {},
                               const juce::String& testMode = {});
    }

    // KnownPluginList calls this object from its scan thread. Each call launches
    // a fresh helper, so native plugin code never enters the DAW process and a
    // crash cannot poison the remainder of a scan.
    class IsolatedPluginScanner final : public juce::KnownPluginList::CustomScanner
    {
    public:
        explicit IsolatedPluginScanner (juce::File helperExecutable,
                                        std::function<bool()> cancel = {},
                                        int timeoutMilliseconds = 30000);

        bool findPluginTypesFor (juce::AudioPluginFormat&,
                                 juce::OwnedArray<juce::PluginDescription>&,
                                 const juce::String& fileOrIdentifier) override;
        void scanFinished() override {}

        bool isAvailable() const;
        juce::String takeLastError();

    private:
        juce::File helper;
        std::function<bool()> shouldCancel;
        int timeoutMs = 30000;
        juce::CriticalSection errorLock;
        juce::String lastError;
    };
}
