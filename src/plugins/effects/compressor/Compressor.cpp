#include "Compressor.h"
#include "CompressorEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout CompressorProcessor::layout()
    {
        using namespace juce;
        const auto unit = [] (const char* label) { return AudioParameterFloatAttributes().withLabel (label); };
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "threshold", 1 }, "Threshold",
                   NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -18.0f, unit ("dB")));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "ratio", 1 }, "Ratio",
                   NormalisableRange<float> (1.0f, 20.0f, 0.1f, 0.5f), 4.0f));   // a ratio, x:1
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "attack", 1 }, "Attack",
                   NormalisableRange<float> (0.1f, 100.0f, 0.1f, 0.4f), 10.0f, unit ("ms")));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "release", 1 }, "Release",
                   NormalisableRange<float> (10.0f, 1000.0f, 1.0f, 0.4f), 120.0f, unit ("ms")));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "knee", 1 }, "Knee",
                   NormalisableRange<float> (0.0f, 24.0f, 0.1f), 6.0f, unit ("dB")));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "makeup", 1 }, "Makeup",
                   NormalisableRange<float> (0.0f, 24.0f, 0.1f), 0.0f, unit ("dB")));
        // Detector high-pass: 20 Hz is "off" (below anything musical), so old
        // states and every existing factory preset restore unchanged.
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "scfreq", 1 }, "Ignore below",
                   NormalisableRange<float> (20.0f, 2000.0f, 1.0f, 0.3f), 20.0f, unit ("Hz")));
        // Appended after legacy parameters so existing automation indices and
        // saved projects restore bit-identically.
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "detector", 1 }, "Detector",
                   StringArray { "Peak", "RMS" }, 0));
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "auto_rel", 1 }, "Auto Release", false));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "mode", 1 }, "Character",
                   StringArray { "Clean VCA", "Opto", "FET", "Bus Glue" }, 0));
        return l;
    }

    CompressorProcessor::CompressorProcessor()
        : PluginBase ("Dish Soap Compressor", layout(), false, true)
    {
        threshParam  = apvts.getRawParameterValue ("threshold");
        ratioParam   = apvts.getRawParameterValue ("ratio");
        attackParam  = apvts.getRawParameterValue ("attack");
        releaseParam = apvts.getRawParameterValue ("release");
        kneeParam    = apvts.getRawParameterValue ("knee");
        makeupParam   = apvts.getRawParameterValue ("makeup");
        scFreqParam   = apvts.getRawParameterValue ("scfreq");
        mixParam      = apvts.getRawParameterValue ("mix");
        detectorParam = apvts.getRawParameterValue ("detector");
        autoRelParam  = apvts.getRawParameterValue ("auto_rel");
        modeParam     = apvts.getRawParameterValue ("mode");

        factoryPresets = {
            { "Init",             { { "threshold", -12.0f }, { "ratio", 2.0f },  { "attack", 20.0f }, { "release", 150.0f }, { "knee", 6.0f },  { "makeup", 0.0f } } },
            // ── Bus / glue ──
            { "Gentle Glue",      { { "threshold", -18.0f }, { "ratio", 2.0f },  { "attack", 25.0f }, { "release", 150.0f }, { "knee", 8.0f },  { "makeup", 2.0f } } },
            { "Mix Bus Glue",     { { "threshold", -14.0f }, { "ratio", 1.5f },  { "attack", 30.0f }, { "release", 250.0f }, { "knee", 10.0f }, { "makeup", 1.5f } } },
            { "Parallel Crush",   { { "threshold", -30.0f }, { "ratio", 10.0f }, { "attack", 2.0f },  { "release", 100.0f }, { "knee", 2.0f },  { "makeup", 8.0f } } },
            // ── Vocals ──
            { "Vocal",            { { "threshold", -20.0f }, { "ratio", 3.0f },  { "attack", 8.0f },  { "release", 120.0f }, { "knee", 6.0f },  { "makeup", 4.0f } } },
            { "Vocal Tight",      { { "threshold", -24.0f }, { "ratio", 4.0f },  { "attack", 3.0f },  { "release", 90.0f },  { "knee", 4.0f },  { "makeup", 6.0f } } },
            { "Vocal Transparent",{ { "threshold", -16.0f }, { "ratio", 2.0f },  { "attack", 15.0f }, { "release", 200.0f }, { "knee", 9.0f },  { "makeup", 2.5f } } },
            // ── Drums ──
            { "Drum Smash",       { { "threshold", -24.0f }, { "ratio", 8.0f },  { "attack", 1.0f },  { "release", 80.0f },  { "knee", 2.0f },  { "makeup", 6.0f } } },
            { "Drum Punch",       { { "threshold", -18.0f }, { "ratio", 4.0f },  { "attack", 30.0f }, { "release", 120.0f }, { "knee", 3.0f },  { "makeup", 4.0f } } },
            { "Snare Snap",       { { "threshold", -20.0f }, { "ratio", 6.0f },  { "attack", 12.0f }, { "release", 70.0f },  { "knee", 2.0f },  { "makeup", 5.0f } } },
            // ── Instruments / control ──
            { "Bass Control",     { { "threshold", -20.0f }, { "ratio", 4.0f },  { "attack", 10.0f }, { "release", 110.0f }, { "knee", 5.0f },  { "makeup", 4.0f } } },
            { "Acoustic Even",    { { "threshold", -17.0f }, { "ratio", 2.5f },  { "attack", 12.0f }, { "release", 180.0f }, { "knee", 7.0f },  { "makeup", 3.0f } } },
            { "Limiter-ish",      { { "threshold", -10.0f }, { "ratio", 20.0f }, { "attack", 0.5f },  { "release", 60.0f },  { "knee", 0.0f },  { "makeup", 3.0f } } },
            // ── Pro character / parallel presets ──
            { "Parallel Drums",   { { "threshold", -28.0f }, { "ratio", 8.0f },  { "attack", 3.0f },  { "release", 90.0f },  { "knee", 2.0f },  { "makeup", 8.0f }, { "mix", 0.40f }, { "mode", 2.0f }, { "auto_rel", 1.0f } } },
            { "Opto Vocal",       { { "threshold", -20.0f }, { "ratio", 3.0f },  { "attack", 15.0f }, { "release", 200.0f }, { "knee", 10.0f }, { "makeup", 3.5f }, { "mix", 1.0f },  { "detector", 1.0f }, { "mode", 1.0f }, { "auto_rel", 1.0f } } },
            { "FET Snare Smash",  { { "threshold", -22.0f }, { "ratio", 8.0f },  { "attack", 2.0f },  { "release", 70.0f },  { "knee", 1.5f },  { "makeup", 5.5f }, { "mix", 0.75f }, { "mode", 2.0f } } },
            { "SSL Bus Glue",     { { "threshold", -14.0f }, { "ratio", 2.0f },  { "attack", 30.0f }, { "release", 120.0f }, { "knee", 6.0f },  { "makeup", 1.5f }, { "mix", 1.0f },  { "mode", 3.0f }, { "auto_rel", 1.0f }, { "scfreq", 90.0f } } },
        };
    }

    void CompressorProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        follower.prepare (sampleRate);
        follower.reset();
        makeup.reset (sampleRate, 0.01);
        makeup.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (makeupParam->load()));
        mixS.reset (sampleRate, 0.01);
        mixS.setCurrentAndTargetValue (mixParam->load());
        rmsState = 0.0f;
        rmsAlpha = 1.0f - std::exp (-1.0f / (float) juce::jmax (1.0, 0.010 * sampleRate));
        slowGrEnv = 0.0f;
        slowGrAlpha = 1.0f - std::exp (-1.0f / (float) juce::jmax (1.0, 0.350 * sampleRate));
        for (auto& s : charSat) s.reset();
        for (auto& f : scHP) f.reset();
        lastScFreq = -1.0f;   // force a rebuild at the new rate

        // Lookahead path: 5 ms audio delay, detector stays on the live input.
        laSamples = (int) std::ceil (0.005 * sampleRate);
        for (auto& l : laLines) { l.prepare (laSamples + 4); l.reset(); }
        setLatencySamples (laSamples);

        // A few seconds of history across the scope ring.
        hopSize = juce::jmax (1, (int) (sampleRate * scopeSeconds / scopeN));
        hopCounter = 0; hopIn = hopOut = hopGr = 0.0f;
        for (auto& s : scopeIn)  s.store (0.0f, std::memory_order_relaxed);
        for (auto& s : scopeOut) s.store (0.0f, std::memory_order_relaxed);
        for (auto& s : scopeGr)  s.store (0.0f, std::memory_order_relaxed);
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    juce::AudioProcessorEditor* CompressorProcessor::createEditor()
    {
        return new CompressorEditor (*this);
    }

    void CompressorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void CompressorProcessor::processWetBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;

        const int mode = juce::jlimit (0, 3, (int) std::round (modeParam->load()));
        const bool useRms = detectorParam->load() > 0.5f;
        const bool autoRel = autoRelParam->load() > 0.5f || mode == 1;

        const float baseAttack  = attackParam->load();
        const float baseRelease = releaseParam->load();
        const float effAttack   = mode == 2 ? juce::jmax (0.1f, baseAttack * 0.35f)
                                : mode == 1 ? juce::jmin (100.0f, baseAttack * 1.5f)
                                            : baseAttack;
        const float effKnee     = mode == 1 ? juce::jmax (10.0f, kneeParam->load())
                                : mode == 2 ? kneeParam->load() * 0.6f
                                : mode == 3 ? juce::jmax (6.0f, kneeParam->load())
                                            : kneeParam->load();
        const float thresh = threshParam->load();
        const float ratio  = ratioParam->load();
        const float knee   = effKnee;

        follower.setTimes (effAttack, baseRelease);
        makeup.setTargetValue (juce::Decibels::decibelsToGain (makeupParam->load()));
        mixS.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParam->load()));

        // Rebuild the detector filter only when the control actually moved -
        // coefficient maths per block is wasted work, and per sample would be
        // a zipper.
        const float scFreq = scFreqParam->load();
        if (std::abs (scFreq - lastScFreq) > 0.5f)
        {
            for (auto& f : scHP) f.makeHighpass (sr, scFreq, 0.707f);
            lastScFreq = scFreq;
        }
        const bool scOn = scFreq > 21.0f;

        auto main = getBusBuffer (buffer, false, 0);
        auto side = getBusCount (true) > 1 ? getBusBuffer (buffer, true, 1)
                                           : juce::AudioBuffer<float>();
        const bool external = side.getNumChannels() > 0;
        const int numSamples  = main.getNumSamples();
        const int numChannels = juce::jmin (main.getNumChannels(), 2);

        float blockGr = 0.0f, blockInDb = -100.0f, blockPeakInDb = -100.0f;   // track the block's peak reduction

        for (int n = 0; n < numSamples; ++n)
        {
            // Stereo-linked detection: one gain for both channels keeps the
            // image stable.
            float peak = 0.0f, detPeak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float x = main.getSample (ch, n);
                peak = juce::jmax (peak, std::abs (x));
                // The filter runs even when it is "off" so its state stays
                // current; only what the follower SEES changes.
                const int detectorCh = external ? juce::jmin (ch, side.getNumChannels() - 1) : ch;
                const float detectorIn = external ? side.getSample (detectorCh, n) : x;
                const float d = scHP[(size_t) juce::jmin (ch, 1)].process (detectorIn);
                detPeak = juce::jmax (detPeak, std::abs (d));
            }
            if (! scOn)
            {
                detPeak = 0.0f;
                for (int ch = 0; ch < (external ? side.getNumChannels() : numChannels); ++ch)
                    detPeak = juce::jmax (detPeak, std::abs (
                        external ? side.getSample (ch, n) : main.getSample (ch, n)));
            }

            // Windowed RMS detector option: smooth power average across stereo
            // pair for musical, loudness-proportional vocal/bus compression.
            rmsState += rmsAlpha * (detPeak * detPeak - rmsState);
            const float detSignal = useRms ? std::sqrt (juce::jmax (0.0f, rmsState)) : detPeak;

            // Program-dependent dual-stage Auto-Release: brief transients recover
            // fast at baseRelease; sustained gain reduction lengthens release up
            // to 3.5x (or 4.5x in Opto mode) to eliminate pumping.
            if (autoRel)
            {
                const float sustainedScale = juce::jlimit (0.0f, 1.0f, slowGrEnv / 10.0f);
                const float maxMult = mode == 1 ? 4.5f : (mode == 3 ? 3.0f : 3.5f);
                follower.setTimes (effAttack, baseRelease * (1.0f + sustainedScale * (maxMult - 1.0f)));
            }

            const float level   = follower.process (detSignal);
            const float levelDb = juce::Decibels::gainToDecibels (level, -100.0f);
            const float grDb    = dsp::compressorGainDb (levelDb, thresh, ratio, knee);
            slowGrEnv += slowGrAlpha * (-grDb - slowGrEnv);

            const float gain = juce::Decibels::decibelsToGain (grDb) * makeup.getNextValue();
            const float mix  = mixS.getNextValue();

            float outPeak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                // Write the live sample into the lookahead line and apply the
                // (already-reacting) gain to the 5ms-older sample coming out.
                // Both dry and wet come from the same lookahead line, keeping
                // parallel compression 100% phase-locked.
                auto& line = laLines[(size_t) juce::jmin (ch, 1)];
                line.write (main.getSample (ch, n));
                const float dry = line.read ((float) laSamples);
                float wet = dry * gain;
                if (mode == 1)
                {
                    // Opto: subtle warm even-order colour.
                    static const float optoZero = std::tanh (1.15f * 0.03f);
                    wet = (charSat[(size_t) ch].process (wet + 0.03f, 1.15f) - optoZero) / 1.07f;
                }
                else if (mode == 2)
                {
                    // FET: punchy odd-harmonic transformer grit.
                    wet = charSat[(size_t) ch].process (wet, 1.35f) / 1.14f;
                }
                else if (mode == 3)
                {
                    // Bus Glue: gentle console headroom rounding.
                    wet = charSat[(size_t) ch].process (wet, 1.08f) / 1.04f;
                }
                const float o = dry * (1.0f - mix) + wet * mix;
                main.setSample (ch, n, o);
                outPeak = juce::jmax (outPeak, std::abs (o));
            }

            // Scope ring: one slice per hop.
            hopIn  = juce::jmax (hopIn, peak);
            hopOut = juce::jmax (hopOut, outPeak);
            hopGr  = juce::jmin (hopGr, grDb);
            if (++hopCounter >= hopSize)
            {
                const int w = scopeWrite.load (std::memory_order_relaxed);
                scopeIn[(size_t) w].store (hopIn, std::memory_order_relaxed);
                scopeOut[(size_t) w].store (hopOut, std::memory_order_relaxed);
                scopeGr[(size_t) w].store (hopGr, std::memory_order_relaxed);
                scopeWrite.store ((w + 1) % scopeN, std::memory_order_relaxed);
                hopCounter = 0; hopIn = hopOut = hopGr = 0.0f;
            }

            blockPeakInDb = juce::jmax (blockPeakInDb, levelDb);
            if (grDb < blockGr) { blockGr = grDb; blockInDb = levelDb; }
        }

        uiGrDb.store (blockGr, std::memory_order_relaxed);
        uiInputDb.store (blockGr < 0.0f ? blockInDb : blockPeakInDb, std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::CompressorProcessor();
}
#endif
