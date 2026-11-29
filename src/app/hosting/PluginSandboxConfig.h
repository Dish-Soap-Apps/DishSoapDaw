#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace dishsoap::plugin_sandbox
{
    inline constexpr int configProtocolVersion = 3;
    inline constexpr auto configRootTag = "DISHSOAP_PLUGIN_WORKER";
    inline constexpr std::int64_t maximumConfigBytes = 32 * 1024 * 1024;
    inline constexpr std::int64_t maximumStateBytes = 16 * 1024 * 1024;

    struct Configuration
    {
        juce::PluginDescription description;
        juce::MemoryBlock state;
        juce::AudioProcessor::BusesLayout busesLayout;
        double sampleRate = 44100.0;
        int maximumBlockSize = 512;
        bool midiEffectOnly = false;
    };

    inline std::unique_ptr<juce::XmlElement> makeConfigurationXml (const Configuration& config)
    {
        auto root = std::make_unique<juce::XmlElement> (configRootTag);
        root->setAttribute ("protocol", configProtocolVersion);
        root->setAttribute ("sampleRate", config.sampleRate);
        root->setAttribute ("maximumBlockSize", config.maximumBlockSize);
        root->setAttribute ("midiEffectOnly", config.midiEffectOnly ? 1 : 0);
        root->addChildElement (config.description.createXml().release());
        if (! config.busesLayout.inputBuses.isEmpty()
            || ! config.busesLayout.outputBuses.isEmpty())
        {
            auto buses = std::make_unique<juce::XmlElement> ("BUSES");
            for (const auto& layout : config.busesLayout.inputBuses)
            {
                auto bus = std::make_unique<juce::XmlElement> ("INPUT");
                bus->setAttribute ("layout", layout.getSpeakerArrangementAsString());
                buses->addChildElement (bus.release());
            }
            for (const auto& layout : config.busesLayout.outputBuses)
            {
                auto bus = std::make_unique<juce::XmlElement> ("OUTPUT");
                bus->setAttribute ("layout", layout.getSpeakerArrangementAsString());
                buses->addChildElement (bus.release());
            }
            root->addChildElement (buses.release());
        }
        auto state = std::make_unique<juce::XmlElement> ("STATE");
        state->setAttribute ("encoding", "base64");
        state->addTextElement (config.state.toBase64Encoding());
        root->addChildElement (state.release());
        return root;
    }

    inline juce::Result parseConfigurationXml (const juce::String& text, Configuration& config)
    {
        auto root = juce::XmlDocument::parse (text);
        if (root == nullptr || ! root->hasTagName (configRootTag))
            return juce::Result::fail ("Invalid plugin worker configuration");
        if (root->getIntAttribute ("protocol") != configProtocolVersion)
            return juce::Result::fail ("Plugin worker configuration protocol mismatch");

        config.sampleRate = root->getDoubleAttribute ("sampleRate");
        config.maximumBlockSize = root->getIntAttribute ("maximumBlockSize");
        const int midiEffectOnly = root->getIntAttribute ("midiEffectOnly", -1);
        if (midiEffectOnly != 0 && midiEffectOnly != 1)
            return juce::Result::fail ("Invalid plugin worker role");
        config.midiEffectOnly = midiEffectOnly != 0;
        if (config.sampleRate < 8000.0 || config.sampleRate > 768000.0)
            return juce::Result::fail ("Invalid plugin worker sample rate");
        if (config.maximumBlockSize < 1 || config.maximumBlockSize > 4096)
            return juce::Result::fail ("Invalid plugin worker block size");

        config.busesLayout = {};
        if (const auto* buses = root->getChildByName ("BUSES"))
        {
            for (const auto* bus : buses->getChildIterator())
            {
                const auto layout = juce::AudioChannelSet::fromAbbreviatedString (
                    bus->getStringAttribute ("layout"));
                if (bus->hasTagName ("INPUT"))
                    config.busesLayout.inputBuses.add (layout);
                else if (bus->hasTagName ("OUTPUT"))
                    config.busesLayout.outputBuses.add (layout);
                else
                    return juce::Result::fail ("Invalid plugin bus direction");
            }
            int inputChannels = 0, outputChannels = 0;
            for (const auto& bus : config.busesLayout.inputBuses) inputChannels += bus.size();
            for (const auto& bus : config.busesLayout.outputBuses) outputChannels += bus.size();
            if (config.busesLayout.outputBuses.isEmpty()
                || inputChannels > 32 || outputChannels > 32)
                return juce::Result::fail ("Invalid plugin worker bus layout");
        }
        if (config.midiEffectOnly)
        {
            int inputChannels = 0, outputChannels = 0;
            for (const auto& bus : config.busesLayout.inputBuses) inputChannels += bus.size();
            for (const auto& bus : config.busesLayout.outputBuses) outputChannels += bus.size();
            if (inputChannels != 0 || outputChannels != 0)
                return juce::Result::fail ("MIDI-only worker role cannot use audio channels");
        }

        const auto* plugin = root->getChildByName ("PLUGIN");
        if (plugin == nullptr || ! config.description.loadFromXml (*plugin)
            || config.description.pluginFormatName.isEmpty()
            || config.description.fileOrIdentifier.isEmpty())
            return juce::Result::fail ("Invalid plugin description in worker configuration");

        config.state.reset();
        if (const auto* state = root->getChildByName ("STATE"))
        {
            const auto encoded = state->getAllSubText().trim();
            if (state->getStringAttribute ("encoding") != "base64")
                return juce::Result::fail ("Invalid plugin state in worker configuration");
            if (encoded.isNotEmpty() && ! config.state.fromBase64Encoding (encoded))
                return juce::Result::fail ("Invalid plugin state in worker configuration");
            if ((std::int64_t) config.state.getSize() > maximumStateBytes)
                return juce::Result::fail ("Plugin state exceeds 16 MB");
        }
        return juce::Result::ok();
    }
}
