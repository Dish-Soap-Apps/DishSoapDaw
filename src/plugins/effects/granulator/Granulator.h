#pragma once

#include "core/PluginBase.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace dishsoap
{
    class GranulatorProcessor final : public PluginBase
    {
    public:
        GranulatorProcessor();

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        double getTailLengthSeconds() const override
        { return freezeParam->load() > .5f ? std::numeric_limits<double>::infinity() : (double) tailSeconds; }
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        void requestMemoryClear() noexcept { clearRequested.store (true, std::memory_order_release); }

        static constexpr int maximumGrains = 32;
        std::array<std::atomic<float>, maximumGrains> uiGrainPhase {};
        std::array<std::atomic<float>, maximumGrains> uiGrainPan {};
        std::atomic<int> uiActiveGrains { 0 };
        std::atomic<float> uiMemoryFill { 0.0f };
        std::atomic<bool> uiFrozen { false };

        // For the editor's picture of the memory. The eight-second memory is a
        // ring; uiMemoryPeak is its peak level in memoryColumns equal slices
        // (slice 0 starts at the ring's first sample), uiMemoryWrite is where
        // the record head is, as a fraction of the ring. For each grain:
        // how far behind the record head it is reading (fraction of the ring)
        // and its read speed (negative when it plays backwards).
        static constexpr int memoryColumns = 240;
        std::array<std::atomic<float>, memoryColumns> uiMemoryPeak {};
        std::atomic<float> uiMemoryWrite { 0.0f };
        std::array<std::atomic<float>, maximumGrains> uiGrainAgo {};
        std::array<std::atomic<float>, maximumGrains> uiGrainRate {};

    private:
        struct Grain
        {
            bool active = false;
            double position = 0.0;
            double increment = 1.0;
            int age = 0;
            int length = 1;
            float gainLeft = 0.70710678f;
            float gainRight = 0.70710678f;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void clearMemoryOnAudioThread() noexcept;
        void launchGrain (int grainLength, float position, float spray, float pitch,
                          float pitchJitter, float reverseChance, float stereoSpread) noexcept;
        float readMemory (int channel, double position) const noexcept;
        float windowValue (int shape, float phase) const noexcept;
        float randomUnit() noexcept;
        float randomBipolar() noexcept { return randomUnit() * 2.0f - 1.0f; }

        double sr = 48000.0;
        std::array<std::vector<float>, 2> memory;
        std::array<Grain, maximumGrains> grains {};
        int writeIndex = 0;
        int validSamples = 0;
        double samplesToNextGrain = 0.0;
        std::array<float, 2> feedbackState {};
        std::array<float, 2> smoothState {};
        std::array<float, 2> dcInput {};
        std::array<float, 2> dcOutput {};
        std::uint32_t randomState = 0x4752414eu;
        std::atomic<bool> clearRequested { false };
        int displayColumn = 0;          // display only: the slice being recorded
        float displayPeak = 0.0f;       // and its peak so far
        juce::SmoothedValue<float> mixSmooth, outputSmooth;

        std::atomic<float>* freezeParam = nullptr;
        std::atomic<float>* grainSizeParam = nullptr;
        std::atomic<float>* densityParam = nullptr;
        std::atomic<float>* positionParam = nullptr;
        std::atomic<float>* sprayParam = nullptr;
        std::atomic<float>* pitchParam = nullptr;
        std::atomic<float>* pitchJitterParam = nullptr;
        std::atomic<float>* reverseParam = nullptr;
        std::atomic<float>* spreadParam = nullptr;
        std::atomic<float>* feedbackParam = nullptr;
        std::atomic<float>* smoothParam = nullptr;
        std::atomic<float>* windowParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
