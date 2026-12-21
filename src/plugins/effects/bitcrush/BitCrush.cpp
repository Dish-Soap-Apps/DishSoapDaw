#include "BitCrush.h"
#include "BitCrushEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout BitCrushProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "bits", 1 }, "Bits",
                   NormalisableRange<float> (1.0f, 16.0f, 0.1f), 8.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "rate", 1 }, "Rate",
                   NormalisableRange<float> (250.0f, 48000.0f, 1.0f, 0.3f), 16000.0f));   // Hz
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "filter", 1 }, "Filter",
                   NormalisableRange<float> (200.0f, 20000.0f, 1.0f, 0.3f), 20000.0f));   // post LP cutoff
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "reso", 1 }, "Resonance",
                   NormalisableRange<float> (0.4f, 8.0f, 0.01f, 0.5f), 0.707f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "noise", 1 }, "Noise",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "level", 1 }, "Level",
                   NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f));
        return l;
    }

    BitCrushProcessor::BitCrushProcessor()
        : PluginBase ("Dish Soap BitCrush", layout(), false)
    {
        bitsParam   = apvts.getRawParameterValue ("bits");
        rateParam   = apvts.getRawParameterValue ("rate");
        filterParam = apvts.getRawParameterValue ("filter");
        resoParam   = apvts.getRawParameterValue ("reso");
        noiseParam  = apvts.getRawParameterValue ("noise");
        mixParam    = apvts.getRawParameterValue ("mix");
        levelParam  = apvts.getRawParameterValue ("level");

        factoryPresets = {
            // The program a new BitCrush loads: plainly crushed, not a setting
            // you have to strain to hear.
            { "8-Bit",       { { "bits", 8.0f },  { "rate", 16000.0f }, { "filter", 20000.0f }, { "reso", 0.7f }, { "noise", 0.0f },  { "mix", 1.0f }, { "level", 0.0f } } },
            { "Telephone",   { { "bits", 6.0f },  { "rate", 8000.0f },  { "filter", 3500.0f },  { "reso", 1.4f }, { "noise", 0.08f }, { "mix", 1.0f }, { "level", 0.0f } } },
            { "Vinyl Lo-Fi", { { "bits", 12.0f }, { "rate", 22050.0f }, { "filter", 9000.0f },  { "reso", 0.7f }, { "noise", 0.25f }, { "mix", 1.0f }, { "level", 0.0f } } },
            { "S&H Steps",   { { "bits", 10.0f }, { "rate", 4000.0f },  { "filter", 16000.0f }, { "reso", 0.7f }, { "noise", 0.0f },  { "mix", 1.0f }, { "level", 0.0f } } },
            { "Destroyed",   { { "bits", 2.0f },  { "rate", 6000.0f },  { "filter", 12000.0f }, { "reso", 1.0f }, { "noise", 0.15f }, { "mix", 1.0f }, { "level", -3.0f } } },
            { "Init",        { { "bits", 16.0f }, { "rate", 44100.0f }, { "filter", 20000.0f }, { "reso", 0.7f }, { "noise", 0.0f },  { "mix", 1.0f },  { "level", 0.0f } } },
            // -- Vintage samplers --
            { "12-Bit Sampler", { { "bits", 12.0f }, { "rate", 26040.0f }, { "filter", 12000.0f }, { "reso", 0.7f }, { "noise", 0.03f }, { "mix", 1.0f }, { "level", 0.0f } } },
            { "Console Grit",{ { "bits", 14.0f }, { "rate", 32000.0f }, { "filter", 14000.0f }, { "reso", 0.7f }, { "noise", 0.05f }, { "mix", 1.0f },  { "level", 0.0f } } },
            { "Tape Hiss",   { { "bits", 14.0f }, { "rate", 44100.0f }, { "filter", 8000.0f },  { "reso", 0.7f }, { "noise", 0.30f }, { "mix", 1.0f },  { "level", -1.0f } } },
            // -- Character --
            { "Chiptune",    { { "bits", 4.0f },  { "rate", 16000.0f }, { "filter", 18000.0f }, { "reso", 0.7f }, { "noise", 0.0f },  { "mix", 1.0f },  { "level", -2.0f } } },
            { "AM Radio",    { { "bits", 8.0f },  { "rate", 11025.0f }, { "filter", 4500.0f },  { "reso", 1.2f }, { "noise", 0.18f }, { "mix", 1.0f },  { "level", 0.0f } } },
            { "Underwater",  { { "bits", 10.0f }, { "rate", 12000.0f }, { "filter", 1800.0f },  { "reso", 2.0f }, { "noise", 0.05f }, { "mix", 1.0f },  { "level", 0.0f } } },
            // -- Parallel --
            { "Parallel Dirt", { { "bits", 5.0f }, { "rate", 9000.0f }, { "filter", 10000.0f }, { "reso", 0.9f }, { "noise", 0.08f }, { "mix", 0.35f }, { "level", 0.0f } } },
        };
    }

    juce::AudioProcessorEditor* BitCrushProcessor::createEditor() { return new BitCrushEditor (*this); }

    void BitCrushProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        rng.setSeed (0x43727368);      // the same noise every time, so an export matches playback
        for (auto& c : crushers) c.reset();
        for (auto& f : lp) f.reset();
        lastCut = lastReso = -1.0f;
        mix.reset (sampleRate, 0.01);
        mix.setCurrentAndTargetValue (mixParam->load());
        level.reset (sampleRate, 0.01);
        level.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (levelParam->load()));
        noiseAmt.reset (sampleRate, 0.01);
        noiseAmt.setCurrentAndTargetValue (noiseParam->load());
        noisePresence.prepare (sampleRate);
        for (auto& v : scopeIn)  v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : scopeOut) v.store (0.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
    }

    void BitCrushProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;

        const float bits = bitsParam->load();
        const float rate = rateParam->load();
        mix.setTargetValue (mixParam->load());
        level.setTargetValue (juce::Decibels::decibelsToGain (levelParam->load()));
        noiseAmt.setTargetValue (noiseParam->load());

        // Rebuild the post filter only when it changes.
        const float cut  = juce::jmin (filterParam->load(), (float) (sr * 0.49));
        const float reso = resoParam->load();
        if (std::abs (cut - lastCut) > 0.5f || std::abs (reso - lastReso) > 0.001f)
        {
            for (auto& f : lp) f.makeLowpass (sr, cut, reso);
            lastCut = cut; lastReso = reso;
        }

        const float hold = juce::jmax (1.0f, (float) (sr / juce::jmax (1.0f, rate)));
        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (buffer.getNumChannels(), (int) crushers.size());
        for (int ch = 0; ch < numChannels; ++ch)
        {
            crushers[(size_t) ch].bits = bits;
            crushers[(size_t) ch].downsample = hold;
        }

        for (int n = 0; n < numSamples; ++n)
        {
            const float m  = mix.getNextValue();
            const float lv = level.getNextValue();
            float inputPeak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                inputPeak = std::max (inputPeak, std::abs (buffer.getSample (ch, n)));
            // The hiss rides on the input, so silence stays silent.
            const float nz = noiseAmt.getNextValue() * noisePresence.process (inputPeak);

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float x       = buffer.getSample (ch, n);
                const float crushed = crushers[(size_t) ch].process (x);   // quantise + sample/hold

                float wet = crushed + (rng.nextFloat() * 2.0f - 1.0f) * nz * 0.2f;   // hiss
                wet = lp[(size_t) ch].process (wet);                                  // tame/shape

                const float out = (x * (1.0f - m) + wet * m) * lv;
                buffer.setSample (ch, n, out);

                // The scope shows what goes in against what comes OUT: after
                // the noise, the filter, the mix and the level, so every
                // control moves the picture.
                if (ch == 0)
                {
                    const int w = scopeWrite.load (std::memory_order_relaxed);
                    scopeIn [(size_t) w].store (x,   std::memory_order_relaxed);
                    scopeOut[(size_t) w].store (out, std::memory_order_relaxed);
                    scopeWrite.store ((w + 1) % scopeN, std::memory_order_relaxed);
                }
            }
        }
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::BitCrushProcessor();
}
#endif
