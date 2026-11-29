#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/DelayLine.h"
#include "dsp/SignalPresence.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace dishsoap
{
    class FlangerProcessor final : public PluginBase
    {
    public:
        FlangerProcessor();
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        std::atomic<float> uiPhase { 0.0f }, uiDelayLeftMs { 0.0f }, uiDelayRightMs { 0.0f };
        std::atomic<float> uiInputLevel { 0.0f }, uiOutputLevel { 0.0f };
        std::atomic<bool> uiCrossing { false };
        std::atomic<int> uiModel { 0 };

        // For the editor's sweep display: how far each channel's swept path
        // sits after the direct path, in ms (negative: ahead of it), sampled
        // a few seconds back. scopeWrite is the next slot, so also the oldest.
        static constexpr int scopeN = 360;
        static constexpr double scopeSeconds = 4.0;
        std::array<std::atomic<float>, scopeN> scopeLeftMs {}, scopeRightMs {};
        std::atomic<int> scopeWrite { 0 };
        std::atomic<int> scopeFilled { 0 };    // how many of the newest slots hold a real reading

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static float protect (float) noexcept;
        static float lfo (int shape, double phase) noexcept;
        float randomBipolar() noexcept;
        void resetSmoother (juce::SmoothedValue<float>&, float, double);

        double sr = 48000.0, phase = 0.0, tapePhase = 0.0;
        int referenceDelay = 192;
        std::array<dsp::DelayLine, 2> wetDelay, dryDelay;
        std::array<dsp::Biquad, 2> feedbackTone;
        std::array<float, 2> heldBbd {}, dcInput {}, dcOutput {};
        dsp::SignalPresence bbdNoisePresence;
        float tapeWander = 0.0f;
        int bbdCounter = 0;
        std::uint32_t randomState = 0x464c4e47u;
        float lastTone = -1.0f;
        int lastToneModel = -1;
        int scopeHop = 512, scopeCounter = 0;   // display only

        juce::SmoothedValue<float> rateSmooth, depthSmooth, manualSmooth, feedbackSmooth;
        juce::SmoothedValue<float> driveSmooth, stereoSmooth, mixSmooth, outputSmooth;

        std::atomic<float>* modelParam = nullptr;
        std::atomic<float>* shapeParam = nullptr;
        std::atomic<float>* polarityParam = nullptr;
        std::atomic<float>* rateParam = nullptr;
        std::atomic<float>* depthParam = nullptr;
        std::atomic<float>* manualParam = nullptr;
        std::atomic<float>* feedbackParam = nullptr;
        std::atomic<float>* toneParam = nullptr;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* stereoParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
