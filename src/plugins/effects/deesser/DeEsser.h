#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/EnvelopeFollower.h"
#include "dsp/Dynamics.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // De-esser: a frequency-focused dynamics processor that tames sibilance
    // ("ess"/"sh"). A band-pass detector listens to a narrow band of the high
    // end (Frequency + Width); when that band exceeds the Threshold the plugin
    // ducks it. Range caps how much it can ever pull down (prevents lisping).
    //
    //   • Split mode   — subtracts only the ducked sibilance band (transparent).
    //   • Wide mode    — ducks the whole signal by the band's reduction (classic).
    //   • Listen       — solos the detection band so you can tune Frequency by ear.
    //
    // Publishes a gain-reduction + band-level history to the editor so you can
    // SEE how much de-essing is happening and when.
    class DeEsserProcessor : public PluginBase
    {
    public:
        DeEsserProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // --- visualiser scope (audio thread -> UI; relaxed atomics, benign races) ---
        static constexpr int scopeN = 256;
        std::array<std::atomic<float>, scopeN> grHist {};     // reduction magnitude dB (>= 0) over time
        std::array<std::atomic<float>, scopeN> bandHist {};   // sibilance band level dB (-100..0) over time
        std::atomic<int>   scopeWrite { 0 };
        std::atomic<float> uiGrDb   { 0.0f };                 // latest reduction magnitude dB (>= 0)
        std::atomic<float> uiBandDb { -100.0f };              // latest band level dB

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        dsp::Biquad band[2];                 // per-channel sibilance band-pass (detector + splitter)
        dsp::EnvelopeFollower follower;      // stereo-linked sibilance detector
        float lastFreq = -1.0f, lastWidth = -1.0f;

        // Hop accumulation so the scrolling graph isn't tied to block size.
        int   hopSize = 256, hopCounter = 0;
        float hopGr = 0.0f, hopBand = -100.0f;

        std::atomic<float>* freqParam    = nullptr;
        std::atomic<float>* widthParam   = nullptr;
        std::atomic<float>* threshParam  = nullptr;
        std::atomic<float>* ratioParam   = nullptr;
        std::atomic<float>* rangeParam   = nullptr;
        std::atomic<float>* attackParam  = nullptr;
        std::atomic<float>* releaseParam = nullptr;
        std::atomic<float>* modeParam    = nullptr;   // 0 = split, 1 = wide
        std::atomic<float>* listenParam  = nullptr;   // solo the detection band
    };
}
