#pragma once

#include "core/PluginBase.h"
#include "dsp/SpectrumAnalyser.h"

namespace dishsoap
{
    // A visual analyser: audio passes through untouched while a scrolling
    // time-frequency spectrogram is drawn from the shared FFT analyser.
    class SpectrogramProcessor : public PluginBase
    {
    public:
        SpectrogramProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;

        dsp::SpectrumAnalyser& spectrum() noexcept { return analyser; }
        double currentSampleRate() const noexcept { return sr; }

    private:
        dsp::SpectrumAnalyser analyser;
        double sr = 44100.0;
    };
}
