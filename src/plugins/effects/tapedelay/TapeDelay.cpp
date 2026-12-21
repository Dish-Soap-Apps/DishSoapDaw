#include "TapeDelay.h"
#include "TapeDelayEditor.h"
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout TapeDelayProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "time", 1 }, "Time",
                   NormalisableRange<float> (20.0f, 1500.0f, 1.0f, 0.4f), 300.0f));   // ms
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "sync", 1 }, "Sync", false));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "division", 1 }, "Division",
                   StringArray { "1/1", "1/2", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16", "1/16T" }, 6));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "feedback", 1 }, "Feedback",
                   NormalisableRange<float> (0.0f, 0.95f, 0.001f), 0.45f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "tone", 1 }, "Tone",
                   NormalisableRange<float> (1000.0f, 16000.0f, 1.0f, 0.4f), 4500.0f));   // lowpass Hz
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "wow", 1 }, "Wow",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "flutter", 1 }, "Flutter",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.2f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "drive", 1 }, "Drive",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "age", 1 }, "Hiss",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.1f));    // hiss
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "heads", 1 }, "Heads", StringArray { "1", "2", "3" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.35f));
        return l;
    }

    TapeDelayProcessor::TapeDelayProcessor()
        : PluginBase ("Dish Soap Tape Delay", layout(), false)
    {
        timeParam     = apvts.getRawParameterValue ("time");
        syncParam     = apvts.getRawParameterValue ("sync");
        divisionParam = apvts.getRawParameterValue ("division");
        fbParam       = apvts.getRawParameterValue ("feedback");
        toneParam     = apvts.getRawParameterValue ("tone");
        wowParam      = apvts.getRawParameterValue ("wow");
        flutterParam  = apvts.getRawParameterValue ("flutter");
        driveParam    = apvts.getRawParameterValue ("drive");
        ageParam      = apvts.getRawParameterValue ("age");
        headsParam    = apvts.getRawParameterValue ("heads");
        mixParam      = apvts.getRawParameterValue ("mix");

        factoryPresets = {
            { "Vintage",   { { "time", 280.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.5f }, { "tone", 3500.0f }, { "wow", 0.4f }, { "flutter", 0.3f }, { "drive", 0.4f }, { "age", 0.2f },  { "heads", 0.0f }, { "mix", 0.35f } } },
            { "Space Echo",{ { "time", 360.0f }, { "sync", 1.0f }, { "division", 3.0f }, { "feedback", 0.6f }, { "tone", 4000.0f }, { "wow", 0.35f }, { "flutter", 0.4f }, { "drive", 0.5f }, { "age", 0.25f }, { "heads", 2.0f }, { "mix", 0.4f } } },
            { "Dub",       { { "time", 500.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.8f }, { "tone", 2500.0f }, { "wow", 0.5f }, { "flutter", 0.4f }, { "drive", 0.6f }, { "age", 0.3f },  { "heads", 0.0f }, { "mix", 0.5f } } },
            { "Slap",      { { "time", 90.0f },  { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.15f }, { "tone", 6000.0f }, { "wow", 0.15f }, { "flutter", 0.2f }, { "drive", 0.25f }, { "age", 0.05f }, { "heads", 0.0f }, { "mix", 0.3f } } },
            { "Ambient",   { { "time", 650.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.72f }, { "tone", 5000.0f }, { "wow", 0.5f }, { "flutter", 0.5f }, { "drive", 0.35f }, { "age", 0.2f },  { "heads", 1.0f }, { "mix", 0.45f } } },
            { "Init",      { { "time", 300.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.35f }, { "tone", 5000.0f }, { "wow", 0.2f },  { "flutter", 0.2f },  { "drive", 0.25f }, { "age", 0.1f },  { "heads", 0.0f }, { "mix", 0.3f } } },
            // -- Clean-ish tape --
            { "Fresh Tape",{ { "time", 320.0f }, { "sync", 1.0f }, { "division", 6.0f }, { "feedback", 0.4f },  { "tone", 7000.0f }, { "wow", 0.1f },  { "flutter", 0.1f },  { "drive", 0.2f },  { "age", 0.0f },  { "heads", 0.0f }, { "mix", 0.32f } } },
            { "Vocal Tape",{ { "time", 380.0f }, { "sync", 1.0f }, { "division", 6.0f }, { "feedback", 0.32f }, { "tone", 5500.0f }, { "wow", 0.25f }, { "flutter", 0.2f },  { "drive", 0.3f },  { "age", 0.15f }, { "heads", 0.0f }, { "mix", 0.28f } } },
            // -- Worn --
            { "Warped Reel",{ { "time", 450.0f },{ "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.6f },  { "tone", 3000.0f }, { "wow", 0.85f }, { "flutter", 0.7f },  { "drive", 0.5f },  { "age", 0.6f },  { "heads", 0.0f }, { "mix", 0.4f } } },
            { "Dying Tape",{ { "time", 520.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.75f }, { "tone", 1800.0f }, { "wow", 0.7f },  { "flutter", 0.85f }, { "drive", 0.7f },  { "age", 0.9f },  { "heads", 0.0f }, { "mix", 0.5f } } },
            // -- Multi-head --
            { "Two Head",  { { "time", 300.0f }, { "sync", 1.0f }, { "division", 6.0f }, { "feedback", 0.5f },  { "tone", 4500.0f }, { "wow", 0.3f },  { "flutter", 0.3f },  { "drive", 0.4f },  { "age", 0.2f },  { "heads", 1.0f }, { "mix", 0.38f } } },
            { "Cascade",   { { "time", 400.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.68f }, { "tone", 4000.0f }, { "wow", 0.4f },  { "flutter", 0.35f }, { "drive", 0.5f },  { "age", 0.3f },  { "heads", 2.0f }, { "mix", 0.45f } } },
            { "Slap Warm", { { "time", 130.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.22f }, { "tone", 4200.0f }, { "wow", 0.3f },  { "flutter", 0.25f }, { "drive", 0.45f }, { "age", 0.35f }, { "heads", 0.0f }, { "mix", 0.33f } } },
        };
    }

    juce::AudioProcessorEditor* TapeDelayProcessor::createEditor() { return new TapeDelayEditor (*this); }

    void TapeDelayProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        feedbackTail.reset();
        rng.setSeed (0x54617065);      // the same hiss every time, so an export matches playback
        wowPhase = flutPhase = 0.0;
        const int maxDelay = (int) (1.6 * sr) + 4;
        for (auto& d : delays) { d.prepare (maxDelay); d.reset(); }
        for (auto& t : tone)   t.reset();
        for (auto& saturation : tapeSaturation) saturation.reset();
        lastTone = -1.0f;
        hissLp[0] = hissLp[1] = 0.0f;
        tapeActivity[0] = tapeActivity[1] = 0.0f;
        hissK = 1.0f - std::exp (-2.0f * juce::MathConstants<float>::pi * 6000.0f / (float) sr);
        mixSmooth.reset  (sampleRate, 0.02); mixSmooth.setCurrentAndTargetValue  (mixParam->load());
        fbSmooth.reset   (sampleRate, 0.02); fbSmooth.setCurrentAndTargetValue   (fbParam->load());
        timeSmooth.reset (sampleRate, 0.05);
        timeSmooth.setCurrentAndTargetValue (juce::jlimit (5.0f, 1500.0f, timeParam->load()) * 0.001f * (float) sr);
    }

    void TapeDelayProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;
        feedbackTail.observe (1.508, fbParam->load());

        float timeMs = timeParam->load();
        if (syncParam->load() > 0.5f)
        {
            double bpm = 120.0;
            if (auto* ph = getPlayHead())
                if (auto pos = ph->getPosition())
                    if (auto b = pos->getBpm())
                        bpm = *b;
            timeMs = beatsForDivision ((int) divisionParam->load()) * (float) (60000.0 / juce::jmax (1.0, bpm));
        }
        timeMs = juce::jlimit (5.0f, 1500.0f, timeMs);
        uiTimeMs.store (timeMs, std::memory_order_relaxed);
        timeSmooth.setTargetValue (timeMs * 0.001f * (float) sr);

        mixSmooth.setTargetValue (mixParam->load());
        fbSmooth.setTargetValue (fbParam->load());

        const float toneHz  = toneParam->load();
        if (std::abs (toneHz - lastTone) > 1.0f)
        {
            for (auto& t : tone) t.makeLowpass (sr, toneHz, 0.707f);
            lastTone = toneHz;
        }

        const float wow     = wowParam->load();
        const float flutter = flutterParam->load();
        const float drive   = 1.0f + driveParam->load() * 3.0f;     // 1..4
        const float age     = ageParam->load();
        const int   heads   = juce::jlimit (1, 3, (int) headsParam->load() + 1);

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (buffer.getNumChannels(), 2);
        const double wowInc  = 0.6 / sr;     // slow wow
        const double flutInc = 7.0 / sr;     // fast flutter

        // Hiss is recorded with the signal, so it lasts as long as the signal
        // does on tape: full while there is input, then falling by the
        // feedback amount on every pass, like the echoes it rides on. Constant
        // hiss would sound under every silent stretch and keep an export's
        // automatic tail running to its limit.
        const float passSamples   = juce::jmax (1.0f, timeMs * 0.001f * (float) sr);
        const float perPass       = juce::jlimit (1.0e-4f, 0.99f, fbParam->load());
        const float activityDecay = std::exp (std::log (perPass) / passSamples);
        float shownWobbleMs = 0.0f;      // for the display only

        for (int n = 0; n < numSamples; ++n)
        {
            const float mix      = mixSmooth.getNextValue();
            const float fb       = fbSmooth.getNextValue();
            const float baseSamp = timeSmooth.getNextValue();

            const float wowMod  = dsp::lfoValueBipolar (dsp::LfoShape::sine, wowPhase);
            const float flutMod = dsp::lfoValueBipolar (dsp::LfoShape::sine, flutPhase);
            const float wobble  = (wowMod * wow * 0.006f + flutMod * flutter * 0.0018f) * (float) sr;
            const float readSamp = juce::jmax (1.0f, baseSamp + wobble);

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float in = buffer.getSample (ch, n);

                // Multi-head taps (last head = full time, also the feedback tap).
                float wet = 0.0f, fullTap = 0.0f;
                for (int hh = 1; hh <= heads; ++hh)
                {
                    const float tap = delays[(size_t) ch].readCubic (readSamp * (float) hh / (float) heads);   // cubic: wow/flutter-modulated read
                    wet += tap;
                    if (hh == heads) fullTap = tap;
                }
                wet /= (float) heads;

                // Record: tape saturation + tone-filtered feedback + a touch of
                // hiss, lowpassed ~6 kHz (real tape hiss is dark, not white).
                auto& activity = tapeActivity[(size_t) ch];
                activity = std::abs (in) > 1.0e-4f ? 1.0f
                         : (activity > 1.0e-5f ? activity * activityDecay : 0.0f);
                const float white = (rng.nextFloat() * 2.0f - 1.0f) * age * 0.02f * activity;
                hissLp[(size_t) ch] += hissK * (white - hissLp[(size_t) ch]);
                const float hiss = hissLp[(size_t) ch];
                const float feedbackInput = in + tone[(size_t) ch].process (fullTap) * fb;
                const float fbIn = tapeSaturation[(size_t) ch].process (
                    feedbackInput, drive, 1.0f / drive) + hiss;
                delays[(size_t) ch].write (fbIn);

                buffer.setSample (ch, n, in * (1.0f - mix) + wet * mix);
            }

            wowPhase  += wowInc;  if (wowPhase  >= 1.0e7) wowPhase  -= 1.0e7;
            flutPhase += flutInc; if (flutPhase >= 1.0e7) flutPhase -= 1.0e7;
            uiWobble.store (wobble / juce::jmax (1.0f, baseSamp * 0.02f), std::memory_order_relaxed);
            shownWobbleMs = wobble * 1000.0f / (float) sr;
        }

        uiWobbleMs.store (shownWobbleMs, std::memory_order_relaxed);
        uiTapeActivity.store (juce::jmax (tapeActivity[0], tapeActivity[1]), std::memory_order_relaxed);
        uiBlocks.store (uiBlocks.load (std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::TapeDelayProcessor();
}
#endif
