#include "Reverb.h"
#include "ReverbEditor.h"
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout ReverbProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "predelay", 1 }, "Pre-delay",
                   NormalisableRange<float> (0.0f, 200.0f, 0.1f, 0.5f), 12.0f));   // ms
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "size", 1 }, "Size",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.7f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "decay", 1 }, "Decay",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.6f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "damping", 1 }, "Damping",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "lowcut", 1 }, "Low Cut",
                   NormalisableRange<float> (20.0f, 1000.0f, 1.0f, 0.4f), 20.0f));  // 20 = off
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mod", 1 }, "Modulation",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.25f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "width", 1 }, "Width",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "freeze", 1 }, "Freeze", false));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f));
        return l;
    }

    ReverbProcessor::ReverbProcessor()
        : PluginBase ("Dish Soap Reverb", layout(), false)
    {
        predelayParam = apvts.getRawParameterValue ("predelay");
        sizeParam     = apvts.getRawParameterValue ("size");
        decayParam    = apvts.getRawParameterValue ("decay");
        dampParam     = apvts.getRawParameterValue ("damping");
        lowcutParam   = apvts.getRawParameterValue ("lowcut");
        modParam      = apvts.getRawParameterValue ("mod");
        widthParam    = apvts.getRawParameterValue ("width");
        freezeParam   = apvts.getRawParameterValue ("freeze");
        mixParam      = apvts.getRawParameterValue ("mix");
        tailSeconds = 8.0f;

        factoryPresets = {
            { "Room",       { { "predelay", 8.0f },  { "size", 0.35f }, { "decay", 0.45f }, { "damping", 0.45f }, { "lowcut", 120.0f }, { "mod", 0.2f },  { "width", 0.8f }, { "freeze", 0.0f }, { "mix", 0.22f } } },
            { "Hall",       { { "predelay", 24.0f }, { "size", 0.8f },  { "decay", 0.72f }, { "damping", 0.25f }, { "lowcut", 100.0f }, { "mod", 0.3f },  { "width", 1.0f }, { "freeze", 0.0f }, { "mix", 0.32f } } },
            { "Plate",      { { "predelay", 6.0f },  { "size", 0.55f }, { "decay", 0.6f },  { "damping", 0.12f }, { "lowcut", 200.0f }, { "mod", 0.15f }, { "width", 0.9f }, { "freeze", 0.0f }, { "mix", 0.28f } } },
            { "Cathedral",  { { "predelay", 40.0f }, { "size", 1.0f },  { "decay", 0.9f },  { "damping", 0.1f },  { "lowcut", 90.0f },  { "mod", 0.4f },  { "width", 1.0f }, { "freeze", 0.0f }, { "mix", 0.4f } } },
            { "Shimmer Mod",{ { "predelay", 18.0f }, { "size", 0.85f }, { "decay", 0.8f },  { "damping", 0.2f },  { "lowcut", 150.0f }, { "mod", 0.8f },  { "width", 1.0f }, { "freeze", 0.0f }, { "mix", 0.35f } } },
            { "Freeze Pad", { { "predelay", 0.0f },  { "size", 0.9f },  { "decay", 0.9f },  { "damping", 0.15f }, { "lowcut", 80.0f },  { "mod", 0.5f },  { "width", 1.0f }, { "freeze", 1.0f }, { "mix", 0.5f } } },
            // ── Short / utility ──
            { "Tight Ambience",{ { "predelay", 2.0f },  { "size", 0.18f }, { "decay", 0.22f }, { "damping", 0.55f }, { "lowcut", 180.0f }, { "mod", 0.1f },  { "width", 0.7f }, { "freeze", 0.0f }, { "mix", 0.16f } } },
            { "Drum Room",     { { "predelay", 5.0f },  { "size", 0.4f },  { "decay", 0.35f }, { "damping", 0.5f },  { "lowcut", 160.0f }, { "mod", 0.1f },  { "width", 0.9f }, { "freeze", 0.0f }, { "mix", 0.20f } } },
            { "Vocal Plate",   { { "predelay", 14.0f }, { "size", 0.5f },  { "decay", 0.55f }, { "damping", 0.2f },  { "lowcut", 220.0f }, { "mod", 0.2f },  { "width", 0.95f },{ "freeze", 0.0f }, { "mix", 0.24f } } },
            // ── Long / effect ──
            { "Snare Gate-ish",{ { "predelay", 4.0f },  { "size", 0.45f }, { "decay", 0.3f },  { "damping", 0.35f }, { "lowcut", 200.0f }, { "mod", 0.0f },  { "width", 1.0f }, { "freeze", 0.0f }, { "mix", 0.30f } } },
            { "Wide Chamber",  { { "predelay", 20.0f }, { "size", 0.7f },  { "decay", 0.65f }, { "damping", 0.3f },  { "lowcut", 110.0f }, { "mod", 0.35f }, { "width", 1.0f }, { "freeze", 0.0f }, { "mix", 0.30f } } },
            { "Infinite Wash", { { "predelay", 30.0f }, { "size", 1.0f },  { "decay", 0.97f }, { "damping", 0.08f }, { "lowcut", 70.0f },  { "mod", 0.6f },  { "width", 1.0f }, { "freeze", 0.0f }, { "mix", 0.45f } } },
        };
    }

    juce::AudioProcessorEditor* ReverbProcessor::createEditor() { return new ReverbEditor (*this); }

    void ReverbProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        reverb.prepare (sampleRate);
        levelEnv = 0.0f;
        dryEnv = wetEnv = 0.0f;
        uiDryLevel.store (0.0f, std::memory_order_relaxed);
        uiWetLevel.store (0.0f, std::memory_order_relaxed);
    }

    void ReverbProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;

        const float mix = mixParam->load();
        reverb.setParams (decayParam->load(), dampParam->load(), widthParam->load(), mix);
        reverb.setRoomSize (sizeParam->load());
        reverb.setModulation (modParam->load() * 10.0f);
        reverb.setPredelaySamples ((int) (predelayParam->load() * 0.001f * (float) sr));
        reverb.setLowCut (lowcutParam->load());
        reverb.setFreeze (freezeParam->load() > 0.5f);

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        auto* left  = buffer.getWritePointer (0);
        auto* right = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;

        float blockPeak = 0.0f, dryPeak = 0.0f, wetPeak = 0.0f;
        for (int n = 0; n < numSamples; ++n)
        {
            float l = left[n];
            float r = right != nullptr ? right[n] : l;
            // For the meter only: the reverb mixes dry * (1 - mix) with its
            // own sound (shared/dsp/FdnReverb.h), so taking the dry part back
            // off the output leaves exactly what the reverb added.
            const float dryL = l * (1.0f - mix), dryR = r * (1.0f - mix);
            reverb.process (l, r);
            left[n] = l;
            if (right != nullptr) right[n] = r;
            blockPeak = juce::jmax (blockPeak, 0.5f * (std::abs (l) + std::abs (r)));
            dryPeak = juce::jmax (dryPeak, std::abs (dryL), std::abs (dryR));
            wetPeak = juce::jmax (wetPeak, std::abs (l - dryL), std::abs (r - dryR));
        }

        // Smoothed envelope for the tail display.
        const float target = blockPeak;
        levelEnv += (target > levelEnv ? 0.5f : 0.05f) * (target - levelEnv);
        uiLevel.store (levelEnv, std::memory_order_relaxed);

        // The meter's two levels: up at once, back down 60 dB in 0.15 s, which
        // is quicker than the shortest tail, so a tail is seen falling at its
        // own rate.
        const float fall = std::exp (-6.908f * (float) numSamples / (0.15f * (float) sr));
        dryEnv = juce::jmax (dryPeak, dryEnv * fall);
        wetEnv = juce::jmax (wetPeak, wetEnv * fall);
        uiDryLevel.store (dryEnv, std::memory_order_relaxed);
        uiWetLevel.store (wetEnv, std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ReverbProcessor();
}
#endif
