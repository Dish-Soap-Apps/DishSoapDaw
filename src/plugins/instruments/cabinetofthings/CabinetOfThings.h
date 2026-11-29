#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace dishsoap
{
    class CabinetOfThingsProcessor final : public PluginBase
    {
    public:
        CabinetOfThingsProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        static constexpr int modeCount = 8;
        static constexpr int scopeSize = 320;
        std::array<std::atomic<float>, 18> uiObjectEnergy {};
        std::array<std::atomic<float>, scopeSize> uiScope {};
        std::atomic<int> uiScopeWrite { 0 }, uiActiveVoices { 0 }, uiModel { 0 };
        // The four meters, each a peak that falls back between blocks.
        // uiStrike: the hit itself, the strike envelope of the hardest voice
        // (1 = a full-velocity hit). uiModes: the ringing modes of all voices
        // summed, before drive, body, tone and room. uiRoom: what the room
        // (and the sympathetic strings) add to the output. uiOutputLevel:
        // what leaves the plug-in.
        std::atomic<float> uiStrike { 0.0f }, uiModes { 0.0f }, uiRoom { 0.0f }, uiOutputLevel { 0.0f };

        enum ParameterIndex
        {
            model, mallet, strike, material, size, damping, body, buzz, mechanics,
            sympathy, attack, decay, release, velocityCurve, tone, drive, motionRate,
            motionDepth, room, width, output, pitchRange, parameterCount
        };

    private:
        struct Voice
        {
            int note = -1, channel = 1, objectModel = 0;
            float velocity = 0.0f, pressure = 0.0f, timbre = 0.0f;
            float attackEnvelope = 0.0f, strikeEnvelope = 0.0f, releaseNoise = 0.0f;
            std::array<double, modeCount> phase {};
            std::array<float, modeCount> envelope {};
            // Each mode's decay time as last worked out, and the per-step
            // factor that goes with it, so exp() runs only when it changes.
            std::array<float, modeCount> decaySeconds {}, decayFactor {};
            bool keyDown = false, sustained = false, releasing = false;
            std::uint64_t age = 0;
            std::uint32_t noise = 1;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParameters();
        void handleMidi (const juce::MidiMessage&);
        void processRange (juce::AudioBuffer<float>&, int, int);
        Voice& allocateVoice();
        float renderVoice (Voice&, const std::array<float, parameterCount>&) noexcept;
        static float noiseSample (std::uint32_t&) noexcept;
        static float protect (float) noexcept;

        std::array<std::atomic<float>*, parameterCount> parameterPointers {};
        std::array<float, parameterCount> values {};
        std::array<juce::SmoothedValue<float>, parameterCount> smoothers;
        std::array<bool, parameterCount> smoothed {};
        std::array<Voice, 16> voices {};
        std::array<float, 16> pitchBend {}, channelPressure {}, channelTimbre {};
        std::uint64_t ageCounter = 0;
        bool sustainDown = false, smoothersReady = false;
        float expression = 1.0f, modWheel = 0.0f;
        double sampleRate = 48000.0, motionPhase = 0.0;

        std::array<std::vector<float>, 2> roomDelay;
        int roomWrite = 0, scopeDivider = 0;
        std::array<float, 2> toneState {}, bodyLow {}, bodyBand {}, dcInput {}, dcOutput {}, roomState {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CabinetOfThingsProcessor)
    };
}
