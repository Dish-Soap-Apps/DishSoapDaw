#pragma once

#include "core/PluginBase.h"
#include "dsp/Lfo.h"
#include "dsp/Biquad.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // Ring modulator + frequency shifter. Ring mode multiplies the signal by a
    // carrier (sine/tri/saw/square) for metallic sum/difference sidebands. Shift
    // mode uses a Hilbert all-pass network to single-sideband shift the whole
    // spectrum up or down — inharmonic, clangorous, very different from ring mod.
    // A carrier LFO adds movement, Spread widens it, Tone tames the sidebands.
    //
    // Publishes in/out scope + the instantaneous carrier frequency for the editor.
    class RingModProcessor : public PluginBase
    {
    public:
        RingModProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // The newest samples of the left channel: the sound going in, the
        // sound coming out, and the carrier that was applied to it. Long
        // enough for the editor to pick a steady 8 ms window out of it.
        static constexpr int scopeN = 4096;
        std::array<std::atomic<float>, scopeN> scopeIn {}, scopeOut {}, scopeCarrier {};
        std::atomic<int>   scopeWrite { 0 };
        std::atomic<float> uiFreqInst { 200.0f };
        std::atomic<float> uiCarrierPhase { 0.0f };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        // 2nd-order all-pass (z^-2 only): H(z) = (a2 - z^-2)/(1 - a2 z^-2).
        struct AP2 { float a2 = 0.0f, xm1 = 0, xm2 = 0, ym1 = 0, ym2 = 0;
            float process (float x) noexcept
            { const float y = a2 * x - xm2 + a2 * ym2; xm2 = xm1; xm1 = x; ym2 = ym1; ym1 = y; return y; } };

        // Phase-difference network: two all-pass chains ~90° apart → analytic (I,Q).
        struct Hilbert
        {
            AP2 a[4], b[4];
            float prevX = 0.0f;
            void reset() { for (auto& s : a) s = {}; for (auto& s : b) s = {}; prevX = 0.0f; }
            void process (float x, float& I, float& Q) noexcept
            {
                float ya = x;        for (auto& s : a) ya = s.process (ya);
                float yb = prevX;    for (auto& s : b) yb = s.process (yb);
                prevX = x; I = ya; Q = yb;
            }
        };

        double sr = 44100.0;
        double carrierPhase = 0.0, lfoPhase = 0.0;
        Hilbert hil[2];
        dsp::Biquad toneLp[2];
        float lastTone = -1.0f;
        juce::SmoothedValue<float> mixSmooth;

        std::atomic<float>* modeParam     = nullptr;   // 0 ring, 1 shift up, 2 shift down
        std::atomic<float>* freqParam     = nullptr;
        std::atomic<float>* shapeParam    = nullptr;   // carrier shape (ring)
        std::atomic<float>* lfoRateParam  = nullptr;
        std::atomic<float>* lfoDepthParam = nullptr;
        std::atomic<float>* spreadParam   = nullptr;
        std::atomic<float>* toneParam     = nullptr;
        std::atomic<float>* mixParam      = nullptr;
    };
}
