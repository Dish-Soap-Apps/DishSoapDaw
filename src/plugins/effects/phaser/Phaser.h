#pragma once

#include "core/PluginBase.h"
#include "dsp/Lfo.h"
#include <atomic>

namespace dishsoap
{
    // Phaser: a chain of first-order all-pass stages whose break frequency is
    // swept by an LFO, mixed with the dry signal to create moving notches.
    // Selectable stage count (notch count), a Center frequency the sweep orbits,
    // depth in octaves, Feedback for resonance, and a stereo Spread that offsets
    // the L/R LFO so the notches move oppositely. Reuses the shared LFO.
    //
    // Publishes the current all-pass coefficient so the editor can draw the live
    // (sweeping) magnitude response.
    class PhaserProcessor : public PluginBase
    {
    public:
        PhaserProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        static constexpr int maxStages = 12;
        static int stagesFor (int choiceIndex)            // 0..4 -> 2/4/6/8/12
        { static const int c[5] = { 2, 4, 6, 8, 12 }; return c[juce::jlimit (0, 4, choiceIndex)]; }

        std::atomic<float> uiCoef { 0.0f };               // current all-pass coef (ch0) for the response curve
        std::atomic<float> uiSr   { 44100.0f };           // sample rate, for the editor's frequency axis

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        // First-order allpass: H(z) = (a + z^-1) / (1 + a z^-1).
        struct Allpass { float x1 = 0.0f, y1 = 0.0f;
            float process (float x, float a) noexcept
            { const float y = a * x + x1 - a * y1; x1 = x; y1 = y; return y; } };

        double sr = 44100.0;
        double lfoPhase = 0.0;
        Allpass stages[2][maxStages];
        float   lastOut[2] { 0.0f, 0.0f };
        juce::SmoothedValue<float> mixSmooth, fbSmooth, depthSmooth;

        std::atomic<float>* rateParam   = nullptr;
        std::atomic<float>* depthParam  = nullptr;
        std::atomic<float>* stagesParam = nullptr;
        std::atomic<float>* centerParam = nullptr;
        std::atomic<float>* fbParam     = nullptr;
        std::atomic<float>* spreadParam = nullptr;
        std::atomic<float>* mixParam    = nullptr;
    };
}
