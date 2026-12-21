#pragma once

#include "core/PluginBase.h"
#include "dsp/EnvelopeFollower.h"
#include "dsp/Dynamics.h"
#include "dsp/DelayLine.h"
#include "dsp/Biquad.h"
#include "dsp/AntialiasedNonlinearity.h"
#include <array>

namespace dishsoap
{
    class CompressorProcessor : public PluginBase
    {
    public:
        CompressorProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;   // bespoke visual editor

        // ── Live data for the editor (read on the message thread; the relaxed
        //    atomics make a torn read harmless for a visualiser) ──────────────
        // The last few seconds as one peak per slice: the level going in, the
        // level coming out, and the most the gain was turned down in between.
        static constexpr int scopeN = 480;
        static constexpr double scopeSeconds = 3.0;
        std::array<std::atomic<float>, scopeN> scopeIn {};     // peak, input
        std::array<std::atomic<float>, scopeN> scopeOut {};    // peak, output (after makeup)
        std::array<std::atomic<float>, scopeN> scopeGr {};     // gain reduction in dB, 0 or below
        std::atomic<int>   scopeWrite { 0 };
        std::atomic<float> uiInputDb  { -100.0f };             // detector level at peak reduction
        std::atomic<float> uiGrDb     { 0.0f };                // current gain reduction (dB, ≤ 0)
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        dsp::EnvelopeFollower follower;        // stereo-linked detector

        // Detector high-pass. The compressor still COMPRESSES full-range audio;
        // this only changes what it listens to, so bass stops pumping the whole
        // mix down every kick. 20 Hz = off, which is the default, so nothing
        // that already exists changes.
        dsp::Biquad scHP[2];
        float lastScFreq = -1.0f;
        double sr = 44100.0;
        juce::SmoothedValue<float> makeup, mixS;
        float rmsState = 0.0f;
        float rmsAlpha = 0.01f;
        float slowGrEnv = 0.0f;
        float slowGrAlpha = 0.001f;
        std::array<dsp::AntialiasedTanh, 2> charSat;

        // 5 ms lookahead: detect on the incoming signal, apply the gain to a
        // delayed copy — the gain has already ducked when a transient arrives.
        // Constant latency, reported via setLatencySamples; the host's PDC
        // aligns it (same path the Gate/Limiter already use).
        std::array<dsp::DelayLine, 2> laLines;
        int laSamples = 0;

        // Scope accumulation (audio thread only).
        int   hopSize = 64, hopCounter = 0;
        float hopIn = 0.0f, hopOut = 0.0f, hopGr = 0.0f;

        std::atomic<float>* threshParam  = nullptr;
        std::atomic<float>* ratioParam   = nullptr;
        std::atomic<float>* attackParam  = nullptr;
        std::atomic<float>* releaseParam = nullptr;
        std::atomic<float>* kneeParam    = nullptr;
        std::atomic<float>* makeupParam   = nullptr;
        std::atomic<float>* scFreqParam   = nullptr;
        std::atomic<float>* mixParam      = nullptr;
        std::atomic<float>* detectorParam = nullptr;
        std::atomic<float>* autoRelParam  = nullptr;
        std::atomic<float>* modeParam     = nullptr;
    };
}
