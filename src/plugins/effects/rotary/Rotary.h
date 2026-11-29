#pragma once

#include "core/PluginBase.h"
#include "dsp/DelayLine.h"

#include <array>
#include <atomic>

namespace dishsoap
{
    class RotaryProcessor final : public PluginBase
    {
    public:
        RotaryProcessor();
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        std::atomic<float> uiHornPhase { 0 }, uiDrumPhase { 0 };
        std::atomic<float> uiHornSpeed { 0 }, uiDrumSpeed { 0 };
        std::atomic<float> uiInputLevel { 0 }, uiOutputLevel { 0 };
        std::atomic<int> uiMode { 1 };

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static float protect (float) noexcept;
        void resetSmoother (juce::SmoothedValue<float>&, float, double);

        double sr = 48000.0, hornPhase = 0.0, drumPhase = 0.0;
        float hornSpeed = 0.0f, drumSpeed = 0.0f;
        float crossoverState = 0.0f, cabinetState = 0.0f;
        std::array<float, 2> roomState {}, dcInput {}, dcOutput {};
        dsp::DelayLine hornDelay, drumDelay;
        std::array<dsp::DelayLine, 2> dryDelay;
        int referenceDelay = 144;

        juce::SmoothedValue<float> speedSmooth, inertiaSmooth, crossoverSmooth;
        juce::SmoothedValue<float> hornLevelSmooth, drumLevelSmooth, driveSmooth;
        juce::SmoothedValue<float> dopplerSmooth, distanceSmooth, angleSmooth;
        juce::SmoothedValue<float> stereoSmooth, roomSmooth, mixSmooth, outputSmooth;

        std::atomic<float>* modeParam = nullptr;
        std::atomic<float>* speedParam = nullptr;
        std::atomic<float>* inertiaParam = nullptr;
        std::atomic<float>* crossoverParam = nullptr;
        std::atomic<float>* hornLevelParam = nullptr;
        std::atomic<float>* drumLevelParam = nullptr;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* dopplerParam = nullptr;
        std::atomic<float>* distanceParam = nullptr;
        std::atomic<float>* angleParam = nullptr;
        std::atomic<float>* stereoParam = nullptr;
        std::atomic<float>* roomParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
