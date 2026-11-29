#include "Phaser.h"
#include "PhaserEditor.h"
#include "dsp/Waveshaper.h"   // softLimit on the feedback tap
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout PhaserProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "rate", 1 }, "Rate",
                   NormalisableRange<float> (0.05f, 8.0f, 0.01f, 0.4f), 0.5f));    // Hz
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "depth", 1 }, "Depth",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.7f));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "stages", 1 }, "Stages", StringArray { "2", "4", "6", "8", "12" }, 2));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "center", 1 }, "Center",
                   NormalisableRange<float> (100.0f, 4000.0f, 1.0f, 0.35f), 600.0f));   // Hz
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "feedback", 1 }, "Feedback",
                   NormalisableRange<float> (0.0f, 0.95f, 0.001f), 0.3f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "spread", 1 }, "Spread",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));         // stereo LFO offset
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));
        return l;
    }

    PhaserProcessor::PhaserProcessor()
        : PluginBase ("Dish Soap Phaser", layout(), false)
    {
        rateParam   = apvts.getRawParameterValue ("rate");
        depthParam  = apvts.getRawParameterValue ("depth");
        stagesParam = apvts.getRawParameterValue ("stages");
        centerParam = apvts.getRawParameterValue ("center");
        fbParam     = apvts.getRawParameterValue ("feedback");
        spreadParam = apvts.getRawParameterValue ("spread");
        mixParam    = apvts.getRawParameterValue ("mix");

        factoryPresets = {
            { "Classic",   { { "rate", 0.4f }, { "depth", 0.7f }, { "stages", 2.0f }, { "center", 600.0f },  { "feedback", 0.3f },  { "spread", 0.0f }, { "mix", 0.5f } } },
            { "Deep Sweep",{ { "rate", 0.2f }, { "depth", 0.9f }, { "stages", 3.0f }, { "center", 500.0f },  { "feedback", 0.6f },  { "spread", 0.3f }, { "mix", 0.6f } } },
            { "Fast Whoosh",{ { "rate", 3.0f },{ "depth", 0.5f }, { "stages", 1.0f }, { "center", 900.0f },  { "feedback", 0.2f },  { "spread", 0.5f }, { "mix", 0.5f } } },
            { "Jet",       { { "rate", 0.15f },{ "depth", 1.0f }, { "stages", 4.0f }, { "center", 700.0f },  { "feedback", 0.85f }, { "spread", 0.4f }, { "mix", 0.5f } } },
            { "Stereo Wide",{ { "rate", 0.3f },{ "depth", 0.8f }, { "stages", 2.0f }, { "center", 650.0f },  { "feedback", 0.4f },  { "spread", 1.0f }, { "mix", 0.5f } } },
            { "Init",       { { "rate", 0.4f }, { "depth", 0.6f }, { "stages", 2.0f }, { "center", 700.0f },  { "feedback", 0.2f },  { "spread", 0.0f }, { "mix", 0.5f } } },
            // -- Subtle --
            { "Gentle Swirl",{ { "rate", 0.25f },{ "depth", 0.35f }, { "stages", 1.0f }, { "center", 900.0f }, { "feedback", 0.15f }, { "spread", 0.3f }, { "mix", 0.35f } } },
            { "Keys Motion",{ { "rate", 0.5f }, { "depth", 0.45f }, { "stages", 2.0f }, { "center", 800.0f },  { "feedback", 0.25f }, { "spread", 0.6f }, { "mix", 0.40f } } },
            { "Pad Drift",  { { "rate", 0.08f },{ "depth", 0.8f }, { "stages", 3.0f }, { "center", 550.0f },  { "feedback", 0.4f },  { "spread", 0.8f }, { "mix", 0.5f } } },
            // -- Character --
            { "Funk Guitar",{ { "rate", 1.2f }, { "depth", 0.75f }, { "stages", 2.0f }, { "center", 1000.0f }, { "feedback", 0.5f },  { "spread", 0.2f }, { "mix", 0.55f } } },
            { "Bass Phase", { { "rate", 0.35f },{ "depth", 0.6f }, { "stages", 1.0f }, { "center", 300.0f },  { "feedback", 0.3f },  { "spread", 0.0f }, { "mix", 0.4f } } },
            { "Vocal Shimmer",{ { "rate", 0.6f },{ "depth", 0.5f }, { "stages", 2.0f }, { "center", 1400.0f }, { "feedback", 0.2f },  { "spread", 0.7f }, { "mix", 0.35f } } },
            { "Twelve Deep",{ { "rate", 0.12f },{ "depth", 1.0f }, { "stages", 4.0f }, { "center", 600.0f },  { "feedback", 0.7f },  { "spread", 0.5f }, { "mix", 0.6f } } },
        };
    }

    juce::AudioProcessorEditor* PhaserProcessor::createEditor() { return new PhaserEditor (*this); }

    void PhaserProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        uiSr.store ((float) sampleRate, std::memory_order_relaxed);
        lfoPhase = 0.0;
        for (auto& chan : stages) for (auto& s : chan) s = {};
        lastOut[0] = lastOut[1] = 0.0f;
        mixSmooth.reset (sampleRate, 0.02);
        fbSmooth.reset (sampleRate, 0.02);
        depthSmooth.reset (sampleRate, 0.02);
    }

    void PhaserProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;

        const float rate   = rateParam->load();
        const float center = centerParam->load();
        const int   nStg   = stagesFor ((int) stagesParam->load());
        const float spread = spreadParam->load() * 0.5f;
        depthSmooth.setTargetValue (depthParam->load());
        mixSmooth.setTargetValue (mixParam->load());
        fbSmooth.setTargetValue (fbParam->load());

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (buffer.getNumChannels(), 2);
        const double phaseInc = (double) rate / sr;
        const float  nyq = (float) (sr * 0.45);
        const float  maxOct = 2.2f;

        float aCh0 = 0.0f;
        for (int n = 0; n < numSamples; ++n)
        {
            const float mix   = mixSmooth.getNextValue();
            const float fb    = fbSmooth.getNextValue();
            const float depth = depthSmooth.getNextValue();

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float ph    = (float) (lfoPhase + (ch == 1 ? spread : 0.0f));
                const float lfoBi = dsp::lfoValueBipolar (dsp::LfoShape::sine, ph);
                const float fc    = juce::jlimit (40.0f, nyq,
                                                  center * std::pow (2.0f, lfoBi * depth * maxOct));
                const float t     = std::tan (juce::MathConstants<float>::pi * fc / (float) sr);
                const float a     = (t - 1.0f) / (t + 1.0f);
                if (ch == 0) aCh0 = a;

                const float in = buffer.getSample (ch, n);
                // Soft-limit only the feedback tap so near-unity feedback
                // ("Jet") builds character instead of a runaway resonance.
                float x = in + fb * dsp::softLimit (lastOut[ch]);
                for (int s = 0; s < nStg; ++s)
                    x = stages[ch][s].process (x, a);
                lastOut[ch] = x;
                buffer.setSample (ch, n, in * (1.0f - mix) + x * mix);
            }

            lfoPhase += phaseInc;
            if (lfoPhase >= 1.0e7) lfoPhase -= 1.0e7;
        }

        uiCoef.store (aCh0, std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::PhaserProcessor();
}
#endif
