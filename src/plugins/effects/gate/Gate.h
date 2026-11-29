#pragma once

#include "core/PluginBase.h"
#include "dsp/EnvelopeFollower.h"
#include "dsp/Dynamics.h"
#include "dsp/Biquad.h"
#include "dsp/DelayLine.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // Noise gate / downward expander. Beyond the basic threshold/ratio/range, it
    // has the controls a real gate needs:
    //   • Hold       — keep the gate open for a minimum time so decaying tails
    //                  and ringing don't get chopped / chatter.
    //   • Hysteresis — separate open/close thresholds; stops fluttering when the
    //                  level hovers around the threshold.
    //   • SC Freq    — sidechain high-pass so low-end rumble / kick bleed can't
    //                  hold the gate open.
    //   • Lookahead  — detect ahead of the audio (constant-latency delay tap) so
    //                  fast transients aren't clipped on open.
    //
    // Publishes detector level + gain-reduction history and the open/closed state
    // so the editor can show what the gate is doing.
    class GateProcessor : public PluginBase
    {
    public:
        GateProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // --- scope (audio thread -> UI; relaxed atomics, benign races) ---
        static constexpr int scopeN = 256;
        std::array<std::atomic<float>, scopeN> levelHist {};   // detector level dB (-90..0)
        std::array<std::atomic<float>, scopeN> grHist {};      // attenuation magnitude dB (>= 0)
        std::array<std::atomic<float>, scopeN> inHist {};      // peak of the sound going in (gain), in step with outHist
        std::array<std::atomic<float>, scopeN> outHist {};     // peak of the sound coming out (gain)
        std::atomic<int>   scopeWrite { 0 };
        std::atomic<float> uiLevelDb { -90.0f };
        std::atomic<float> uiGrDb    { 0.0f };
        std::atomic<float> uiOpen    { 0.0f };                 // 1 = open, 0 = closed
        std::atomic<float> uiExternalKey { 0.0f };             // 1 = the gate listens to the side-chain input

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        int    maxLA = 240;                  // lookahead delay (constant latency), set in prepare
        std::array<dsp::DelayLine, 2> dl;    // audio delay for lookahead
        std::array<dsp::DelayLine, 2> scDl;  // external key delay (same variable lookahead tap)
        dsp::Biquad scHP[2];                 // sidechain high-pass
        dsp::EnvelopeFollower detEnv;        // fast level detector
        float lastScFreq = -1.0f;

        // Gate state machine.
        bool  open = false;
        int   holdCtr = 0;
        float gainEnv = 1.0f;

        // Hop accumulation for the scrolling graph.
        int   hopSize = 256, hopCounter = 0;
        float hopLevel = -100.0f, hopGr = 0.0f;
        float hopIn = 0.0f, hopOut = 0.0f;

        std::atomic<float>* threshParam    = nullptr;
        std::atomic<float>* ratioParam     = nullptr;
        std::atomic<float>* rangeParam     = nullptr;
        std::atomic<float>* attackParam    = nullptr;
        std::atomic<float>* holdParam      = nullptr;
        std::atomic<float>* releaseParam   = nullptr;
        std::atomic<float>* hystParam      = nullptr;
        std::atomic<float>* scFreqParam    = nullptr;
        std::atomic<float>* lookaheadParam = nullptr;
    };
}
