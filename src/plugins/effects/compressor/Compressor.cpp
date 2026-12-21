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
        makeupParam  = apvts.getRawParameterValue ("makeup");
        scFreqParam  = apvts.getRawParameterValue ("scfreq");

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
        };
    }

    void CompressorProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        follower.prepare (sampleRate);
        follower.reset();
        makeup.reset (sampleRate, 0.01);
        makeup.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (makeupParam->load()));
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

        follower.setTimes (attackParam->load(), releaseParam->load());
        makeup.setTargetValue (juce::Decibels::decibelsToGain (makeupParam->load()));

        const float thresh = threshParam->load();
        const float ratio  = ratioParam->load();
        const float knee   = kneeParam->load();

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

            const float level   = follower.process (detPeak);
            const float levelDb = juce::Decibels::gainToDecibels (level, -100.0f);
            const float grDb    = dsp::compressorGainDb (levelDb, thresh, ratio, knee);
            const float gain    = juce::Decibels::decibelsToGain (grDb) * makeup.getNextValue();

            float outPeak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                // Write the live sample into the lookahead line and apply the
                // (already-reacting) gain to the 5ms-older sample coming out.
                auto& line = laLines[(size_t) juce::jmin (ch, 1)];
                line.write (main.getSample (ch, n));
                const float o = line.read ((float) laSamples) * gain;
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
