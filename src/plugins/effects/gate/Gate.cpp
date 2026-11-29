#include "Gate.h"
#include "GateEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout GateProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "threshold", 1 }, "Threshold",
                   NormalisableRange<float> (-80.0f, 0.0f, 0.1f), -40.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "range", 1 }, "Range",
                   NormalisableRange<float> (-80.0f, 0.0f, 0.1f), -80.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "ratio", 1 }, "Ratio",
                   NormalisableRange<float> (1.0f, 20.0f, 0.1f, 0.5f), 4.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "attack", 1 }, "Attack",
                   NormalisableRange<float> (0.05f, 50.0f, 0.01f, 0.4f), 1.0f));    // ms
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "hold", 1 }, "Hold",
                   NormalisableRange<float> (0.0f, 500.0f, 1.0f, 0.5f), 20.0f));    // ms
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "release", 1 }, "Release",
                   NormalisableRange<float> (5.0f, 2000.0f, 1.0f, 0.4f), 120.0f));  // ms
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "hyst", 1 }, "Hysteresis",
                   NormalisableRange<float> (0.0f, 24.0f, 0.1f), 3.0f));            // dB
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "scfreq", 1 }, "Key high-pass",
                   NormalisableRange<float> (20.0f, 2000.0f, 1.0f, 0.3f), 20.0f));  // sidechain HP
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "lookahead", 1 }, "Lookahead",
                   NormalisableRange<float> (0.0f, 5.0f, 0.01f), 0.0f));            // ms
        return l;
    }

    GateProcessor::GateProcessor()
        : PluginBase ("Dish Soap Gate", layout(), false, true)
    {
        threshParam    = apvts.getRawParameterValue ("threshold");
        rangeParam     = apvts.getRawParameterValue ("range");
        ratioParam     = apvts.getRawParameterValue ("ratio");
        attackParam    = apvts.getRawParameterValue ("attack");
        holdParam      = apvts.getRawParameterValue ("hold");
        releaseParam   = apvts.getRawParameterValue ("release");
        hystParam      = apvts.getRawParameterValue ("hyst");
        scFreqParam    = apvts.getRawParameterValue ("scfreq");
        lookaheadParam = apvts.getRawParameterValue ("lookahead");

        factoryPresets = {
            { "Drum Tighten", { { "threshold", -36.0f }, { "range", -40.0f }, { "ratio", 6.0f },  { "attack", 0.3f }, { "hold", 30.0f },  { "release", 90.0f },  { "hyst", 4.0f }, { "scfreq", 20.0f },  { "lookahead", 1.5f } } },
            { "Vocal Bleed",  { { "threshold", -45.0f }, { "range", -24.0f }, { "ratio", 3.0f },  { "attack", 3.0f }, { "hold", 60.0f },  { "release", 250.0f }, { "hyst", 6.0f }, { "scfreq", 120.0f }, { "lookahead", 0.0f } } },
            { "Hard Gate",    { { "threshold", -30.0f }, { "range", -80.0f }, { "ratio", 20.0f }, { "attack", 0.1f }, { "hold", 10.0f },  { "release", 50.0f },  { "hyst", 6.0f }, { "scfreq", 20.0f },  { "lookahead", 2.0f } } },
            { "Tom Tame",     { { "threshold", -34.0f }, { "range", -30.0f }, { "ratio", 8.0f },  { "attack", 0.5f }, { "hold", 80.0f },  { "release", 180.0f }, { "hyst", 5.0f }, { "scfreq", 90.0f },  { "lookahead", 1.0f } } },
            { "Subtle Expand",{ { "threshold", -50.0f }, { "range", -12.0f }, { "ratio", 2.0f },  { "attack", 5.0f }, { "hold", 40.0f },  { "release", 400.0f }, { "hyst", 3.0f }, { "scfreq", 20.0f },  { "lookahead", 0.0f } } },
            { "Init",         { { "threshold", -40.0f }, { "range", -30.0f }, { "ratio", 4.0f },  { "attack", 1.0f }, { "hold", 30.0f },  { "release", 150.0f }, { "hyst", 4.0f }, { "scfreq", 20.0f },  { "lookahead", 0.0f } } },
            // -- Drums --
            { "Kick Isolate", { { "threshold", -28.0f }, { "range", -45.0f }, { "ratio", 10.0f }, { "attack", 0.2f }, { "hold", 40.0f },  { "release", 120.0f }, { "hyst", 5.0f }, { "scfreq", 150.0f }, { "lookahead", 2.0f } } },
            { "Snare Gate",   { { "threshold", -32.0f }, { "range", -50.0f }, { "ratio", 12.0f }, { "attack", 0.2f }, { "hold", 25.0f },  { "release", 80.0f },  { "hyst", 5.0f }, { "scfreq", 200.0f }, { "lookahead", 2.0f } } },
            { "Hat Chop",     { { "threshold", -38.0f }, { "range", -35.0f }, { "ratio", 8.0f },  { "attack", 0.1f }, { "hold", 8.0f },   { "release", 40.0f },  { "hyst", 3.0f }, { "scfreq", 800.0f }, { "lookahead", 1.0f } } },
            { "Gated Room",   { { "threshold", -26.0f }, { "range", -60.0f }, { "ratio", 20.0f }, { "attack", 0.1f }, { "hold", 120.0f }, { "release", 20.0f },  { "hyst", 8.0f }, { "scfreq", 20.0f },  { "lookahead", 2.0f } } },
            // -- Other sources --
            { "Guitar Hum",   { { "threshold", -52.0f }, { "range", -25.0f }, { "ratio", 4.0f },  { "attack", 2.0f }, { "hold", 50.0f },  { "release", 300.0f }, { "hyst", 6.0f }, { "scfreq", 20.0f },  { "lookahead", 0.0f } } },
            { "Amp Noise",    { { "threshold", -55.0f }, { "range", -20.0f }, { "ratio", 3.0f },  { "attack", 4.0f }, { "hold", 80.0f },  { "release", 500.0f }, { "hyst", 8.0f }, { "scfreq", 20.0f },  { "lookahead", 0.0f } } },
            { "Dialogue Duck",{ { "threshold", -48.0f }, { "range", -18.0f }, { "ratio", 2.5f },  { "attack", 6.0f }, { "hold", 100.0f }, { "release", 350.0f }, { "hyst", 5.0f }, { "scfreq", 100.0f }, { "lookahead", 0.0f } } },
        };
    }

    juce::AudioProcessorEditor* GateProcessor::createEditor() { return new GateEditor (*this); }

    void GateProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        maxLA = (int) std::ceil (0.005 * sr);          // 5 ms max lookahead → constant latency
        for (auto& d : dl) { d.prepare (maxLA + 4); d.reset(); }
        for (auto& d : scDl) { d.prepare (maxLA + 4); d.reset(); }
        for (auto& f : scHP) f.reset();
        detEnv.prepare (sampleRate);
        detEnv.setTimes (0.2f, 5.0f);                  // fast, fixed detection ballistics
        detEnv.reset();
        lastScFreq = -1.0f;
        open = false; holdCtr = 0; gainEnv = 1.0f;

        hopSize = juce::jmax (1, (int) (sampleRate * 0.008));
        hopCounter = 0; hopLevel = -100.0f; hopGr = 0.0f; hopIn = hopOut = 0.0f;
        for (auto& v : levelHist) v.store (-90.0f, std::memory_order_relaxed);
        for (auto& v : grHist)    v.store (0.0f,   std::memory_order_relaxed);
        for (auto& v : inHist)    v.store (0.0f,   std::memory_order_relaxed);
        for (auto& v : outHist)   v.store (0.0f,   std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);

        setLatencySamples (maxLA);                     // constant — host PDC compensates
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    void GateProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void GateProcessor::processWetBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        const float thresh = threshParam->load();
        const float range  = rangeParam->load();
        const float ratio  = ratioParam->load();
        const float hyst   = hystParam->load();
        const float openThresh  = thresh;
        const float closeThresh = thresh - hyst;
        const int   holdSamples = (int) (holdParam->load() * 0.001f * sr);

        // Gain-ramp coefficients (open = attack, close = release).
        const float attMs = juce::jmax (0.01f, attackParam->load());
        const float relMs = juce::jmax (0.01f, releaseParam->load());
        const float attackCoef  = std::exp (-1.0f / (attMs * 0.001f * (float) sr));
        const float releaseCoef = std::exp (-1.0f / (relMs * 0.001f * (float) sr));

        const float scFreq = scFreqParam->load();
        if (std::abs (scFreq - lastScFreq) > 0.5f)
        {
            for (auto& f : scHP) f.makeHighpass (sr, scFreq, 0.707f);
            lastScFreq = scFreq;
        }

        const int LA = juce::jlimit (0, maxLA, (int) std::round (lookaheadParam->load() * 0.001f * sr));
        const float detTap = (float) (maxLA - LA);     // detect ahead of the output tap

        auto main = getBusBuffer (buffer, false, 0);
        auto side = getBusCount (true) > 1 ? getBusBuffer (buffer, true, 1)
                                           : juce::AudioBuffer<float>();
        const bool external = side.getNumChannels() > 0;
        const int numSamples  = main.getNumSamples();
        const int numChannels = juce::jmin (main.getNumChannels(), 2);
        uiExternalKey.store (external ? 1.0f : 0.0f, std::memory_order_relaxed);

        for (int n = 0; n < numSamples; ++n)
        {
            float detPeak = 0.0f;
            float outSamp[2] = { 0.0f, 0.0f };
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const auto i = (size_t) ch;
                dl[i].write (main.getSample (ch, n));
                outSamp[ch] = dl[i].read ((float) maxLA);          // delayed output
                float detectorSample = dl[i].read (detTap);
                if (external)
                {
                    const int keyCh = juce::jmin (ch, side.getNumChannels() - 1);
                    scDl[i].write (side.getSample (keyCh, n));
                    detectorSample = scDl[i].read (detTap);
                }
                const float det = scHP[i].process (detectorSample);   // earlier tap = lookahead
                detPeak = juce::jmax (detPeak, std::abs (det));
            }

            const float level   = detEnv.process (detPeak);
            const float levelDb = juce::Decibels::gainToDecibels (level, -100.0f);

            // Hysteresis + hold state machine.
            if (! open)
            {
                if (levelDb > openThresh) { open = true; holdCtr = holdSamples; }
            }
            else
            {
                if (levelDb > closeThresh)      holdCtr = holdSamples;   // refresh while loud
                else if (holdCtr > 0)           --holdCtr;               // hold the tail
                else                            open = false;
            }

            // Target gain: fully open, or the expander attenuation (floored at range).
            float target;
            if (open) target = 1.0f;
            else
            {
                const float grDb = dsp::expanderGainDb (levelDb, closeThresh, ratio, range);
                target = juce::Decibels::decibelsToGain (grDb);
            }

            const float coef = (target < gainEnv) ? releaseCoef : attackCoef;
            gainEnv = target + (gainEnv - target) * coef;

            // The same sound before and after the gate's gain, for the display.
            float inPeak = 0.0f, outPeak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float o = outSamp[ch] * gainEnv;
                main.setSample (ch, n, o);
                inPeak  = juce::jmax (inPeak, std::abs (outSamp[ch]));
                outPeak = juce::jmax (outPeak, std::abs (o));
            }

            // Scope.
            const float grMag = -juce::Decibels::gainToDecibels (juce::jmax (gainEnv, 1.0e-5f), -90.0f);
            hopLevel = juce::jmax (hopLevel, levelDb);
            hopGr    = juce::jmax (hopGr, grMag);
            hopIn    = juce::jmax (hopIn, inPeak);
            hopOut   = juce::jmax (hopOut, outPeak);
            if (++hopCounter >= hopSize)
            {
                const int w = scopeWrite.load (std::memory_order_relaxed);
                levelHist[(size_t) w].store (hopLevel, std::memory_order_relaxed);
                grHist   [(size_t) w].store (hopGr,    std::memory_order_relaxed);
                inHist   [(size_t) w].store (hopIn,    std::memory_order_relaxed);
                outHist  [(size_t) w].store (hopOut,   std::memory_order_relaxed);
                scopeWrite.store ((w + 1) % scopeN, std::memory_order_relaxed);
                uiLevelDb.store (hopLevel, std::memory_order_relaxed);
                uiGrDb.store    (hopGr,    std::memory_order_relaxed);
                hopLevel = -100.0f; hopGr = 0.0f; hopIn = hopOut = 0.0f; hopCounter = 0;
            }
            uiOpen.store (open ? 1.0f : 0.0f, std::memory_order_relaxed);
        }
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::GateProcessor();
}
#endif
