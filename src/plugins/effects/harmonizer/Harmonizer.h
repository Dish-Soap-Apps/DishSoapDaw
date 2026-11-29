#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/RealtimePitchShifter.h"
#include <array>
#include <atomic>
#include <vector>

namespace dishsoap
{
    class HarmonizerProcessor : public PluginBase
    {
    public:
        static constexpr int numVoices = 4;
        static constexpr int scopeN = 384;

        HarmonizerProcessor();
        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& state() noexcept { return apvts; }

        std::array<std::atomic<float>, numVoices> uiVoiceLevel {};
        // The editor's scope: the last scopeN samples of the input and of the
        // output, sample for sample at the same moment. The harmony is late by
        // the pitch shifter's latency, so the input kept here is the delayed
        // copy the dry path uses, not the sample that has only just arrived.
        std::array<std::atomic<float>, scopeN> scopeIn {}, scopeOut {};
        std::atomic<int> scopeWrite { 0 }, uiLatency { 0 };

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static juce::String voiceId (int voice, const char* suffix);

        struct VoiceDsp
        {
            dsp::RealtimePitchShifter shifter;
            juce::AudioBuffer<float> shifted;
            std::array<std::vector<float>, 2> delay;
            int write = 0;
            juce::SmoothedValue<float> gain;
        };

        std::array<VoiceDsp, numVoices> voices;
        juce::AudioBuffer<float> inputScratch;
        std::array<std::vector<float>, 2> dryDelay;
        int dryWrite = 0, latency = 0, preparedBlock = 0;
        double sr = 44100.0;
        dsp::Biquad outputHp[2], outputLp[2];
        float lastLow = -1.0f, lastHigh = -1.0f;
        juce::SmoothedValue<float> dryGain, outputGain, widthSmooth;

        std::array<std::atomic<float>*, numVoices> onP {}, intervalP {}, levelP {},
            panP {}, formantP {}, delayP {};
        std::atomic<float>* dryP = nullptr;
        std::atomic<float>* humanizeP = nullptr;
        std::atomic<float>* widthP = nullptr;
        std::atomic<float>* lowP = nullptr;
        std::atomic<float>* highP = nullptr;
        std::atomic<float>* outputP = nullptr;
    };
}
