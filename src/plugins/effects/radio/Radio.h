#pragma once

#include "core/PluginBase.h"
#include "dsp/RadioSimulator.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    class RadioProcessor : public PluginBase
    {
    public:
        RadioProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        static constexpr int scopeN = 512;
        std::array<std::atomic<float>, scopeN> scopeIn {}, scopeOut {};
        std::atomic<int> scopeWrite { 0 };
        std::atomic<float> uiSignal { 0.0f }, uiCarrier { 0.0f };
        std::atomic<bool> uiSquelched { false };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        dsp::RadioSimulator radio;
        juce::SmoothedValue<float> mixSmooth, outputSmooth;
        std::atomic<float>* modelParam = nullptr;
        std::atomic<float>* lowParam = nullptr;
        std::atomic<float>* highParam = nullptr;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* compParam = nullptr;
        std::atomic<float>* noiseParam = nullptr;
        std::atomic<float>* staticParam = nullptr;
        std::atomic<float>* humParam = nullptr;
        std::atomic<float>* flutterParam = nullptr;
        std::atomic<float>* tuningParam = nullptr;
        std::atomic<float>* distanceParam = nullptr;
        std::atomic<float>* squelchParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
