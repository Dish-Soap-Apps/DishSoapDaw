#pragma once

#include "core/PluginBase.h"
#include "dsp/FeedbackTail.h"
#include "dsp/DelayLine.h"
#include <array>

namespace dishsoap
{
    class DelayProcessor : public PluginBase
    {
    public:
        DelayProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        double getTailLengthSeconds() const override
        {
            return feedbackTail.seconds (2, fbParam->load());
        }
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

    private:
        dsp::FeedbackTail feedbackTail;
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        std::array<dsp::DelayLine, 2> lines;
        std::array<float, 2> toneState { 0.0f, 0.0f };

        juce::SmoothedValue<float> delaySamples, feedback, mix;
        double sr = 44100.0;

        std::atomic<float>* timeParam = nullptr;
        std::atomic<float>* fbParam   = nullptr;
        std::atomic<float>* mixParam  = nullptr;
        std::atomic<float>* toneParam = nullptr;
        std::atomic<float>* tapsParam  = nullptr;
        std::atomic<float>* tapMixParam = nullptr;
        std::atomic<float>* spreadParam = nullptr;
    };
}
