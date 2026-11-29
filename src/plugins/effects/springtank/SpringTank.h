#pragma once

#include "core/PluginBase.h"
#include "dsp/DelayLine.h"

#include <array>
#include <atomic>

namespace dishsoap
{
    class SpringTankProcessor final : public PluginBase
    {
    public:
        SpringTankProcessor();
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }
        void triggerPhysicalKick() noexcept { kickRequests.fetch_add (1, std::memory_order_relaxed); }

        std::atomic<float> uiSpringEnergy { 0 }, uiDripEnergy { 0 }, uiKickFlash { 0 };
        std::atomic<float> uiMotionPhase { 0 }, uiInputLevel { 0 }, uiOutputLevel { 0 };
        std::atomic<int> uiTankModel { 1 };
        // For the tank picture: how hard each of the four springs is ringing
        // (peak, either channel), so each coil moves with its own spring.
        std::array<std::atomic<float>, 4> uiLineEnergy {};

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static float protect (float) noexcept;
        void resetSmoother (juce::SmoothedValue<float>&, float, double);
        float nextNoise() noexcept;

        double sr = 48000.0;
        std::array<std::array<dsp::DelayLine, 4>, 2> springLines;
        std::array<dsp::DelayLine, 2> predelayLines;
        std::array<std::array<float, 4>, 2> dampingState {};
        std::array<std::array<std::array<float, 4>, 4>, 2> dispersionState {};
        std::array<float, 2> toneState {}, dcInput {}, dcOutput {};
        float inputEnvelope = 0.0f, dripAmplitude = 0.0f, kickAmplitude = 0.0f;
        double dripPhase = 0.0, kickPhase = 0.0, motionPhase = 0.0;
        std::uint32_t randomState = 0x53505247u;
        bool lastKickParameter = false;
        std::atomic<std::uint32_t> kickRequests { 0 };
        std::uint32_t handledKickRequests = 0;

        juce::SmoothedValue<float> sizeSmooth, decaySmooth, tensionSmooth, dampingSmooth;
        juce::SmoothedValue<float> dispersionSmooth, couplingSmooth, driveSmooth, dripSmooth;
        juce::SmoothedValue<float> dripToneSmooth, predelaySmooth, widthSmooth, toneSmooth;
        juce::SmoothedValue<float> mixSmooth, outputSmooth;

        std::atomic<float>* modelParam = nullptr;
        std::atomic<float>* sizeParam = nullptr;
        std::atomic<float>* decayParam = nullptr;
        std::atomic<float>* tensionParam = nullptr;
        std::atomic<float>* dampingParam = nullptr;
        std::atomic<float>* dispersionParam = nullptr;
        std::atomic<float>* couplingParam = nullptr;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* dripParam = nullptr;
        std::atomic<float>* dripToneParam = nullptr;
        std::atomic<float>* kickParam = nullptr;
        std::atomic<float>* predelayParam = nullptr;
        std::atomic<float>* widthParam = nullptr;
        std::atomic<float>* toneParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
