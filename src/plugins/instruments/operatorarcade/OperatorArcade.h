#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace dishsoap
{
    class OperatorArcadeProcessor final : public PluginBase,
                                          private juce::AudioProcessorValueTreeState::Listener,
                                          private juce::Timer
    {
    public:
        OperatorArcadeProcessor();
        ~OperatorArcadeProcessor() override;
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        void setStateInformation (const void*, int) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }
        // Message thread only: it sets other parameters. The editor's button
        // and the Mutate Trigger parameter both end up here.
        void mutatePatch();

        static constexpr int operatorCount = 6;
        static constexpr int scopeSize = 320;
        std::array<std::atomic<float>, operatorCount> uiOperatorEnergy {};
        std::array<std::atomic<int>, operatorCount> uiRoutes {};
        std::array<std::atomic<float>, scopeSize> uiScope {};
        std::atomic<int> uiScopeWrite { 0 }, uiActiveVoices { 0 };
        std::atomic<float> uiOutputLevel { 0.0f }, uiMotion { 0.0f };

    private:
        struct OperatorFrame
        {
            float ratio = 1.0f, level = 0.0f, amount = 0.0f;
            float attack = .002f, decay = .5f, sustain = 0.0f, release = .2f, velocity = .5f;
            int route = 0;
        };

        struct Frame
        {
            std::array<OperatorFrame, operatorCount> operators;
            float brightness = .5f, motionRate = .25f, motionDepth = 0.0f;
            float cutoff = 18000.0f, resonance = .1f, drive = .1f;
            float chorus = .08f, delay = .08f, reverb = .08f, width = .75f;
            float phaseSpread = .1f, output = -12.0f;
            int pitchRange = 0;
        };

        struct Voice
        {
            int note = -1, channel = 1;
            float velocity = 0.0f, pressure = 0.0f, timbre = 0.0f;
            std::array<double, operatorCount> phase {};
            std::array<float, operatorCount> envelope {}, previous {}, releaseStart {};
            std::array<int, operatorCount> stage {};
            bool keyDown = false, sustained = false;
            std::uint64_t age = 0;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void cacheParameters();
        void pullParameters();
        void handleMidi (const juce::MidiMessage&);
        void processRange (juce::AudioBuffer<float>&, int, int);
        Voice& allocateVoice();
        float renderVoice (Voice&, const Frame&) noexcept;
        static float protect (float) noexcept;
        void parameterChanged (const juce::String&, float) override;
        void timerCallback() override;

        struct OperatorParameters
        {
            std::atomic<float>* ratio = nullptr;
            std::atomic<float>* level = nullptr;
            std::atomic<float>* route = nullptr;
            std::atomic<float>* amount = nullptr;
            std::atomic<float>* attack = nullptr;
            std::atomic<float>* decay = nullptr;
            std::atomic<float>* sustain = nullptr;
            std::atomic<float>* release = nullptr;
            std::atomic<float>* velocity = nullptr;
            std::atomic<float>* locked = nullptr;
            std::array<juce::SmoothedValue<float>, 8> smoothers;
        };

        enum GlobalIndex
        {
            brightness, motionRate, motionDepth, cutoff, resonance, drive,
            chorus, delay, reverb, width, phaseSpread, output, globalCount
        };

        std::array<OperatorParameters, operatorCount> operatorParameters;
        std::array<std::atomic<float>*, globalCount> globalParameters {};
        std::array<juce::SmoothedValue<float>, globalCount> globalSmoothers;
        std::atomic<float>* pitchRangeParameter = nullptr;
        std::atomic<float>* mutationParameter = nullptr;
        std::atomic<float>* seedParameter = nullptr;
        bool smoothersReady = false;

        // Mutate Trigger can change on any thread (automation arrives on the
        // audio thread), so its rising edge only counts a request here and the
        // timer runs mutatePatch() on the message thread.
        std::atomic<bool> mutateTriggerOn { false }, restoringState { false };
        std::atomic<std::uint32_t> mutateRequests { 0 };
        std::uint32_t handledMutateRequests = 0;

        std::array<Voice, 16> voices {};
        std::array<float, 16> pitchBend {}, channelPressure {}, channelTimbre {};
        std::uint64_t ageCounter = 0;
        bool sustainDown = false;
        float expression = 1.0f, modWheel = 0.0f;
        double sampleRate = 48000.0, motionPhase = 0.0, chorusPhase = 0.0;

        std::array<std::vector<float>, 2> chorusDelay, echoDelay, reverbDelay;
        int chorusWrite = 0, echoWrite = 0, reverbWrite = 0, scopeDivider = 0;
        std::array<float, 2> filterIc1 {}, filterIc2 {}, dcInput {}, dcOutput {};

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OperatorArcadeProcessor)
    };
}
