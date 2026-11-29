#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace dishsoap
{
    class ClapHostChangeSource
    {
    public:
        enum Change : std::uint32_t
        {
            audioPorts = 1u << 0,
            notePorts = 1u << 1,
            parameterTopology = 1u << 2
        };

        virtual ~ClapHostChangeSource() = default;
        virtual std::uint32_t consumeClapHostChanges() noexcept = 0;
        virtual void resumeAfterClapHostChanges() noexcept = 0;
        virtual void freezeClapParameterTopology() noexcept = 0;
        virtual bool isClapParameterTopologyChanging() const noexcept = 0;
    };

    // JUCE-facing adapter for the open CLAP ABI. Keeping CLAP behind
    // AudioPluginFormat means the existing KnownPluginList, chooser, project
    // descriptions, scanner helper and runtime worker can treat it exactly like
    // the already-supported native formats.
    class ClapPluginFormat final : public juce::AudioPluginFormat
    {
    public:
        juce::String getName() const override;
        void findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>&,
                                  const juce::String& fileOrIdentifier) override;
        bool fileMightContainThisPluginType (const juce::String&) override;
        juce::String getNameOfPluginFromIdentifier (const juce::String&) override;
        bool pluginNeedsRescanning (const juce::PluginDescription&) override;
        bool doesPluginStillExist (const juce::PluginDescription&) override;
        bool canScanForPlugins() const override { return true; }
        bool isTrivialToScan() const override   { return false; }
        juce::StringArray searchPathsForPlugins (const juce::FileSearchPath&, bool recursive,
                                                  bool allowAsync = false) override;
        juce::FileSearchPath getDefaultLocationsToSearch() override;
        bool requiresUnblockedMessageThreadDuringCreation (
            const juce::PluginDescription&) const override { return false; }

    private:
        void createPluginInstance (const juce::PluginDescription&, double sampleRate,
                                   int blockSize, PluginCreationCallback) override;
    };

    void addClapFormatToManager (juce::AudioPluginFormatManager&);
}
