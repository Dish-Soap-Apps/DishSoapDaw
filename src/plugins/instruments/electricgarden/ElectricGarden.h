#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace dishsoap
{
    class ElectricGardenProcessor final : public PluginBase
    {
    public:
        ElectricGardenProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        static constexpr int scopeSize = 320;
        std::array<std::atomic<float>, scopeSize> uiScope {};
        std::array<std::atomic<float>, 24> uiKeyEnergy {};
        std::atomic<int> uiScopeWrite { 0 }, uiActiveVoices { 0 }, uiModel { 0 };
        std::atomic<float> uiPickupEnergy { 0.0f }, uiTremolo { 0.0f }, uiOutputLevel { 0.0f };

        // For the editor's displays (audio thread writes, relaxed).
        // The pickup signal as it leaves the pickups, before chorus, tremolo,
        // amplifier and room: written on the same clock as uiScope (which is
        // the final output), so the two can be drawn one above the other.
        // Both are the middle of left and right.
        std::array<std::atomic<float>, scopeSize> uiPickupScope {};
        // One entry per voice, so the keyboard and tines can show the notes
        // that are really ringing.
        static constexpr int numVoices = 16;
        std::array<std::atomic<int>, numVoices> uiVoiceNote {};       // MIDI note + 1; 0 while the voice is silent
        std::array<std::atomic<float>, numVoices> uiVoiceEnergy {};   // how strongly it rings, 0..1

        enum ParameterIndex
        {
            model, hardness, pickupPosition, pickupDistance, bark, bell, damper,
            decay, release, keyNoise, releaseNoise, sympathy, velocityCurve,
            tone, drive, amp, tremoloRate, tremoloDepth, stereoPhase, chorus,
            room, width, output, parameterCount
        };

    private:
        struct Voice
        {
            int note = -1, channel = 1, model = 0;
            float velocity = 0.0f, pressure = 0.0f, timbre = 0.0f;
            std::array<double, 6> phase {};
            std::array<float, 6> envelope {};
            float strikeEnvelope = 0.0f, releaseEnvelope = 0.0f;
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
        static float protect (float) noexcept;
        static float noiseSample (std::uint32_t&) noexcept;

        std::array<std::atomic<float>*, parameterCount> parameterPointers {};
        std::array<float, parameterCount> values {};
        std::array<juce::SmoothedValue<float>, parameterCount> smoothers;
        std::array<bool, parameterCount> smoothed {};
        std::array<Voice, numVoices> voices {};
        std::array<float, 16> pitchBend {}, channelPressure {}, channelTimbre {};
        std::uint64_t ageCounter = 0;
        bool sustainDown = false, smoothersReady = false;
        float expression = 1.0f, modWheel = 0.0f;
        double sampleRate = 48000.0, tremoloPhase = 0.0, chorusPhase = 0.0;

        std::array<std::vector<float>, 2> chorusDelay, roomDelay;
        int chorusWrite = 0, roomWrite = 0, scopeDivider = 0;
        std::array<float, 2> toneState {}, cabinetLow {}, cabinetHigh {};
        std::array<float, 2> dcInput {}, dcOutput {}, roomState {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ElectricGardenProcessor)
    };
}
