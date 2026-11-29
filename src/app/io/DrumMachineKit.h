#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "core/SampleIO.h"

#include <vector>

namespace dishsoap::drum_kit
{
    // Filling the bundled DrumMachine's pads from the host. DrumMachine is a
    // separate VST3, so the host edits the same state DrumMachine saves in a
    // project: <DishSoapDrumMachine> with sixteen positional <Pad> elements,
    // each holding <Layer> elements of base64 WAV audio (DrumMachine.cpp,
    // getStateInformation / setStateInformation). Keep the tags in step.

    inline constexpr const char* pluginName = "Dish Soap DrumMachine";
    inline constexpr const char* rootTag = "DishSoapDrumMachine";
    inline constexpr int numPads = 16;
    inline constexpr int firstSliceNote = 36;   // C1, upward

    struct Slice
    {
        juce::String name;
        const juce::AudioBuffer<float>* audio = nullptr;
        double sampleRate = 44100.0;
    };

    inline bool isDrumMachine (const juce::String& name) { return name == pluginName; }

    inline std::vector<juce::XmlElement*> padElements (juce::XmlElement& kit)
    {
        std::vector<juce::XmlElement*> pads;
        for (auto* pad : kit.getChildWithTagNameIterator ("Pad"))
            pads.push_back (pad);
        return pads;
    }

    inline void emptyPad (juce::XmlElement& pad)
    {
        while (auto* layer = pad.getChildByName ("Layer"))
            pad.removeChildElement (layer, true);
        pad.deleteAllTextElements();   // the original one-sample schema kept audio as Pad text
    }

    // Slice i goes onto pad i (at most sixteen), as if it were dropped on the
    // pad: its sample stack and name are replaced and the pad's own settings
    // (note, choke group, level, pan, tune, filter, sends, output) stay. Its
    // start/end trim and reverse belonged to the old sample, so they reset,
    // and Hold goes on so the slice plays to its end at full level. With
    // `emptyOtherPads`, pads past the last slice lose their samples too.
    // Returns the number of pads filled, or -1 if `kit` is not DrumMachine's.
    inline int fillPads (juce::XmlElement& kit, const std::vector<Slice>& slices, bool emptyOtherPads)
    {
        if (! kit.hasTagName (rootTag))
            return -1;
        auto pads = padElements (kit);
        while ((int) pads.size() < numPads)
            pads.push_back (kit.createNewChildElement ("Pad"));

        const int filled = juce::jmin ((int) slices.size(), numPads);
        for (int i = 0; i < numPads; ++i)
        {
            auto& pad = *pads[(size_t) i];
            if (i < filled)
            {
                const auto& slice = slices[(size_t) i];
                emptyPad (pad);
                pad.setAttribute ("name", slice.name);
                pad.setAttribute ("start", 0.0);
                pad.setAttribute ("end", 1.0);
                pad.setAttribute ("reverse", false);
                pad.setAttribute ("layermode", 0);
                pad.setAttribute ("hold", true);
                auto* layer = pad.createNewChildElement ("Layer");
                layer->setAttribute ("name", slice.name);
                layer->setAttribute ("rate", slice.sampleRate);
                layer->setAttribute ("vellow", 1);
                layer->setAttribute ("velhigh", 127);
                if (slice.audio != nullptr)
                    layer->addTextElement (encodeAudioBase64 (*slice.audio, slice.sampleRate));
            }
            else if (emptyOtherPads)
            {
                emptyPad (pad);
                pad.setAttribute ("name", "-");
                pad.setAttribute ("hold", false);
            }
        }
        return filled;
    }

    // A whole kit for a new DrumMachine: slices on pads 1..n from C1 upward,
    // no choke groups, the other pads empty. Global settings (level, reverb,
    // delay) are left to DrumMachine's defaults.
    inline std::unique_ptr<juce::XmlElement> newKit (const std::vector<Slice>& slices)
    {
        auto kit = std::make_unique<juce::XmlElement> (rootTag);
        kit->setAttribute ("version", 2);
        for (int i = 0; i < numPads; ++i)
        {
            auto* pad = kit->createNewChildElement ("Pad");
            pad->setAttribute ("note", firstSliceNote + i);
            pad->setAttribute ("name", "-");
            pad->setAttribute ("choke", 0);
        }
        fillPads (*kit, slices, true);
        return kit;
    }

    // The MIDI note each pad plays on, in pad order.
    inline std::vector<int> padNotes (const juce::XmlElement& kit)
    {
        std::vector<int> notes;
        for (auto* pad : kit.getChildWithTagNameIterator ("Pad"))
            notes.push_back (juce::jlimit (0, 127, pad->getIntAttribute ("note", firstSliceNote + (int) notes.size())));
        return notes;
    }

    inline int countPadsWithSamples (const juce::XmlElement& kit)
    {
        int count = 0;
        for (auto* pad : kit.getChildWithTagNameIterator ("Pad"))
            if (pad->getChildByName ("Layer") != nullptr || pad->getAllSubText().trim().isNotEmpty())
                ++count;
        return count;
    }
}
