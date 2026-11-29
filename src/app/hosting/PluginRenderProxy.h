#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace dishsoap
{
    // Render-time contract used by PlaybackEngine for an out-of-process plugin.
    // It deliberately excludes editor/state/lifecycle operations, which remain
    // on the controller/message side rather than leaking into the callback.
    class PluginRenderProxy
    {
    public:
        virtual ~PluginRenderProxy() = default;
        virtual bool processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&,
                                   const juce::AudioPlayHead::PositionInfo&) noexcept = 0;
        virtual bool prepareOfflinePass (std::uint64_t) noexcept { return true; }
        virtual bool setParameterValue (int index, float normalisedValue) noexcept = 0;
        virtual int getParameterCount() const noexcept = 0;
        virtual int getLatencySamples() const noexcept = 0;
        virtual bool acceptsMidi() const noexcept = 0;
    };
}
