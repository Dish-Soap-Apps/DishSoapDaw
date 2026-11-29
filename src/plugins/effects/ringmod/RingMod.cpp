#include "RingMod.h"
#include "RingModEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    // Phase-difference all-pass coefficients (a2). The two chains stay ~90° apart
    // across the audio band, giving the analytic (I/Q) pair for the shifter.
    static const float kHilA[4] = { 0.6923877778065f, 0.9360654322959f, 0.9882295226860f, 0.9987488452737f };
    static const float kHilB[4] = { 0.4021921162426f, 0.8561710882420f, 0.9722909545651f, 0.9952884791278f };

    APVTS::ParameterLayout RingModProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "mode", 1 }, "Mode", StringArray { "Ring", "Shift Up", "Shift Down" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "freq", 1 }, "Frequency",
                   NormalisableRange<float> (1.0f, 4000.0f, 0.1f, 0.3f), 200.0f));   // Hz
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "shape", 1 }, "Shape", StringArray { "Sine", "Triangle", "Saw", "Square" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "lforate", 1 }, "LFO Rate",
                   NormalisableRange<float> (0.0f, 20.0f, 0.01f, 0.4f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "lfodepth", 1 }, "LFO Depth",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "spread", 1 }, "Spread",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "tone", 1 }, "Tone",
                   NormalisableRange<float> (500.0f, 18000.0f, 1.0f, 0.4f), 12000.0f));   // wet LP
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        return l;
    }

    RingModProcessor::RingModProcessor()
        : PluginBase ("Dish Soap Ring Mod", layout(), false)
    {
        modeParam     = apvts.getRawParameterValue ("mode");
        freqParam     = apvts.getRawParameterValue ("freq");
        shapeParam    = apvts.getRawParameterValue ("shape");
        lfoRateParam  = apvts.getRawParameterValue ("lforate");
        lfoDepthParam = apvts.getRawParameterValue ("lfodepth");
        spreadParam   = apvts.getRawParameterValue ("spread");
        toneParam     = apvts.getRawParameterValue ("tone");
        mixParam      = apvts.getRawParameterValue ("mix");

        factoryPresets = {
            { "Robot",      { { "mode", 0.0f }, { "freq", 250.0f },  { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.0f }, { "tone", 12000.0f }, { "mix", 1.0f } } },
            { "Bell",       { { "mode", 0.0f }, { "freq", 800.0f },  { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.2f }, { "tone", 14000.0f }, { "mix", 0.6f } } },
            { "Wobble",     { { "mode", 0.0f }, { "freq", 120.0f },  { "shape", 0.0f }, { "lforate", 3.0f }, { "lfodepth", 0.5f }, { "spread", 0.3f }, { "tone", 10000.0f }, { "mix", 0.8f } } },
            { "Shift Up",   { { "mode", 1.0f }, { "freq", 100.0f },  { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.0f }, { "tone", 16000.0f }, { "mix", 1.0f } } },
            { "Clang Down", { { "mode", 2.0f }, { "freq", 220.0f },  { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.3f }, { "tone", 9000.0f },  { "mix", 0.9f } } },
            { "Init",       { { "mode", 0.0f }, { "freq", 400.0f },  { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.0f }, { "tone", 12000.0f }, { "mix", 0.5f } } },
            // -- Subtle / musical --
            { "Shimmer",    { { "mode", 0.0f }, { "freq", 1200.0f }, { "shape", 0.0f }, { "lforate", 0.2f }, { "lfodepth", 0.15f }, { "spread", 0.4f }, { "tone", 15000.0f }, { "mix", 0.25f } } },
            { "Sub Growl",  { { "mode", 0.0f }, { "freq", 40.0f },   { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.0f }, { "tone", 8000.0f },  { "mix", 0.5f } } },
            { "Tremolo-ish",{ { "mode", 0.0f }, { "freq", 8.0f },    { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.2f }, { "tone", 14000.0f }, { "mix", 0.7f } } },
            // -- Aggressive --
            { "Square Buzz",{ { "mode", 0.0f }, { "freq", 300.0f },  { "shape", 3.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.0f }, { "tone", 10000.0f }, { "mix", 1.0f } } },
            { "Saw Metal",  { { "mode", 0.0f }, { "freq", 650.0f },  { "shape", 2.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.3f }, { "tone", 11000.0f }, { "mix", 0.9f } } },
            { "Alien Sweep",{ { "mode", 0.0f }, { "freq", 500.0f },  { "shape", 1.0f }, { "lforate", 0.5f }, { "lfodepth", 0.85f }, { "spread", 0.5f }, { "tone", 12000.0f }, { "mix", 1.0f } } },
            // -- Frequency shift --
            { "Slight Detune", { { "mode", 1.0f }, { "freq", 8.0f }, { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.2f }, { "tone", 16000.0f }, { "mix", 0.5f } } },
            { "Feedback Fix",  { { "mode", 2.0f }, { "freq", 5.0f }, { "shape", 0.0f }, { "lforate", 0.0f }, { "lfodepth", 0.0f }, { "spread", 0.0f }, { "tone", 16000.0f }, { "mix", 1.0f } } },
        };
    }

    juce::AudioProcessorEditor* RingModProcessor::createEditor() { return new RingModEditor (*this); }

    void RingModProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        carrierPhase = lfoPhase = 0.0;
        for (int ch = 0; ch < 2; ++ch)
        {
            hil[ch].reset();
            for (int s = 0; s < 4; ++s) { hil[ch].a[s].a2 = kHilA[s]; hil[ch].b[s].a2 = kHilB[s]; }
            toneLp[ch].reset();
        }
        lastTone = -1.0f;
        mixSmooth.reset (sampleRate, 0.02);
        for (auto& v : scopeIn)  v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : scopeOut) v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : scopeCarrier) v.store (0.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
    }

    void RingModProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;

        const int   mode  = (int) modeParam->load();
        const float freq  = freqParam->load();
        const auto  shape = (dsp::LfoShape) juce::jlimit (0, 4, (int) shapeParam->load());
        const float lfoRate  = lfoRateParam->load();
        const float lfoDepth = lfoDepthParam->load();
        const float spread   = spreadParam->load() * 0.5f;
        mixSmooth.setTargetValue (mixParam->load());

        const float tone = toneParam->load();
        if (std::abs (tone - lastTone) > 0.5f)
        {
            for (auto& f : toneLp) f.makeLowpass (sr, tone, 0.707f);
            lastTone = tone;
        }

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (buffer.getNumChannels(), 2);
        const double lfoInc   = (double) lfoRate / sr;
        constexpr double twoPi = 2.0 * 3.14159265358979323846;
        const float shiftSign = (mode == 2) ? 1.0f : -1.0f;   // up vs down sideband

        // Band-limited carrier for ring mode: at audio rates a naive saw/square
        // sprays aliasing across the spectrum, so round the discontinuities with
        // PolyBLEP (the same correction the synth oscillator uses). Sine and
        // triangle roll off fast enough to stay naive.
        auto blep = [] (float t, float dt) noexcept -> float
        {
            if (dt <= 0.0f)    return 0.0f;
            if (t < dt)        { const float x = t / dt;          return x + x - x * x - 1.0f; }
            if (t > 1.0f - dt) { const float x = (t - 1.0f) / dt; return x * x + x + x + 1.0f; }
            return 0.0f;
        };
        auto carrier = [&blep] (dsp::LfoShape sh, double ph, float dt) noexcept -> float
        {
            const float t = (float) (ph - std::floor (ph));
            if (sh == dsp::LfoShape::saw)
            {
                float v = 2.0f * t - 1.0f;
                v -= blep (t, dt);
                return v;
            }
            if (sh == dsp::LfoShape::square)
            {
                float v = t < 0.5f ? 1.0f : -1.0f;
                v += blep (t, dt);
                v -= blep (t + 0.5f < 1.0f ? t + 0.5f : t - 0.5f, dt);
                return v;
            }
            return dsp::lfoValueBipolar (sh, ph);
        };

        for (int n = 0; n < numSamples; ++n)
        {
            // Carrier frequency, optionally wobbled by the LFO.
            const float lfoBi = (lfoRate > 0.0f && lfoDepth > 0.0f)
                                  ? dsp::lfoValueBipolar (dsp::LfoShape::sine, lfoPhase) : 0.0f;
            const float fcInst = juce::jlimit (0.0f, (float) (sr * 0.49),
                                               freq + lfoBi * lfoDepth * freq);
            const double carrierInc = (double) fcInst / sr;

            const float mix = mixSmooth.getNextValue();

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const double cph = carrierPhase + (ch == 1 ? spread : 0.0);
                const float in = buffer.getSample (ch, n);
                float wet;
                float carrierNow;                                               // for the display only
                if (mode == 0)
                {
                    carrierNow = carrier (shape, cph, (float) carrierInc);
                    wet = in * carrierNow;                                      // ring (band-limited)
                }
                else
                {
                    float I, Q; hil[ch].process (in, I, Q);
                    const float c = (float) std::cos (cph * twoPi);
                    const float s = (float) std::sin (cph * twoPi);
                    wet = I * c + shiftSign * Q * s;                            // single-sideband shift
                    carrierNow = c;
                }
                wet = toneLp[ch].process (wet);
                const float outv = in * (1.0f - mix) + wet * mix;
                buffer.setSample (ch, n, outv);

                if (ch == 0)
                {
                    const int w = scopeWrite.load (std::memory_order_relaxed);
                    scopeIn [(size_t) w].store (in,   std::memory_order_relaxed);
                    scopeOut[(size_t) w].store (outv, std::memory_order_relaxed);
                    scopeCarrier[(size_t) w].store (carrierNow, std::memory_order_relaxed);
                    scopeWrite.store ((w + 1) % scopeN, std::memory_order_relaxed);
                }
            }

            carrierPhase += carrierInc; if (carrierPhase >= 1.0) carrierPhase -= 1.0;
            lfoPhase     += lfoInc;     if (lfoPhase >= 1.0e7) lfoPhase -= 1.0e7;
            uiFreqInst.store (fcInst, std::memory_order_relaxed);
        }

        uiCarrierPhase.store ((float) carrierPhase, std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::RingModProcessor();
}
#endif
