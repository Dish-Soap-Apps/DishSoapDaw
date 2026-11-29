#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "core/SampleIO.h"
#include "../model/SlicePlan.h"
#include "AudioSlicer.h"

#include <memory>
#include <vector>

namespace dishsoap::sampler_slices
{
    // "Send to sampler": the bundled Sampler's state (DishSoapSampler.cpp,
    // setStateInformation) with one zone per slice, each on its own key.
    //
    // `clipAudio` is the clip as it sounds on the timeline, starting at the
    // clip's start, so the slice plan's clip times index it directly. Reading
    // the source file at the clip's offset instead would ignore stretch and
    // warp. Returns nullptr if a slice falls outside the audio.
    inline std::unique_ptr<juce::XmlElement> makeState (const juce::AudioBuffer<float>& clipAudio,
                                                        double sampleRate,
                                                        const std::vector<sliceplan::Segment>& segments,
                                                        const juce::String& baseName)
    {
        if (sampleRate <= 0.0 || segments.empty())
            return nullptr;
        auto state = std::make_unique<juce::XmlElement> ("DishSoapSampler");
        state->setAttribute ("version", 2);
        auto* zones = state->createNewChildElement ("Zones");
        for (size_t i = 0; i < segments.size(); ++i)
        {
            const auto& segment = segments[i];
            const auto audio = audio_slicer::renderSlice (clipAudio, sampleRate, segment.startSeconds,
                                                          segment.startSeconds + segment.lengthSeconds,
                                                          false);
            if (audio.getNumSamples() <= 0)
                return nullptr;

            auto* zone = zones->createNewChildElement ("Zone");
            zone->setAttribute ("name", baseName + " " + juce::String ((int) i + 1));
            zone->setAttribute ("rate", sampleRate);
            zone->setAttribute ("keyLow", segment.midiNote);
            zone->setAttribute ("keyHigh", segment.midiNote);
            zone->setAttribute ("velLow", 1);
            zone->setAttribute ("velHigh", 127);
            zone->setAttribute ("root", segment.midiNote);
            zone->setAttribute ("rr", 0);
            zone->setAttribute ("tune", 0.0);
            zone->setAttribute ("gainDb", 0.0);
            zone->setAttribute ("globalRoot", false);
            zone->addTextElement (encodeAudioBase64 (audio, sampleRate));
        }
        return state;
    }
}
