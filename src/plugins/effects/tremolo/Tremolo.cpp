#include "Tremolo.h"
#include "TremoloEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout TremoloProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "mode", 1 }, "Mode", StringArray { "Tremolo", "Auto-pan" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "rate", 1 }, "Rate",
                   NormalisableRange<float> (0.1f, 20.0f, 0.01f, 0.4f), 5.0f));   // Hz
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "sync", 1 }, "Sync", false));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "division", 1 }, "Division",
                   StringArray { "1/1", "1/2", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16", "1/16T" }, 6));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "depth", 1 }, "Depth",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.6f));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "shape", 1 }, "Shape",
                   StringArray { "Sine", "Triangle", "Saw", "Square" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "smooth", 1 }, "Smooth",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.15f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "phase", 1 }, "Phase",
                   NormalisableRange<float> (0.0f, 0.5f, 0.001f), 0.0f));         // stereo offset (cycles)
        return l;
    }

    TremoloProcessor::TremoloProcessor()
        : PluginBase ("Dish Soap Tremolo", layout(), false)
    {
        modeParam     = apvts.getRawParameterValue ("mode");
        rateParam     = apvts.getRawParameterValue ("rate");
        syncParam     = apvts.getRawParameterValue ("sync");
        divisionParam = apvts.getRawParameterValue ("division");
        depthParam    = apvts.getRawParameterValue ("depth");
        shapeParam    = apvts.getRawParameterValue ("shape");
        smoothParam   = apvts.getRawParameterValue ("smooth");
        phaseParam    = apvts.getRawParameterValue ("phase");

        factoryPresets = {
            { "Slow Trem",   { { "mode", 0.0f }, { "rate", 3.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "depth", 0.5f }, { "shape", 0.0f }, { "smooth", 0.1f },  { "phase", 0.0f } } },
            { "Choppy 1/8",  { { "mode", 0.0f }, { "rate", 8.0f }, { "sync", 1.0f }, { "division", 6.0f }, { "depth", 1.0f }, { "shape", 3.0f }, { "smooth", 0.08f }, { "phase", 0.0f } } },
            { "Stereo Trem", { { "mode", 0.0f }, { "rate", 4.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "depth", 0.7f }, { "shape", 0.0f }, { "smooth", 0.15f }, { "phase", 0.5f } } },
            { "Auto-pan",    { { "mode", 1.0f }, { "rate", 1.5f }, { "sync", 0.0f }, { "division", 3.0f }, { "depth", 0.8f }, { "shape", 0.0f }, { "smooth", 0.2f },  { "phase", 0.0f } } },
            { "Helicopter",  { { "mode", 1.0f }, { "rate", 6.0f }, { "sync", 1.0f }, { "division", 8.0f }, { "depth", 1.0f }, { "shape", 3.0f }, { "smooth", 0.05f }, { "phase", 0.0f } } },
            { "Init",        { { "mode", 0.0f }, { "rate", 4.0f },  { "sync", 0.0f }, { "division", 6.0f }, { "depth", 0.5f }, { "shape", 0.0f }, { "smooth", 0.1f },  { "phase", 0.0f } } },
            // -- Tremolo --
            { "Vintage Amp", { { "mode", 0.0f }, { "rate", 5.5f },  { "sync", 0.0f }, { "division", 6.0f }, { "depth", 0.4f }, { "shape", 0.0f }, { "smooth", 0.2f },  { "phase", 0.0f } } },
            { "Surf",        { { "mode", 0.0f }, { "rate", 6.5f },  { "sync", 0.0f }, { "division", 6.0f }, { "depth", 0.75f },{ "shape", 0.0f }, { "smooth", 0.12f }, { "phase", 0.0f } } },
            { "Sixteenth Stutter", { { "mode", 0.0f }, { "rate", 8.0f }, { "sync", 1.0f }, { "division", 8.0f }, { "depth", 1.0f }, { "shape", 3.0f }, { "smooth", 0.03f }, { "phase", 0.0f } } },
            { "Pad Pulse",   { { "mode", 0.0f }, { "rate", 1.0f },  { "sync", 0.0f }, { "division", 3.0f }, { "depth", 0.35f },{ "shape", 0.0f }, { "smooth", 0.3f },  { "phase", 0.0f } } },
            { "Sawtooth Fade", { { "mode", 0.0f }, { "rate", 4.0f }, { "sync", 1.0f }, { "division", 6.0f }, { "depth", 0.85f },{ "shape", 2.0f }, { "smooth", 0.1f },  { "phase", 0.0f } } },
            // -- Auto-pan --
            { "Slow Pan",    { { "mode", 1.0f }, { "rate", 0.5f },  { "sync", 0.0f }, { "division", 3.0f }, { "depth", 0.6f }, { "shape", 0.0f }, { "smooth", 0.25f }, { "phase", 0.0f } } },
            { "Quarter Pan", { { "mode", 1.0f }, { "rate", 2.0f },  { "sync", 1.0f }, { "division", 3.0f }, { "depth", 0.9f }, { "shape", 0.0f }, { "smooth", 0.15f }, { "phase", 0.0f } } },
            { "Ping Pan",    { { "mode", 1.0f }, { "rate", 4.0f },  { "sync", 1.0f }, { "division", 6.0f }, { "depth", 1.0f }, { "shape", 3.0f }, { "smooth", 0.08f }, { "phase", 0.5f } } },
        };
    }

    juce::AudioProcessorEditor* TremoloProcessor::createEditor() { return new TremoloEditor (*this); }

    void TremoloProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        lfoPhase = 0.0;
        modSm[0] = modSm[1] = 0.0f;
    }

    void TremoloProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        const bool  autoPan  = modeParam->load() > 0.5f;
        const float depth    = depthParam->load();
        const auto  shape    = (dsp::LfoShape) juce::jlimit (0, 4, (int) shapeParam->load());
        const float phaseOff = phaseParam->load();

        // Rate: free (Hz) or locked to the host tempo. Synced and with the
        // song playing, the phase comes from the song position too (cycles
        // counted from beat 0, like Duck), so the dips fall in the same place
        // in every bar wherever playback starts or loops. Phase stays the
        // right channel's offset from the left.
        float rate = rateParam->load();
        if (syncParam->load() > 0.5f)
        {
            double bpm = 120.0;
            const float beats = juce::jmax (0.01f, beatsForDivision ((int) divisionParam->load()));
            if (auto* ph = getPlayHead())
                if (auto pos = ph->getPosition())
                {
                    if (auto b = pos->getBpm())
                        bpm = *b;
                    if (const auto ppq = pos->getPpqPosition(); ppq && pos->getIsPlaying()
                        && std::isfinite (*ppq) && std::abs (*ppq) < 1.0e9)
                        lfoPhase = *ppq / (double) beats;
                }
            rate = (float) (bpm / 60.0) / beats;
        }
        uiRateHz.store (rate, std::memory_order_relaxed);

        // Smoothing: map 0..1 to a 0..30 ms one-pole on the modulation.
        const float smMs = smoothParam->load() * 30.0f;
        const float smCoef = smMs > 0.01f ? std::exp (-1.0f / (smMs * 0.001f * (float) sr)) : 0.0f;

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        const double phaseInc = (double) rate / sr;
        float shownGain[2] = { uiGainL.load (std::memory_order_relaxed),      // for the display only
                               uiGainR.load (std::memory_order_relaxed) };

        for (int n = 0; n < numSamples; ++n)
        {
            if (autoPan && numChannels >= 2)
            {
                const float bip = dsp::lfoValueBipolar (shape, lfoPhase);
                modSm[0] = bip + smCoef * (modSm[0] - bip);
                const float pan   = modSm[0] * depth;                   // -1..1
                const float angle = (pan + 1.0f) * juce::MathConstants<float>::halfPi * 0.5f;
                shownGain[0] = std::cos (angle);
                shownGain[1] = std::sin (angle);
                buffer.setSample (0, n, buffer.getSample (0, n) * shownGain[0]);
                buffer.setSample (1, n, buffer.getSample (1, n) * shownGain[1]);
            }
            else
            {
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const double ph = lfoPhase + (ch == 1 ? phaseOff : 0.0f);
                    const float bip = dsp::lfoValueBipolar (shape, ph);
                    modSm[ch] = bip + smCoef * (modSm[ch] - bip);
                    const float uni  = modSm[ch] * 0.5f + 0.5f;          // 0..1
                    const float gain = 1.0f - depth + depth * uni;       // [1-depth, 1]
                    buffer.setSample (ch, n, buffer.getSample (ch, n) * gain);
                    if (ch < 2) shownGain[ch] = gain;
                }
                if (numChannels == 1) shownGain[1] = shownGain[0];
            }

            lfoPhase += phaseInc;
            if (lfoPhase >= 1.0e7) lfoPhase -= 1.0e7;
        }

        uiLfoPhase.store ((float) (lfoPhase - std::floor (lfoPhase)), std::memory_order_relaxed);
        uiGainL.store (shownGain[0], std::memory_order_relaxed);
        uiGainR.store (shownGain[1], std::memory_order_relaxed);
    }
}

// Tests link several plug-ins into one binary, which can hold only one entry point.
#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::TremoloProcessor();
}
#endif
