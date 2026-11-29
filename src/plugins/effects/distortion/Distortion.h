#pragma once

#include "core/PluginBase.h"
#include "dsp/Waveshaper.h"
#include "dsp/Biquad.h"
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>

namespace dishsoap
{
    // Distortion / saturation. Drives the signal into a selectable waveshaping
    // curve. Pro touches: 4× oversampling (kills the aliasing that makes cheap
    // distortion sound harsh), a Bias control for asymmetry (even harmonics →
    // warmth/octave character), and a Tone tilt to balance the result.
    //
    // Publishes in/out peak so the editor can ride a live dot along the transfer
    // curve and show output level.
    class DistortionProcessor : public PluginBase
    {
    public:
        DistortionProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        std::atomic<float> uiInPeak  { 0.0f };   // input  peak (0..1+) for the curve dot
        std::atomic<float> uiOutPeak { 0.0f };   // output peak for the meter

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        double baseSr = 44100.0, osSr = 176400.0;
        std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;
        dsp::Biquad toneLo[2], toneHi[2], dcBlock[2];   // tilt tone + DC removal (bias adds DC)
        float lastTone = -1.0f;

        juce::SmoothedValue<float> drive, mix, level, bias;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* mixParam   = nullptr;
        std::atomic<float>* levelParam = nullptr;
        std::atomic<float>* typeParam  = nullptr;
        std::atomic<float>* biasParam  = nullptr;
        std::atomic<float>* toneParam  = nullptr;
    };
}
