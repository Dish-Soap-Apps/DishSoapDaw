#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace dishsoap
{
    class BreathEngineProcessor final : public PluginBase
    {
    public:
        BreathEngineProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        static constexpr int scopeSize = 320;
        std::array<std::atomic<float>, scopeSize> uiScope {};
        std::array<std::atomic<float>, 12> uiHoles {};
        std::atomic<int> uiScopeWrite { 0 }, uiActiveVoices { 0 }, uiModel { 0 };
        std::atomic<float> uiBreath { 0.0f }, uiBore { 0.0f }, uiBell { 0.0f }, uiOutput { 0.0f };

        enum ParameterIndex
        {
            model, voiceMode, breath, embouchure, reed, bore, bell, turbulence,
            attack, release, overblow, growl, vibratoRate, vibratoDepth, keyNoise,
            brightness, body, room, width, output, pitchRange, parameterCount
        };

    private:
        struct Voice
        {
            int note = -1, channel = 1, write = 0;
            float velocity = 0.0f, pressure = 0.0f, timbre = 0.0f, frequency = 0.0f;
            float envelope = 0.0f, breathState = 0.0f, boreFilter = 0.0f, boreOffset = 0.0f, air = 0.0f;
            float bodyLow = 0.0f, bodyHigh = 0.0f, lipState = 0.0f, lipVelocity = 0.0f;
            bool keyDown = false, sustained = false, releasing = false;
            std::uint64_t age = 0;
            std::uint32_t noise = 1;
            double phase = 0.0, vibratoPhase = 0.0;
            std::vector<float> delay;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParameters();
        void handleMidi (const juce::MidiMessage&);
        void processRange (juce::AudioBuffer<float>&, int, int);
        Voice& allocateVoice (int note, int channel);
        float renderVoice (Voice&, const std::array<float, parameterCount>&) noexcept;
        static float interpolatedDelay (const Voice&, float) noexcept;
        static float noiseSample (std::uint32_t&) noexcept;
        static float protect (float) noexcept;

        std::array<std::atomic<float>*, parameterCount> parameterPointers {};
        std::array<float, parameterCount> values {};
        std::array<juce::SmoothedValue<float>, parameterCount> smoothers;
        std::array<bool, parameterCount> smoothed {};
        juce::SmoothedValue<float> modelLevel;   // dB, the selected model's fixed level
        std::array<Voice, 16> voices {};
        std::array<float, 16> pitchBend {}, channelPressure {}, channelTimbre {}, channelBreath {};
        std::uint64_t ageCounter = 0;
        bool sustainDown = false, smoothersReady = false;
        float expression = 1.0f, modWheel = 0.0f;
        double sampleRate = 48000.0;

        std::array<std::vector<float>, 2> roomDelay;
        int roomWrite = 0, scopeDivider = 0;
        std::array<float, 2> dcInput {}, dcOutput {}, roomDamp {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BreathEngineProcessor)
    };
}
