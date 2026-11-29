#pragma once

#include "core/PluginBase.h"
#include "dsp/FdnReverb.h"
#include <atomic>

namespace dishsoap
{
    // Algorithmic reverb (Freeverb tank) with pro controls: Pre-delay, room Size
    // (independent of Decay), Damping, a wet Low-Cut, tail Modulation, Width,
    // Freeze (infinite sustain) and Mix.
    class ReverbProcessor : public PluginBase
    {
    public:
        ReverbProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        double getTailLengthSeconds() const override
        { return freezeParam->load() > .5f ? std::numeric_limits<double>::infinity() : (double) tailSeconds; }
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        std::atomic<float> uiLevel { 0.0f };   // smoothed envelope of the whole output (dry and reverb together)
        // The two parts the output is made of, as peak levels that fall back
        // quickly, for the editor's meter: what is left of the dry sound, and
        // what the reverb adds. Relaxed atomics, like every ui* value.
        std::atomic<float> uiDryLevel { 0.0f };
        std::atomic<float> uiWetLevel { 0.0f };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        dsp::FdnReverb reverb;   // 8x8 Householder FDN (AmpSim keeps Freeverb)
        float levelEnv = 0.0f;
        float dryEnv = 0.0f, wetEnv = 0.0f;

        std::atomic<float>* predelayParam = nullptr;
        std::atomic<float>* sizeParam     = nullptr;
        std::atomic<float>* decayParam    = nullptr;
        std::atomic<float>* dampParam     = nullptr;
        std::atomic<float>* lowcutParam   = nullptr;
        std::atomic<float>* modParam      = nullptr;
        std::atomic<float>* widthParam    = nullptr;
        std::atomic<float>* freezeParam   = nullptr;
        std::atomic<float>* mixParam      = nullptr;
    };
}
