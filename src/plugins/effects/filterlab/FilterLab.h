#pragma once

#include "core/PluginBase.h"
#include "dsp/DelayLine.h"
#include "dsp/EnvelopeFollower.h"

#include <array>
#include <atomic>

namespace dishsoap
{
    class FilterLabProcessor final : public PluginBase
    {
    public:
        static constexpr int stepCount = 8;

        FilterLabProcessor();

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        std::atomic<float> uiCutoff { 1000.0f };
        std::atomic<float> uiMorph { 0.0f };
        std::atomic<float> uiEnvelope { 0.0f };
        std::atomic<float> uiLfo { 0.0f };
        std::atomic<float> uiStep { 0.0f };
        std::atomic<float> uiCombEnergy { 0.0f };
        std::atomic<int> uiStepIndex { 0 };
        std::atomic<bool> uiExternalSidechain { false };
        // For the editor: how many octaves each source is moving the cutoff
        // right now (0 when its depth is 0), and where the comb is tuned.
        std::atomic<float> uiEnvOctaves { 0.0f };
        std::atomic<float> uiLfoOctaves { 0.0f };
        std::atomic<float> uiStepOctaves { 0.0f };
        std::atomic<float> uiCombFrequency { 1000.0f };

    private:
        struct MorphFilter
        {
            void setSampleRate (double rate) noexcept { sampleRate = rate; }
            void reset() noexcept { ic1 = ic2 = 0.0f; }
            float process (float input, float cutoff, float resonance, float morph) noexcept;

            double sampleRate = 48000.0;
            float ic1 = 0.0f;
            float ic2 = 0.0f;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static double beatsForStepRate (int index) noexcept;
        static float protect (float sample) noexcept;
        void resetSmoother (juce::SmoothedValue<float>&, float value, double seconds);

        double sr = 48000.0;
        double lfoPhase = 0.0;
        double stepPhase = 0.0;
        std::array<MorphFilter, 2> filters;
        std::array<dsp::DelayLine, 2> combDelay;
        std::array<float, 2> combDampingState {};
        std::array<float, 2> dcInput {};
        std::array<float, 2> dcOutput {};
        dsp::EnvelopeFollower envelopeFollower;

        juce::SmoothedValue<float> cutoffSmooth, resonanceSmooth, morphSmooth;
        juce::SmoothedValue<float> driveSmooth, envAmountSmooth, lfoDepthSmooth;
        juce::SmoothedValue<float> stepDepthSmooth, stepSmoothSmooth;
        juce::SmoothedValue<float> combSmooth, combTuneSmooth, combDampSmooth;
        juce::SmoothedValue<float> stereoSmooth, mixSmooth, outputSmooth;

        std::atomic<float>* cutoffParam = nullptr;
        std::atomic<float>* resonanceParam = nullptr;
        std::atomic<float>* morphParam = nullptr;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* envAmountParam = nullptr;
        std::atomic<float>* envAttackParam = nullptr;
        std::atomic<float>* envReleaseParam = nullptr;
        std::atomic<float>* detectorParam = nullptr;
        std::atomic<float>* lfoRateParam = nullptr;
        std::atomic<float>* lfoDepthParam = nullptr;
        std::atomic<float>* lfoShapeParam = nullptr;
        std::atomic<float>* stepRateParam = nullptr;
        std::atomic<float>* stepDepthParam = nullptr;
        std::atomic<float>* stepSmoothParam = nullptr;
        std::array<std::atomic<float>*, stepCount> stepParams {};
        std::atomic<float>* combParam = nullptr;
        std::atomic<float>* combTuneParam = nullptr;
        std::atomic<float>* combDampParam = nullptr;
        std::atomic<float>* stereoParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
