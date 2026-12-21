#pragma once

#include "core/PluginBase.h"
#include "dsp/LookaheadLimiter.h"
#include <array>

namespace dishsoap
{
    class LimiterProcessor : public PluginBase
    {
    public:
        LimiterProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // Live scope for the editor (relaxed atomics; benign races for a meter).
        // A few seconds of history, one slice per hop.
        static constexpr int scopeN = 480;
        static constexpr double scopeSeconds = 3.0;
        std::array<std::atomic<float>, scopeN> scopeIn {};   // post-gain input peak
        std::array<std::atomic<float>, scopeN> scopeOut {};  // limited output peak
        std::array<std::atomic<float>, scopeN> scopeGr {};   // most gain reduction in the slice (dB, 0 or below)
        std::atomic<int>   scopeWrite { 0 };
        // The output is the input delayed by the lookahead: how many slices
        // the input history runs ahead of the output history.
        std::atomic<int>   scopeInLead { 0 };
        std::atomic<float> uiGrDb { 0.0f };                  // current reduction (dB, ≤ 0)

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        dsp::Limiter limiter;
        juce::SmoothedValue<float> inGain;
        int   hopSize = 64, hopCounter = 0;
        float hopIn = 0.0f, hopOut = 0.0f, hopGain = 1.0f;

        std::atomic<float>* gainParam     = nullptr;
        std::atomic<float>* ceilingParam  = nullptr;
        std::atomic<float>* releaseParam  = nullptr;
        std::atomic<float>* clipParam     = nullptr;
        std::atomic<float>* autoRelParam  = nullptr;
        std::atomic<float>* truePeakParam = nullptr;
    };
}
