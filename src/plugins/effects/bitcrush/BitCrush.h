#pragma once

#include "core/PluginBase.h"
#include "dsp/BitCrusher.h"
#include "dsp/Biquad.h"
#include "dsp/SignalPresence.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // Lo-fi: bit-depth quantisation + sample-rate reduction, plus the tools to
    // make it musical — a resonant lowpass (tame or squelch the harsh aliasing),
    // and Noise for vinyl/tape hiss. Rate is shown in Hz (intuitive) rather than
    // an opaque downsample factor.
    //
    // Publishes the input and the finished output as sample windows, so the
    // editor can draw the sound going in against the sound coming out.
    class BitCrushProcessor : public PluginBase
    {
    public:
        BitCrushProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // --- scope (audio thread -> UI; relaxed atomics, benign races) ---
        static constexpr int scopeN = 384;
        std::array<std::atomic<float>, scopeN> scopeIn {};    // the input (channel 0)
        std::array<std::atomic<float>, scopeN> scopeOut {};   // the output, after every control (channel 0)
        std::atomic<int> scopeWrite { 0 };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        std::array<dsp::BitCrusher, 2> crushers;
        dsp::Biquad lp[2];
        juce::Random rng;
        dsp::SignalPresence noisePresence;   // the Noise hiss follows the input
        float lastCut = -1.0f, lastReso = -1.0f;

        juce::SmoothedValue<float> mix, level, noiseAmt;
        std::atomic<float>* bitsParam   = nullptr;
        std::atomic<float>* rateParam   = nullptr;
        std::atomic<float>* filterParam = nullptr;
        std::atomic<float>* resoParam   = nullptr;
        std::atomic<float>* noiseParam  = nullptr;
        std::atomic<float>* mixParam    = nullptr;
        std::atomic<float>* levelParam  = nullptr;
    };
}
