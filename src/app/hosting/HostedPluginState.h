#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace dishsoap::hosted_state
{
    // A plug-in's own saved state (what its getStateInformation writes) is not
    // what the host stores for it. JUCE's VST3 host saves and restores
    // <VST3PluginState> with the plug-in's component state in base64 under
    // <IComponent>, and its setStateInformation ignores anything else. These
    // helpers move between the two, so the host can build or edit a bundled
    // plug-in's state (Sampler zones, DrumMachine pads) and hand it over.

    inline constexpr const char* vst3EnvelopeTag = "VST3PluginState";
    inline constexpr const char* vst3ComponentTag = "IComponent";

    inline bool isVst3Format (const juce::PluginDescription& description)
    {
        return description.pluginFormatName == "VST3";
    }

    inline std::unique_ptr<juce::XmlElement> envelopeXml (const juce::MemoryBlock& hosted)
    {
        auto xml = juce::AudioProcessor::getXmlFromBinary (hosted.getData(), (int) hosted.getSize());
        if (xml != nullptr && xml->hasTagName (vst3EnvelopeTag))
            return xml;
        return nullptr;
    }

    inline bool isVst3Envelope (const juce::MemoryBlock& hosted)
    {
        return envelopeXml (hosted) != nullptr;
    }

    // The plug-in's own state inside what the host holds. Anything that is not
    // a VST3 envelope is already the plug-in's own state and comes back as is.
    inline juce::MemoryBlock pluginState (const juce::MemoryBlock& hosted)
    {
        const auto envelope = envelopeXml (hosted);
        if (envelope == nullptr)
            return hosted;
        juce::MemoryBlock component;
        if (auto* element = envelope->getChildByName (vst3ComponentTag))
            component.fromBase64Encoding (element->getAllSubText().trim());
        return component;
    }

    // What the host should store for a VST3 whose own state is `state`.
    // JUCE plug-ins keep nothing in their edit controller, so the component
    // state alone restores them completely.
    inline juce::MemoryBlock vst3Envelope (const juce::MemoryBlock& state)
    {
        juce::XmlElement envelope (vst3EnvelopeTag);
        envelope.createNewChildElement (vst3ComponentTag)->addTextElement (state.toBase64Encoding());
        juce::MemoryBlock hosted;
        juce::AudioProcessor::copyXmlToBinary (envelope, hosted);
        return hosted;
    }

    // State to store for a plug-in described by `description`.
    inline juce::MemoryBlock hostedStateFor (const juce::PluginDescription& description,
                                             const juce::MemoryBlock& state)
    {
        return isVst3Format (description) ? vst3Envelope (state) : state;
    }

    // `hosted` with the plug-in's own state replaced by `state`, keeping the
    // rest of the envelope (a controller state, if a plug-in wrote one).
    inline juce::MemoryBlock withPluginState (const juce::MemoryBlock& hosted,
                                              const juce::MemoryBlock& state)
    {
        auto envelope = envelopeXml (hosted);
        if (envelope == nullptr)
            return state;
        auto* component = envelope->getChildByName (vst3ComponentTag);
        if (component == nullptr)
            component = envelope->createNewChildElement (vst3ComponentTag);
        component->deleteAllTextElements();
        component->addTextElement (state.toBase64Encoding());
        juce::MemoryBlock result;
        juce::AudioProcessor::copyXmlToBinary (*envelope, result);
        return result;
    }

    // Convenience for the XML-state bundled plug-ins.
    inline std::unique_ptr<juce::XmlElement> pluginXml (const juce::MemoryBlock& hosted)
    {
        const auto state = pluginState (hosted);
        return juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    }

    inline juce::MemoryBlock binaryFromXml (const juce::XmlElement& xml)
    {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (xml, block);
        return block;
    }
}
