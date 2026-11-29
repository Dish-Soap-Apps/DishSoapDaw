#pragma once

#include "core/PluginBase.h"
#include "dsp/DelayLine.h"
#include "dsp/Biquad.h"
#include "dsp/Lfo.h"
#include <atomic>

namespace dishsoap
{
    // Multi-voice analog-style chorus / flanger / vibrato. Each channel runs one
    // modulated delay line read at up to 4 phase-spread taps (voices) for a lush,
    // Juno/Dimension-style ensemble. A wet-path lowpass (Tone) gives BBD warmth
    // and tames the feedback; Width spreads the L/R LFO phase for stereo image;
    // Mode shifts the delay range (chorus vs flanger) and Vibrato goes fully wet.
    //
    // Publishes the LFO phase so the editor can animate the voice modulation.
    class ChorusProcessor : public PluginBase
    {
    public:
        ChorusProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        std::atomic<float> uiLfoPhase { 0.0f };   // 0..1, for the motion display

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        double lfoPhase = 0.0;
        dsp::DelayLine delays[2];
        dsp::Biquad    toneLp[2];
        float lastTone = -1.0f;
        juce::SmoothedValue<float> mixSmooth, fbSmooth, depthSmooth;

        std::atomic<float>* rateParam   = nullptr;
        std::atomic<float>* depthParam  = nullptr;
        std::atomic<float>* voicesParam = nullptr;
        std::atomic<float>* widthParam  = nullptr;
        std::atomic<float>* toneParam   = nullptr;
        std::atomic<float>* fbParam     = nullptr;
        std::atomic<float>* mixParam    = nullptr;
        std::atomic<float>* modeParam   = nullptr;   // 0 chorus, 1 flanger, 2 vibrato

        static constexpr float maxSpanMs = 22.0f;    // covers the widest base+swing
    };
}
