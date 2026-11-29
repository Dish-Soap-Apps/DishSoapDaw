#include "Spectrogram.h"
#include "SpectrogramEditor.h"

namespace dishsoap
{
    SpectrogramProcessor::SpectrogramProcessor()
        : PluginBase ("Dish Soap Spectrogram", {}, false)   // no parameters; pure analyser
    {
    }

    void SpectrogramProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
    }

    void SpectrogramProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        analyser.pushBlock (buffer);   // audio passes through untouched
        juce::ignoreUnused (midi);
    }

    juce::AudioProcessorEditor* SpectrogramProcessor::createEditor()
    {
        return new SpectrogramEditor (*this);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::SpectrogramProcessor();
}
