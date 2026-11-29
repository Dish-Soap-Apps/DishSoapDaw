#include "Transient.h"
#include "TransientEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout TransientProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "attack", 1 }, "Attack",
                   NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f));     // dB
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "sustain", 1 }, "Sustain",
                   NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f));     // dB
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "sens", 1 }, "Sensitivity",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "output", 1 }, "Output",
                   NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f));     // dB
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        return l;
    }

    TransientProcessor::TransientProcessor()
        : PluginBase ("Dish Soap Transient", layout(), false)
    {
        attackParam  = apvts.getRawParameterValue ("attack");
        sustainParam = apvts.getRawParameterValue ("sustain");
        sensParam    = apvts.getRawParameterValue ("sens");
        outputParam  = apvts.getRawParameterValue ("output");
        mixParam     = apvts.getRawParameterValue ("mix");

        factoryPresets = {
            { "Punch Up",   { { "attack", 8.0f },  { "sustain", 0.0f },  { "sens", 0.35f }, { "output", 0.0f }, { "mix", 1.0f } } },
            { "Soften",     { { "attack", -8.0f }, { "sustain", 0.0f },  { "sens", 0.30f }, { "output", 0.0f }, { "mix", 1.0f } } },
            { "Add Body",   { { "attack", 0.0f },  { "sustain", 6.0f },  { "sens", 0.30f }, { "output", -1.0f }, { "mix", 1.0f } } },
            { "Tight Drum", { { "attack", 6.0f },  { "sustain", -7.0f }, { "sens", 0.45f }, { "output", 0.0f }, { "mix", 1.0f } } },
            { "Parallel Pop", { { "attack", 12.0f }, { "sustain", -3.0f }, { "sens", 0.5f }, { "output", 0.0f }, { "mix", 0.6f } } },
            { "Init",         { { "attack", 0.0f },  { "sustain", 0.0f },  { "sens", 0.30f }, { "output", 0.0f }, { "mix", 1.0f } } },
            // -- Drums --
            { "Kick Click",   { { "attack", 9.0f },  { "sustain", -4.0f }, { "sens", 0.45f }, { "output", -1.0f }, { "mix", 1.0f } } },
            { "Snare Snap",   { { "attack", 10.0f }, { "sustain", -2.0f }, { "sens", 0.40f }, { "output", 0.0f }, { "mix", 1.0f } } },
            { "Room Bloom",   { { "attack", -3.0f }, { "sustain", 8.0f },  { "sens", 0.35f }, { "output", -2.0f }, { "mix", 1.0f } } },
            { "Dry Up Kit",   { { "attack", 3.0f },  { "sustain", -9.0f }, { "sens", 0.40f }, { "output", 1.0f }, { "mix", 1.0f } } },
            // -- Melodic --
            { "Guitar Pick",  { { "attack", 7.0f },  { "sustain", -2.0f }, { "sens", 0.35f }, { "output", 0.0f }, { "mix", 1.0f } } },
            { "Bass Define",  { { "attack", 5.0f },  { "sustain", 2.0f },  { "sens", 0.30f }, { "output", -1.0f }, { "mix", 1.0f } } },
            { "Piano Sustain",{ { "attack", -2.0f }, { "sustain", 5.0f },  { "sens", 0.25f }, { "output", -1.0f }, { "mix", 1.0f } } },
            { "Tame Spikes",  { { "attack", -10.0f },{ "sustain", 1.0f },  { "sens", 0.50f }, { "output", 1.0f }, { "mix", 1.0f } } },
        };
    }

    juce::AudioProcessorEditor* TransientProcessor::createEditor() { return new TransientEditor (*this); }

    void TransientProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        fast.prepare (sampleRate); slow.prepare (sampleRate);
        fast.reset(); slow.reset();
        fast.setTimes (1.0f, 50.0f);     // quick — tracks the attack
        slow.setTimes (25.0f, 300.0f);   // lazy  — tracks the body

        gainCoef = std::exp (-1.0f / (0.0015f * (float) sampleRate));   // ~1.5 ms gain smoothing
        gainSmoothed = 1.0f;

        hopSize = juce::jmax (1, (int) (sampleRate * 0.006));
        hopCounter = 0; hopEnvIn = hopEnvOut = 0.0f; hopGainDb = 0.0f;
        for (auto& v : envInHist)  v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : envOutHist) v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : gainHist)   v.store (0.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
    }

    void TransientProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        const float attackDb  = attackParam->load();
        const float sustainDb = sustainParam->load();
        const float sensScale = 1.0f + sensParam->load() * 3.0f;    // 1..4 — detection contrast
        const float outLin    = juce::Decibels::decibelsToGain (outputParam->load());
        const float mix       = mixParam->load();

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();

        for (int n = 0; n < numSamples; ++n)
        {
            float peak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                peak = juce::jmax (peak, std::abs (buffer.getSample (ch, n)));

            const float f = fast.process (peak);
            const float s = slow.process (peak);
            const float ratio = f / (s + 1.0e-6f);

            // fast leading slow → attack; trailing → sustain.
            float gainDb;
            if (ratio >= 1.0f) gainDb = attackDb  * juce::jlimit (0.0f, 1.0f, (ratio - 1.0f) * sensScale);
            else               gainDb = sustainDb * juce::jlimit (0.0f, 1.0f, (1.0f - ratio) * sensScale);

            const float gain = juce::Decibels::decibelsToGain (gainDb);
            gainSmoothed = gain + gainCoef * (gainSmoothed - gain);     // smooth → no zipper distortion

            const float blend = ((1.0f - mix) + mix * gainSmoothed) * outLin;

            for (int ch = 0; ch < numChannels; ++ch)
                buffer.setSample (ch, n, buffer.getSample (ch, n) * blend);

            // Scope.
            // The display shows the shaping as it is heard: after Mix, before Output.
            const float gdb = juce::Decibels::gainToDecibels (juce::jmax ((1.0f - mix) + mix * gainSmoothed, 1.0e-4f), -60.0f);
            hopEnvIn  = juce::jmax (hopEnvIn, peak);
            hopEnvOut = juce::jmax (hopEnvOut, peak * blend);
            if (std::abs (gdb) > std::abs (hopGainDb)) hopGainDb = gdb;
            if (++hopCounter >= hopSize)
            {
                const int w = scopeWrite.load (std::memory_order_relaxed);
                envInHist [(size_t) w].store (hopEnvIn,  std::memory_order_relaxed);
                envOutHist[(size_t) w].store (hopEnvOut, std::memory_order_relaxed);
                gainHist  [(size_t) w].store (hopGainDb, std::memory_order_relaxed);
                scopeWrite.store ((w + 1) % scopeN, std::memory_order_relaxed);
                uiGainDb.store (hopGainDb, std::memory_order_relaxed);
                hopEnvIn = hopEnvOut = 0.0f; hopGainDb = 0.0f; hopCounter = 0;
            }
        }
    }
}

// Tests link several plug-ins into one binary, which can hold only one entry point.
#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::TransientProcessor();
}
#endif
