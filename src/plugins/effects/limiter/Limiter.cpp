#include "Limiter.h"
#include "LimiterEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout LimiterProcessor::layout()
    {
        using namespace juce;
        const auto unit = [] (const char* label) { return AudioParameterFloatAttributes().withLabel (label); };
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "gain", 1 }, "Gain",
                   NormalisableRange<float> (0.0f, 24.0f, 0.1f), 0.0f, unit ("dB")));   // drive in
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "ceiling", 1 }, "Ceiling",
                   NormalisableRange<float> (-24.0f, 0.0f, 0.1f), -0.3f, unit ("dB")));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "release", 1 }, "Release",
                   NormalisableRange<float> (1.0f, 500.0f, 1.0f, 0.4f), 80.0f, unit ("ms")));
        // Appended after legacy parameters (0..2) so saved automation/indices stay intact.
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "clip", 1 }, "Soft Clip",
                   NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.0f));
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "auto_rel", 1 }, "Auto Release", false));
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "true_peak", 1 }, "True Peak", true));
        return l;
    }

    LimiterProcessor::LimiterProcessor()
        : PluginBase ("Dish Soap Limiter", layout(), false)
    {
        gainParam     = apvts.getRawParameterValue ("gain");
        ceilingParam  = apvts.getRawParameterValue ("ceiling");
        releaseParam  = apvts.getRawParameterValue ("release");
        clipParam     = apvts.getRawParameterValue ("clip");
        autoRelParam  = apvts.getRawParameterValue ("auto_rel");
        truePeakParam = apvts.getRawParameterValue ("true_peak");

        factoryPresets = {
            { "Init",           { { "gain", 0.0f },  { "ceiling", -0.3f }, { "release", 150.0f }, { "clip", 0.0f }, { "auto_rel", 0.0f }, { "true_peak", 1.0f } } },
            { "Transparent",    { { "gain", 0.0f },  { "ceiling", -0.3f }, { "release", 120.0f }, { "clip", 0.0f }, { "auto_rel", 0.0f }, { "true_peak", 1.0f } } },
            { "Safety Catch",   { { "gain", 0.0f },  { "ceiling", -1.0f }, { "release", 200.0f }, { "clip", 0.0f }, { "auto_rel", 0.0f }, { "true_peak", 1.0f } } },
            { "Streaming -1dB", { { "gain", 3.0f },  { "ceiling", -1.0f }, { "release", 100.0f }, { "clip", 0.0f }, { "auto_rel", 1.0f }, { "true_peak", 1.0f } } },
            { "Loud Master",    { { "gain", 6.0f },  { "ceiling", -0.3f }, { "release", 60.0f },  { "clip", 0.0f }, { "auto_rel", 0.0f }, { "true_peak", 1.0f } } },
            { "Bus Trim",       { { "gain", 2.0f },  { "ceiling", -0.5f }, { "release", 180.0f }, { "clip", 0.0f }, { "auto_rel", 0.0f }, { "true_peak", 1.0f } } },
            { "Drum Bus Tame",  { { "gain", 4.0f },  { "ceiling", -0.5f }, { "release", 45.0f },  { "clip", 0.0f }, { "auto_rel", 0.0f }, { "true_peak", 1.0f } } },
            { "Brick Wall",     { { "gain", 12.0f }, { "ceiling", -0.1f }, { "release", 30.0f },  { "clip", 0.0f }, { "auto_rel", 0.0f }, { "true_peak", 1.0f } } },
            { "Mastering Auto",   { { "gain", 4.0f }, { "ceiling", -1.0f }, { "release", 80.0f }, { "clip", 0.15f }, { "auto_rel", 1.0f }, { "true_peak", 1.0f } } },
            { "Loud Clip + Limit",{ { "gain", 8.0f }, { "ceiling", -0.3f }, { "release", 50.0f }, { "clip", 0.45f }, { "auto_rel", 1.0f }, { "true_peak", 1.0f } } },
        };
    }

    void LimiterProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        limiter.prepare (sampleRate);
        inGain.reset (sampleRate, 0.01);
        inGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (gainParam->load()));

        // Report the lookahead so the host's PDC keeps this track in time with
        // the rest of the mix.
        setLatencySamples (limiter.getLatencySamples());

        hopSize = juce::jmax (1, (int) (sampleRate * scopeSeconds / scopeN));
        hopCounter = 0; hopIn = hopOut = 0.0f; hopGain = 1.0f;
        for (auto& s : scopeIn)  s.store (0.0f, std::memory_order_relaxed);
        for (auto& s : scopeOut) s.store (0.0f, std::memory_order_relaxed);
        for (auto& s : scopeGr)  s.store (0.0f, std::memory_order_relaxed);
        scopeInLead.store (juce::roundToInt ((float) limiter.getLatencySamples() / (float) hopSize),
                           std::memory_order_relaxed);
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    juce::AudioProcessorEditor* LimiterProcessor::createEditor()
    {
        return new LimiterEditor (*this);
    }

    void LimiterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void LimiterProcessor::processWetBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        limiter.setParams (ceilingParam->load(),
                           releaseParam->load(),
                           autoRelParam->load() > 0.5f,
                           truePeakParam->load() > 0.5f,
                           clipParam->load());
        inGain.setTargetValue (juce::Decibels::decibelsToGain (gainParam->load()));

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        auto* left  = buffer.getWritePointer (0);
        auto* right = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;

        for (int n = 0; n < numSamples; ++n)
        {
            const float g = inGain.getNextValue();
            float l = left[n] * g;
            float r = right != nullptr ? right[n] * g : l;

            const float inPeak = juce::jmax (std::abs (l), std::abs (r));   // post-gain, pre-limit
            limiter.process (l, r);

            left[n] = l;
            if (right != nullptr) right[n] = r;

            hopIn  = juce::jmax (hopIn,  inPeak);
            hopOut = juce::jmax (hopOut, juce::jmax (std::abs (l), std::abs (r)));
            hopGain = juce::jmin (hopGain, limiter.getGainReduction());
            if (++hopCounter >= hopSize)
            {
                const int w = scopeWrite.load (std::memory_order_relaxed);
                scopeIn[(size_t) w].store (hopIn, std::memory_order_relaxed);
                scopeOut[(size_t) w].store (hopOut, std::memory_order_relaxed);
                scopeGr[(size_t) w].store (juce::Decibels::gainToDecibels (hopGain, -60.0f),
                                           std::memory_order_relaxed);
                scopeWrite.store ((w + 1) % scopeN, std::memory_order_relaxed);
                hopCounter = 0; hopIn = hopOut = 0.0f; hopGain = 1.0f;
            }
        }

        uiGrDb.store (juce::Decibels::gainToDecibels (limiter.getGainReduction(), -60.0f),
                      std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::LimiterProcessor();
}
#endif
