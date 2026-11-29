#pragma once

#include "core/PluginBase.h"
#include "dsp/FeedbackTail.h"
#include "dsp/DelayLine.h"
#include "dsp/Biquad.h"
#include "dsp/EnvelopeFollower.h"
#include <atomic>

namespace dishsoap
{
    // Ping-pong delay: echoes bounce between left and right (each tap cross-feeds
    // the other line). Pro touches: tempo Sync to the host, feedback Tone (LP) +
    // Lo-Cut (HP) so repeats darken/thin as they decay (dub/analog feel), stereo
    // Width on the wet, and Ducking so the delays pull back under the dry signal.
    class PingPongProcessor : public PluginBase
    {
    public:
        PingPongProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        double getTailLengthSeconds() const override
        {
            return feedbackTail.seconds (1.5, fbParam->load());
        }
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        static float beatsForDivision (int idx) noexcept
        { static const float b[10] = { 4.0f, 2.0f, 1.5f, 1.0f, 2.0f / 3.0f, 0.75f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f };
          return b[juce::jlimit (0, 9, idx)]; }

        std::atomic<float> uiTimeMs { 350.0f };   // current delay time for the diagram

    private:
        dsp::FeedbackTail feedbackTail;
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double sr = 44100.0;
        dsp::DelayLine delayL, delayR;
        dsp::Biquad lpL, lpR, hpL, hpR;
        dsp::EnvelopeFollower duckEnv;
        float lastTone = -1.0f, lastCut = -1.0f;
        juce::SmoothedValue<float> mixSmooth, fbSmooth, timeSmooth;

        std::atomic<float>* timeParam     = nullptr;   // ms
        std::atomic<float>* syncParam     = nullptr;
        std::atomic<float>* divisionParam = nullptr;
        std::atomic<float>* fbParam       = nullptr;
        std::atomic<float>* toneParam     = nullptr;   // feedback LP
        std::atomic<float>* cutParam      = nullptr;   // feedback HP
        std::atomic<float>* widthParam    = nullptr;
        std::atomic<float>* duckParam     = nullptr;
        std::atomic<float>* mixParam      = nullptr;
    };
}
