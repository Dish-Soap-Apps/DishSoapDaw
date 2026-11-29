#include "DeEsser.h"
#include "DeEsserEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout DeEsserProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "freq", 1 }, "Frequency",
                   NormalisableRange<float> (2000.0f, 14000.0f, 1.0f, 0.5f), 6500.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   // The detection band's Q: turning it up narrows the band,
                   // so it is named for that. The id stays "width" so saved
                   // sessions and programs load as before.
                   ParameterID { "width", 1 }, "Focus",
                   NormalisableRange<float> (0.3f, 8.0f, 0.01f, 0.5f), 2.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "threshold", 1 }, "Threshold",
                   NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -28.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "ratio", 1 }, "Ratio",
                   NormalisableRange<float> (1.0f, 20.0f, 0.1f, 0.5f), 6.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "range", 1 }, "Range",
                   NormalisableRange<float> (0.0f, 24.0f, 0.1f), 12.0f));        // max reduction (dB)
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "attack", 1 }, "Attack",
                   NormalisableRange<float> (0.1f, 20.0f, 0.01f, 0.4f), 0.5f));  // ms
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "release", 1 }, "Release",
                   NormalisableRange<float> (10.0f, 400.0f, 1.0f, 0.5f), 90.0f));// ms
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "mode", 1 }, "Mode", StringArray { "Split", "Wide" }, 0));
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "listen", 1 }, "Listen", false));
        return l;
    }

    DeEsserProcessor::DeEsserProcessor()
        : PluginBase ("Dish Soap De-esser", layout(), false)
    {
        freqParam    = apvts.getRawParameterValue ("freq");
        widthParam   = apvts.getRawParameterValue ("width");
        threshParam  = apvts.getRawParameterValue ("threshold");
        ratioParam   = apvts.getRawParameterValue ("ratio");
        rangeParam   = apvts.getRawParameterValue ("range");
        attackParam  = apvts.getRawParameterValue ("attack");
        releaseParam = apvts.getRawParameterValue ("release");
        modeParam    = apvts.getRawParameterValue ("mode");
        listenParam  = apvts.getRawParameterValue ("listen");

        // Each preset sets every param so recall is complete.
        factoryPresets = {
            { "Vocal Gentle", { { "freq", 6800.0f }, { "width", 2.5f }, { "threshold", -24.0f }, { "ratio", 4.0f },
                                { "range", 8.0f },   { "attack", 0.5f }, { "release", 100.0f }, { "mode", 0.0f }, { "listen", 0.0f } } },
            { "Vocal Strong", { { "freq", 6000.0f }, { "width", 1.8f }, { "threshold", -32.0f }, { "ratio", 10.0f },
                                { "range", 16.0f },  { "attack", 0.3f }, { "release", 70.0f },  { "mode", 0.0f }, { "listen", 0.0f } } },
            { "Surgical S",   { { "freq", 7200.0f }, { "width", 5.0f }, { "threshold", -30.0f }, { "ratio", 8.0f },
                                { "range", 12.0f },  { "attack", 0.2f }, { "release", 60.0f },  { "mode", 0.0f }, { "listen", 0.0f } } },
            { "Bright Mix",   { { "freq", 8500.0f }, { "width", 1.2f }, { "threshold", -20.0f }, { "ratio", 3.0f },
                                { "range", 6.0f },   { "attack", 0.8f }, { "release", 120.0f }, { "mode", 1.0f }, { "listen", 0.0f } } },
            { "Low Sibilance", { { "freq", 4200 }, { "width", 1.8f }, { "threshold", -27 }, { "ratio", 4 },
                                 { "range", 6 }, { "attack", .8f }, { "release", 110 }, { "mode", 0 }, { "listen", 0 } } },
            { "High Sibilance", { { "freq", 9200 }, { "width", 2.5f }, { "threshold", -29 }, { "ratio", 5 },
                                  { "range", 7 }, { "attack", .3f }, { "release", 75 }, { "mode", 0 }, { "listen", 0 } } },
            { "Spoken Word", { { "freq", 5600 }, { "width", 1.5f }, { "threshold", -30 }, { "ratio", 3.5f },
                               { "range", 5 }, { "attack", 1 }, { "release", 130 }, { "mode", 0 }, { "listen", 0 } } },
            { "Cymbal Silk", { { "freq", 10500 }, { "width", 1 }, { "threshold", -24 }, { "ratio", 2.5f },
                               { "range", 4 }, { "attack", 3 }, { "release", 180 }, { "mode", 0 }, { "listen", 0 } } },
            { "Close Mic Edge", { { "freq", 3500 }, { "width", 2.8f }, { "threshold", -25 }, { "ratio", 3 },
                                  { "range", 4.5f }, { "attack", 1.5f }, { "release", 100 }, { "mode", 0 }, { "listen", 0 } } },
            { "Bright Double Control", { { "freq", 7400 }, { "width", 1.6f }, { "threshold", -28 }, { "ratio", 4.5f },
                                         { "range", 6 }, { "attack", .6f }, { "release", 145 }, { "mode", 1 }, { "listen", 0 } } },
        };
        // This bank predates the Init-first rule, and saved projects refer to
        // its programs by number (new ones were appended), so only the values
        // are checked: asking for Init fired in every debug build.
        jassert (validateFactoryProgramValues().wasOk());
    }

    juce::AudioProcessorEditor* DeEsserProcessor::createEditor() { return new DeEsserEditor (*this); }

    void DeEsserProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        follower.prepare (sampleRate);
        follower.reset();
        for (auto& f : band) f.reset();
        lastFreq = lastWidth = -1.0f;

        hopSize    = juce::jmax (1, (int) (sampleRate * 0.008));   // ~8 ms per graph pixel
        hopCounter = 0;
        hopGr      = 0.0f;
        hopBand    = -100.0f;
        for (auto& v : grHist)   v.store (0.0f,    std::memory_order_relaxed);
        for (auto& v : bandHist) v.store (-100.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
    }

    void DeEsserProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;

        const float freq   = freqParam->load();
        const float width  = widthParam->load();
        const float thresh = threshParam->load();
        const float ratio  = ratioParam->load();
        const float range  = rangeParam->load();
        const bool  wide   = modeParam->load()   > 0.5f;
        const bool  listen = listenParam->load() > 0.5f;

        follower.setTimes (attackParam->load(), releaseParam->load());

        if (std::abs (freq - lastFreq) > 0.5f || std::abs (width - lastWidth) > 0.001f)
        {
            for (auto& f : band) f.makeBandpass (sr, freq, width);
            lastFreq = freq; lastWidth = width;
        }

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (buffer.getNumChannels(), 2);

        for (int n = 0; n < numSamples; ++n)
        {
            float bnd[2] = { 0.0f, 0.0f };
            float peak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                bnd[ch] = band[ch].process (buffer.getSample (ch, n));   // sibilance band
                peak = juce::jmax (peak, std::abs (bnd[ch]));
            }

            const float level   = follower.process (peak);
            const float levelDb = juce::Decibels::gainToDecibels (level, -100.0f);
            float       grDb    = dsp::compressorGainDb (levelDb, thresh, ratio);   // <= 0
            grDb = juce::jmax (grDb, -range);                                        // Range clamp
            const float gain    = juce::Decibels::decibelsToGain (grDb);
            const float duck    = 1.0f - gain;                                       // 0..1
            const float redMag  = -grDb;                                             // >= 0, for the meter

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float in = buffer.getSample (ch, n);
                float out;
                if      (listen) out = bnd[ch];                   // audition the detection band
                else if (wide)   out = in * gain;                 // duck the whole signal
                else             out = in - bnd[ch] * duck;       // subtract only the ducked band
                buffer.setSample (ch, n, out);
            }

            // Accumulate the worst case over this hop, then publish one graph point.
            hopGr   = juce::jmax (hopGr, redMag);
            hopBand = juce::jmax (hopBand, levelDb);
            if (++hopCounter >= hopSize)
            {
                const int w = scopeWrite.load (std::memory_order_relaxed);
                grHist  [(size_t) w].store (hopGr,   std::memory_order_relaxed);
                bandHist[(size_t) w].store (hopBand, std::memory_order_relaxed);
                scopeWrite.store ((w + 1) % scopeN, std::memory_order_relaxed);
                uiGrDb.store   (hopGr,   std::memory_order_relaxed);
                uiBandDb.store (hopBand, std::memory_order_relaxed);
                hopGr = 0.0f; hopBand = -100.0f; hopCounter = 0;
            }
        }
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::DeEsserProcessor();
}
#endif
