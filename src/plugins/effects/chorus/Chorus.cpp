#include "Chorus.h"
#include "ChorusEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    // Per-mode centre delay + modulation swing (ms).
    static void modeRange (int mode, float& baseMs, float& swingMs)
    {
        switch (mode)
        {
            case 1:  baseMs = 2.0f;  swingMs = 3.5f; break;   // flanger — short
            case 2:  baseMs = 7.0f;  swingMs = 6.0f; break;   // vibrato
            default: baseMs = 11.0f; swingMs = 7.0f; break;   // chorus
        }
    }

    APVTS::ParameterLayout ChorusProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "rate", 1 }, "Rate",
                   NormalisableRange<float> (0.05f, 8.0f, 0.01f, 0.4f), 0.8f));   // Hz
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "depth", 1 }, "Depth",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.35f));
        l.add (std::make_unique<AudioParameterInt> (
                   ParameterID { "voices", 1 }, "Voices", 1, 4, 3));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "width", 1 }, "Width",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "tone", 1 }, "Tone",
                   NormalisableRange<float> (800.0f, 18000.0f, 1.0f, 0.4f), 8000.0f));   // wet LP
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "feedback", 1 }, "Feedback",
                   NormalisableRange<float> (-0.95f, 0.95f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.4f));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "mode", 1 }, "Mode", StringArray { "Chorus", "Flanger", "Vibrato" }, 0));
        return l;
    }

    ChorusProcessor::ChorusProcessor()
        : PluginBase ("Dish Soap Chorus", layout(), false)
    {
        rateParam   = apvts.getRawParameterValue ("rate");
        depthParam  = apvts.getRawParameterValue ("depth");
        voicesParam = apvts.getRawParameterValue ("voices");
        widthParam  = apvts.getRawParameterValue ("width");
        toneParam   = apvts.getRawParameterValue ("tone");
        fbParam     = apvts.getRawParameterValue ("feedback");
        mixParam    = apvts.getRawParameterValue ("mix");
        modeParam   = apvts.getRawParameterValue ("mode");

        factoryPresets = {
            { "Lush Ensemble", { { "rate", 0.5f }, { "depth", 0.45f }, { "voices", 4.0f }, { "width", 0.7f }, { "tone", 7000.0f },  { "feedback", 0.0f },  { "mix", 0.45f }, { "mode", 0.0f } } },
            { "Subtle Widen",  { { "rate", 0.35f },{ "depth", 0.20f }, { "voices", 2.0f }, { "width", 0.6f }, { "tone", 10000.0f }, { "feedback", 0.0f },  { "mix", 0.30f }, { "mode", 0.0f } } },
            { "Jet Flanger",   { { "rate", 0.25f },{ "depth", 0.70f }, { "voices", 1.0f }, { "width", 0.5f }, { "tone", 12000.0f }, { "feedback", 0.75f }, { "mix", 0.50f }, { "mode", 1.0f } } },
            { "Deep Vibrato",  { { "rate", 5.0f }, { "depth", 0.40f }, { "voices", 1.0f }, { "width", 0.0f }, { "tone", 9000.0f },  { "feedback", 0.0f },  { "mix", 1.0f },  { "mode", 2.0f } } },
            { "Wide Vox",      { { "rate", 1.0f }, { "depth", 0.30f }, { "voices", 3.0f }, { "width", 0.8f }, { "tone", 8000.0f },  { "feedback", 0.1f },  { "mix", 0.35f }, { "mode", 0.0f } } },
            { "Init",          { { "rate", 0.5f }, { "depth", 0.30f }, { "voices", 2.0f }, { "width", 0.5f }, { "tone", 9000.0f },  { "feedback", 0.0f },  { "mix", 0.30f }, { "mode", 0.0f } } },
            // -- Chorus --
            { "80s Clean",     { { "rate", 0.8f }, { "depth", 0.35f }, { "voices", 2.0f }, { "width", 0.9f }, { "tone", 11000.0f }, { "feedback", 0.0f },  { "mix", 0.40f }, { "mode", 0.0f } } },
            { "Guitar Sparkle",{ { "rate", 1.4f }, { "depth", 0.25f }, { "voices", 3.0f }, { "width", 0.7f }, { "tone", 12000.0f }, { "feedback", 0.05f }, { "mix", 0.35f }, { "mode", 0.0f } } },
            { "Warm Doubler",  { { "rate", 0.2f }, { "depth", 0.15f }, { "voices", 2.0f }, { "width", 0.4f }, { "tone", 6000.0f },  { "feedback", 0.0f },  { "mix", 0.50f }, { "mode", 0.0f } } },
            { "Synth Thicken", { { "rate", 0.6f }, { "depth", 0.55f }, { "voices", 4.0f }, { "width", 1.0f }, { "tone", 9000.0f },  { "feedback", 0.15f }, { "mix", 0.50f }, { "mode", 0.0f } } },
            // -- Flanger --
            { "Soft Flange",   { { "rate", 0.4f }, { "depth", 0.40f }, { "voices", 1.0f }, { "width", 0.4f }, { "tone", 10000.0f }, { "feedback", 0.35f }, { "mix", 0.40f }, { "mode", 1.0f } } },
            { "Metal Flange",  { { "rate", 0.1f }, { "depth", 0.85f }, { "voices", 1.0f }, { "width", 0.3f }, { "tone", 14000.0f }, { "feedback", 0.9f },  { "mix", 0.50f }, { "mode", 1.0f } } },
            // -- Vibrato --
            { "Subtle Vib",    { { "rate", 4.0f }, { "depth", 0.12f }, { "voices", 1.0f }, { "width", 0.0f }, { "tone", 11000.0f }, { "feedback", 0.0f },  { "mix", 1.0f },  { "mode", 2.0f } } },
            { "Seasick",       { { "rate", 1.2f }, { "depth", 0.75f }, { "voices", 1.0f }, { "width", 0.0f }, { "tone", 7000.0f },  { "feedback", 0.0f },  { "mix", 1.0f },  { "mode", 2.0f } } },
        };
    }

    juce::AudioProcessorEditor* ChorusProcessor::createEditor() { return new ChorusEditor (*this); }

    void ChorusProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        const int maxDelay = (int) ((maxSpanMs + 2.0f) * 0.001f * sr) + 4;
        for (auto& d : delays) { d.prepare (maxDelay); d.reset(); }
        for (auto& f : toneLp) f.reset();
        lastTone = -1.0f;
        lfoPhase = 0.0;
        mixSmooth.reset (sampleRate, 0.02);
        fbSmooth.reset (sampleRate, 0.02);
        depthSmooth.reset (sampleRate, 0.02);
    }

    void ChorusProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;

        const float rate   = rateParam->load();
        const int   voices = juce::jlimit (1, 4, (int) std::round (voicesParam->load()));
        const float width  = widthParam->load();
        const int   mode   = (int) modeParam->load();
        depthSmooth.setTargetValue (depthParam->load());
        mixSmooth.setTargetValue ((mode == 2) ? 1.0f : mixParam->load());   // vibrato = fully wet
        fbSmooth.setTargetValue (fbParam->load());

        const float tone = toneParam->load();
        if (std::abs (tone - lastTone) > 0.5f)
        {
            for (auto& f : toneLp) f.makeLowpass (sr, tone, 0.707f);
            lastTone = tone;
        }

        float baseMs, swingMs; modeRange (mode, baseMs, swingMs);
        // The right channel's voices sit between the left's: at full width,
        // halfway between. (Half a cycle for every voice count put the right
        // voices exactly on the left ones with 2 or 4 voices, which cancelled
        // the width.)
        const float invVoices  = 1.0f / (float) voices;
        const float widthPhase = width * 0.5f * invVoices;
        const double phaseInc  = (double) rate / sr;

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (buffer.getNumChannels(), 2);

        for (int n = 0; n < numSamples; ++n)
        {
            const float mix   = mixSmooth.getNextValue();
            const float fb    = fbSmooth.getNextValue();
            const float depth = depthSmooth.getNextValue();

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float chOff = (ch == 1) ? widthPhase : 0.0f;
                float wetSum = 0.0f;
                for (int v = 0; v < voices; ++v)
                {
                    const double ph = lfoPhase + chOff + (double) v * invVoices;
                    const float modv = dsp::lfoValueBipolar (dsp::LfoShape::sine, ph);
                    const float dms  = baseMs + modv * depth * swingMs;
                    wetSum += delays[ch].readCubic (dms * 0.001f * (float) sr);   // cubic: smooth under LFO modulation
                }
                float wet = wetSum * invVoices;
                wet = toneLp[ch].process (wet);                    // BBD-style warmth

                const float in = buffer.getSample (ch, n);
                delays[ch].write (in + wet * fb);
                buffer.setSample (ch, n, in * (1.0f - mix) + wet * mix);
            }

            lfoPhase += phaseInc;
            if (lfoPhase >= 1.0e7) lfoPhase -= 1.0e7;
        }

        uiLfoPhase.store ((float) (lfoPhase - std::floor (lfoPhase)), std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ChorusProcessor();
}
#endif
