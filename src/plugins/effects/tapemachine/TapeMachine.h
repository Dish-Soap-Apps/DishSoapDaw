#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/AntialiasedNonlinearity.h"
#include "dsp/SignalPresence.h"
#include "dsp/DelayLine.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace dishsoap
{
    class TapeMachineProcessor final : public PluginBase
    {
    public:
        TapeMachineProcessor();

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        std::atomic<float> uiInputLevel { 0.0f };
        std::atomic<float> uiOutputLevel { 0.0f };
        std::atomic<float> uiWowPosition { 0.0f };
        std::atomic<float> uiDropoutDepth { 0.0f };
        std::atomic<float> uiSplicePulse { 0.0f };
        std::atomic<float> uiReelPhase { 0.0f };

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        float randomUnit() noexcept;
        float protect (float sample) const noexcept;
        void resetSmoother (juce::SmoothedValue<float>&, float value, double seconds);

        double sr = 48000.0;
        int transportLatency = 288;
        int lastSpeed = -1;
        std::array<dsp::DelayLine, 2> wetDelay;
        std::array<dsp::DelayLine, 2> dryDelay;
        std::array<dsp::Biquad, 2> headBumpFilter;
        std::array<dsp::AntialiasedTanh, 2> tapeSaturation;
        std::array<float, 2> magneticMemory {};
        std::array<float, 2> compressionEnvelope {};
        std::array<float, 2> bandwidthState {};
        std::array<float, 2> hissState {};
        dsp::SignalPresence noisePresence;   // hiss and splice clicks follow the input
        std::array<float, 2> dcInput {};
        std::array<float, 2> dcOutput {};
        std::uint32_t randomState = 0x54415045u;
        double wowPhase = 0.0;
        double flutterPhase = 0.0;
        double reelPhase = 0.0;
        float flutterWander = 0.0f;
        int samplesUntilDropout = 1;
        int dropoutAge = 0;
        int dropoutLength = 1;
        float dropoutEventDepth = 0.0f;
        int samplesUntilSplice = 1;
        int spliceAge = 0;
        int spliceLength = 1;
        float splicePolarity = 1.0f;

        juce::SmoothedValue<float> inputSmooth, driveSmooth, biasSmooth, compressionSmooth;
        juce::SmoothedValue<float> bumpSmooth, wearSmooth, wowSmooth, flutterSmooth;
        juce::SmoothedValue<float> hissSmooth, dropoutSmooth, spliceSmooth, stereoSmooth;
        juce::SmoothedValue<float> mixSmooth, outputSmooth;

        std::atomic<float>* typeParam = nullptr;
        std::atomic<float>* speedParam = nullptr;
        std::atomic<float>* inputParam = nullptr;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* biasParam = nullptr;
        std::atomic<float>* compressionParam = nullptr;
        std::atomic<float>* bumpParam = nullptr;
        std::atomic<float>* wearParam = nullptr;
        std::atomic<float>* wowParam = nullptr;
        std::atomic<float>* flutterParam = nullptr;
        std::atomic<float>* hissParam = nullptr;
        std::atomic<float>* dropoutParam = nullptr;
        std::atomic<float>* spliceParam = nullptr;
        std::atomic<float>* stereoParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
