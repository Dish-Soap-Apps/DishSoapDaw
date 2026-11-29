#pragma once

#include "core/PluginBase.h"
#include "dsp/FeedbackTail.h"
#include "dsp/DelayLine.h"
#include "dsp/Biquad.h"
#include "dsp/Lfo.h"
#include "dsp/AntialiasedNonlinearity.h"
#include <atomic>

namespace dishsoap
{
    // Tape delay with vintage character: separate Wow (slow) and Flutter (fast)
    // pitch wobble, a darkening Tone filter and Drive (tanh tape saturation) in
    // the feedback path, Age (tape hiss that builds with the repeats), tempo
    // Sync, and a multi-Head mode (Space-Echo-style rhythmic taps).
    class TapeDelayProcessor : public PluginBase
    {
    public:
        TapeDelayProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        // Age hiss rides on what is on the tape (see processBlock), so it dies
        // away with the echoes and the tail is the echoes' tail.
        double getTailLengthSeconds() const override
        {
            return feedbackTail.seconds (1.508, fbParam->load());
        }
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        static float beatsForDivision (int idx) noexcept
        { static const float b[10] = { 4.0f, 2.0f, 1.5f, 1.0f, 2.0f / 3.0f, 0.75f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f };
          return b[juce::jlimit (0, 9, idx)]; }

        std::atomic<float> uiTimeMs { 300.0f };
        std::atomic<float> uiWobble { 0.0f };     // current wow+flutter offset, normalized -1..1
        std::atomic<float> uiWobbleMs { 0.0f };   // the same offset as the time it adds to the echo, in ms
        std::atomic<float> uiTapeActivity { 0.0f }; // 1 while sound is being recorded, falling as the echoes die away
        std::atomic<int>   uiBlocks { 0 };        // counts processed blocks, so the editor can tell the tape is running

    private:
        dsp::FeedbackTail feedbackTail;
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        double wowPhase = 0.0, flutPhase = 0.0;
        dsp::DelayLine delays[2];
        dsp::Biquad    tone[2];
        dsp::AntialiasedTanh tapeSaturation[2];
        juce::Random   rng;
        float hissLp[2] { 0.0f, 0.0f };   // one-pole state: tape hiss is dark, not white
        float tapeActivity[2] { 0.0f, 0.0f };   // 1 while recording input, then falls with the repeats
        float hissK = 0.5f;               // coefficient for ~6 kHz, set in prepareToPlay
        float lastTone = -1.0f;
        juce::SmoothedValue<float> mixSmooth, fbSmooth, timeSmooth;

        std::atomic<float>* timeParam     = nullptr;   // ms
        std::atomic<float>* syncParam     = nullptr;
        std::atomic<float>* divisionParam = nullptr;
        std::atomic<float>* fbParam       = nullptr;
        std::atomic<float>* toneParam     = nullptr;   // Hz (lowpass)
        std::atomic<float>* wowParam      = nullptr;
        std::atomic<float>* flutterParam  = nullptr;
        std::atomic<float>* driveParam    = nullptr;
        std::atomic<float>* ageParam      = nullptr;   // hiss
        std::atomic<float>* headsParam    = nullptr;   // 1/2/3
        std::atomic<float>* mixParam      = nullptr;
    };
}
