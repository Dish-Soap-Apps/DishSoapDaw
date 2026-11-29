#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace dishsoap
{
    class GhostChoirProcessor final : public PluginBase
    {
    public:
        GhostChoirProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        static constexpr int scopeSize = 320;
        std::array<std::atomic<float>, scopeSize> uiScope {};
        // The level each formant adds to a voice's output (a peak that falls
        // back between blocks; 0 in silence), where each formant sits in Hz
        // and how sharp it is (Q). The last two are those of the voice
        // rendered last or, with no voice sounding, where the settings put
        // them with the vowel motion at its centre.
        std::array<std::atomic<float>, 5> uiFormants {}, uiFormantHz {}, uiFormantQ {};
        std::atomic<int> uiScopeWrite { 0 }, uiActiveVoices { 0 }, uiSource { 0 }, uiSection { 0 };
        std::atomic<float> uiVowel { 0.0f }, uiVoiceEnergy { 0.0f }, uiOutput { 0.0f };

        enum ParameterIndex
        {
            source, section, vowelStart, vowelEnd, travel, motionRate, motionDepth,
            breath, throat, formantShift, brightness, attack, release, vibratoRate,
            vibratoDepth, drift, consonant, shimmer, room, width, output, pitchRange,
            parameterCount
        };

    private:
        struct Voice
        {
            int note = -1, channel = 1;
            float velocity = 0.0f, pressure = 0.0f, timbre = 0.0f, envelope = 0.0f;
            float frequency = 0.0f, breathState = 0.0f;
            std::array<double, 8> phase {};
            std::array<float, 5> formantIc1 {}, formantIc2 {}, formantEnergy {};
            double vibratoPhase = 0.0, vowelPhase = 0.0;
            bool keyDown = false, sustained = false, releasing = false;
            std::uint64_t age = 0;
            std::uint32_t noise = 1;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParameters();
        void handleMidi (const juce::MidiMessage&);
        void processRange (juce::AudioBuffer<float>&, int, int);
        Voice& allocateVoice();
        float renderVoice (Voice&, const std::array<float, parameterCount>&,
                           std::array<float, 5>&) noexcept;
        static float polyBlep (float, float) noexcept;
        static float noiseSample (std::uint32_t&) noexcept;
        static float protect (float) noexcept;
        void publishRestingFormants() noexcept;

        std::array<std::atomic<float>*, parameterCount> parameterPointers {};
        std::array<float, parameterCount> values {};
        std::array<juce::SmoothedValue<float>, parameterCount> smoothers;
        std::array<bool, parameterCount> smoothed {};
        std::array<Voice, 16> voices {};
        std::array<float, 16> pitchBend {}, channelPressure {}, channelTimbre {};
        std::uint64_t ageCounter = 0;
        bool sustainDown = false, smoothersReady = false;
        float expression = 1.0f, modWheel = 0.0f;
        double sampleRate = 48000.0;

        std::array<std::vector<float>, 2> roomDelay;
        int roomWrite = 0, scopeDivider = 0;
        std::array<float, 2> roomDamp {}, dcInput {}, dcOutput {};
        // For the display only, audio thread: the formants of the voice rendered last.
        std::array<float, 5> shownFormantHz {}, shownFormantQ {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GhostChoirProcessor)
    };
}
