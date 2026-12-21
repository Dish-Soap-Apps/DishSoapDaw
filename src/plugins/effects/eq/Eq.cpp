#include "Eq.h"
#include "EqEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;
    using namespace eq;

    APVTS::ParameterLayout EqProcessor::layout()
    {
        // Units for hosts, automation lanes and agents ("3.0" alone does not
        // say whether it is dB or Hz).
        const auto unit = [] (const char* label)
        {
            return juce::AudioParameterFloatAttributes().withLabel (label);
        };
        APVTS::ParameterLayout l;
        for (int b = 0; b < kNumBands; ++b)
        {
            const juce::String id   = kBands[b].id;
            const juce::String name = kBands[b].name;

            juce::NormalisableRange<float> fr (20.0f, 20000.0f);
            fr.setSkewForCentre (1000.0f);
            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { id + "_freq", 1 }, name + " Frequency", fr, kBands[b].defFreq,
                       unit ("Hz")));

            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { id + "_gain", 1 }, name + " Gain",
                       juce::NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f, unit ("dB")));

            juce::NormalisableRange<float> qr (0.1f, 10.0f);
            qr.setSkewForCentre (1.0f);
            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { id + "_q", 1 }, name + " Q", qr, 0.707f));
        }

        juce::NormalisableRange<float> hpr (20.0f, 1000.0f);
        hpr.setSkewForCentre (120.0f);
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "hp_freq", 1 }, "High-Pass Frequency", hpr, 20.0f, unit ("Hz")));   // 20 = off
        // A choice, not a 0-1 number: its stored value is still 0 or 1, so
        // saved projects and automation read the same.
        l.add (std::make_unique<juce::AudioParameterChoice> (
                   juce::ParameterID { "hp_slope", 1 }, "High-Pass Slope",
                   juce::StringArray { "12 dB/oct", "24 dB/oct" }, 0));

        juce::NormalisableRange<float> lpr (1000.0f, 20000.0f);
        lpr.setSkewForCentre (6000.0f);
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "lp_freq", 1 }, "Low-Pass Frequency", lpr, 20000.0f, unit ("Hz")));   // 20k = off
        l.add (std::make_unique<juce::AudioParameterChoice> (
                   juce::ParameterID { "lp_slope", 1 }, "Low-Pass Slope",
                   juce::StringArray { "12 dB/oct", "24 dB/oct" }, 0));

        // Appended after every legacy parameter so parameter indices and IDs
        // remain stable for existing host automation and saved projects.
        for (int b = 0; b < kNumBands; ++b)
        {
            const juce::String id = kBands[b].id;
            const juce::String name = kBands[b].name;
            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { id + "_dyn", 1 }, name + " Dynamic Range",
                       juce::NormalisableRange<float> (-18.0f, 18.0f, 0.1f), 0.0f, unit ("dB")));
            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { id + "_threshold", 1 }, name + " Threshold",
                       juce::NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -24.0f, unit ("dB")));
            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { id + "_attack", 1 }, name + " Attack",
                       juce::NormalisableRange<float> (0.5f, 200.0f, 0.1f, 0.35f), 10.0f, unit ("ms")));
            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { id + "_release", 1 }, name + " Release",
                       juce::NormalisableRange<float> (10.0f, 2000.0f, 1.0f, 0.35f), 150.0f, unit ("ms")));
        }
        for (int b = 0; b < kNumBands; ++b)
        {
            const juce::String id = kBands[b].id;
            const juce::String name = kBands[b].name;
            l.add (std::make_unique<juce::AudioParameterChoice> (
                       juce::ParameterID { id + "_type", 1 }, name + " Type",
                       juce::StringArray { "Low Shelf", "Bell", "Notch", "High Shelf" },
                       (int) kBands[b].type));
            l.add (std::make_unique<juce::AudioParameterChoice> (
                       juce::ParameterID { id + "_mode", 1 }, name + " Channel",
                       juce::StringArray { "Stereo", "Mid", "Side" }, 0));
        }
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "output", 1 }, "Output Trim",
                   juce::NormalisableRange<float> (-18.0f, 6.0f, 0.1f), 0.0f, unit ("dB")));
        return l;
    }

    EqProcessor::EqProcessor()
        : PluginBase ("Dish Soap EQ", layout(), false, true)
    {
        for (int b = 0; b < kNumBands; ++b)
        {
            const juce::String id = kBands[b].id;
            freqP[(size_t) b] = apvts.getRawParameterValue (id + "_freq");
            gainP[(size_t) b] = apvts.getRawParameterValue (id + "_gain");
            qP[(size_t) b]    = apvts.getRawParameterValue (id + "_q");
            dynRangeP[(size_t) b] = apvts.getRawParameterValue (id + "_dyn");
            thresholdP[(size_t) b] = apvts.getRawParameterValue (id + "_threshold");
            attackP[(size_t) b] = apvts.getRawParameterValue (id + "_attack");
            releaseP[(size_t) b] = apvts.getRawParameterValue (id + "_release");
            typeP[(size_t) b] = apvts.getRawParameterValue (id + "_type");
            modeP[(size_t) b] = apvts.getRawParameterValue (id + "_mode");
        }
        hpP      = apvts.getRawParameterValue ("hp_freq");
        lpP      = apvts.getRawParameterValue ("lp_freq");
        hpSlopeP = apvts.getRawParameterValue ("hp_slope");
        lpSlopeP = apvts.getRawParameterValue ("lp_slope");
        outputP  = apvts.getRawParameterValue ("output");

        factoryPresets = {
            // Bands: b0 low shelf 80 | b1 peak 250 | b2 peak 1k | b3 peak 4k | b4 high shelf 12k.
            { "Flat",         { { "b0_gain", 0.0f }, { "b1_gain", 0.0f }, { "b2_gain", 0.0f }, { "b3_gain", 0.0f }, { "b4_gain", 0.0f } } },
            // -- Broad tone shaping --
            { "Air + Body",   { { "b0_gain", 2.5f }, { "b3_gain", 2.0f }, { "b4_gain", 4.0f }, { "output", -.9f } } },
            { "Warm",         { { "b0_gain", 3.0f }, { "b3_gain", -2.5f }, { "b4_gain", -1.5f }, { "output", -.9f } } },
            { "Bright",       { { "b0_gain", -1.0f }, { "b3_freq", 5000.0f }, { "b3_gain", 3.0f }, { "b4_gain", 4.5f }, { "output", .2f } } },
            { "Smile Curve",  { { "b0_gain", 4.0f }, { "b2_gain", -3.0f }, { "b2_q", 0.8f }, { "b4_gain", 4.0f }, { "output", -1.0f } } },
            { "Mud Cut",      { { "b1_freq", 300.0f }, { "b1_gain", -4.0f }, { "b1_q", 1.2f }, { "output", 1.1f } } },
            // -- Sources --
            { "Vocal Lift",   { { "b1_freq", 300.0f }, { "b1_gain", -3.0f }, { "b1_q", 1.2f },
                                { "b3_freq", 3500.0f }, { "b3_gain", 3.0f }, { "b3_q", 0.9f },
                                { "b4_freq", 11000.0f }, { "b4_gain", 3.0f }, { "output", .7f } } },
            { "Vocal De-Box", { { "b1_freq", 420.0f }, { "b1_gain", -5.0f }, { "b1_q", 2.0f },
                                { "b4_gain", 2.0f }, { "output", .5f } } },
            { "Kick Punch",   { { "b0_freq", 60.0f }, { "b0_gain", 4.0f },
                                { "b1_freq", 350.0f }, { "b1_gain", -4.0f }, { "b1_q", 1.5f },
                                { "b3_freq", 3000.0f }, { "b3_gain", 3.0f }, { "output", -.1f } } },
            { "Snare Crack",  { { "b1_freq", 200.0f }, { "b1_gain", 2.5f }, { "b1_q", 1.5f },
                                { "b3_freq", 4500.0f }, { "b3_gain", 4.0f }, { "b3_q", 1.0f }, { "output", -.5f } } },
            { "Bass Tight",   { { "b0_freq", 100.0f }, { "b0_gain", 2.5f },
                                { "b1_freq", 250.0f }, { "b1_gain", -3.0f }, { "b1_q", 1.4f },
                                { "b2_freq", 800.0f }, { "b2_gain", 2.0f }, { "output", -.9f } } },
            { "Acoustic Air", { { "b0_freq", 120.0f }, { "b0_gain", -3.0f },
                                { "b2_freq", 900.0f }, { "b2_gain", -2.0f }, { "b2_q", 1.2f },
                                { "b4_gain", 3.5f }, { "output", 1.5f } } },
            // -- Character / effect --
            { "Telephone",    { { "b0_freq", 400.0f }, { "b0_gain", -14.0f }, { "b2_gain", 5.0f },
                                { "b4_freq", 3000.0f }, { "b4_gain", -14.0f }, { "output", 3.2f } } },
            { "Lo-Fi Radio",  { { "b0_freq", 250.0f }, { "b0_gain", -10.0f },
                                { "b2_freq", 1500.0f }, { "b2_gain", 6.0f }, { "b2_q", 1.5f },
                                { "b4_freq", 5000.0f }, { "b4_gain", -12.0f }, { "output", 2.3f } } },
            { "Rumble Cut",   { { "b0_freq", 45.0f }, { "b0_gain", -12.0f }, { "hp_freq", 60.0f }, { "output", 1.4f } } },
            // -- HP / LP --
            { "Vocal HP 90",  { { "hp_freq", 90.0f },  { "hp_slope", 1.0f }, { "output", 2.7f } } },
            { "Guitar Band",  { { "hp_freq", 100.0f }, { "lp_freq", 9000.0f }, { "output", 2.2f } } },
            { "Sub Only",     { { "lp_freq", 120.0f }, { "lp_slope", 1.0f }, { "output", .7f } } },
            // -- Dynamic control (range = 0 remains fully static) --
            { "Resonance Tamer", { { "b2_freq", 950.0f }, { "b2_q", 3.5f },
                                     { "b2_dyn", -7.0f }, { "b2_threshold", -28.0f },
                                     { "b2_attack", 4.0f }, { "b2_release", 180.0f }, { "output", 0.0f } } },
            { "Sibilance Tamer", { { "b3_freq", 6800.0f }, { "b3_q", 4.0f },
                                     { "b3_dyn", -8.0f }, { "b3_threshold", -32.0f },
                                     { "b3_attack", 1.5f }, { "b3_release", 90.0f }, { "output", 0.0f } } },
            { "Dynamic Presence",{ { "b3_freq", 3200.0f }, { "b3_q", 1.1f },
                                     { "b3_dyn", 4.0f }, { "b3_threshold", -30.0f },
                                     { "b3_attack", 18.0f }, { "b3_release", 260.0f }, { "output", 0.0f } } },
            { "Sidechain Low Duck", { { "b0_freq", 110.0f }, { "b0_dyn", -10.0f },
                                        { "b0_threshold", -34.0f }, { "b0_attack", 2.0f },
                                        { "b0_release", 140.0f }, { "output", 2.5f } } },
            // -- Filter type / M-S placement --
            { "Mains Hum Notch", { { "b1_type", 2.0f }, { "b1_freq", 60.0f },
                                     { "b1_q", 8.0f }, { "output", .2f } } },
            { "Side Mud Clean",  { { "b1_mode", 2.0f }, { "b1_freq", 320.0f },
                                     { "b1_gain", -4.5f }, { "b1_q", 1.4f }, { "output", 0.0f } } },
            { "Mid Presence",    { { "b3_mode", 1.0f }, { "b3_freq", 3400.0f },
                                     { "b3_gain", 3.0f }, { "b3_q", 0.9f }, { "output", -.1f } } },
        };
    }

    void EqProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        for (auto& chan : bands)
            for (auto& bq : chan)
                bq.reset();
        for (auto& chan : detectors)
            for (auto& bq : chan)
                bq.reset();
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 2; ++i) { hp[ch][i].reset(); lp[ch][i].reset(); }
        identityBypass = false;
        coefficientPhase = 0;
        outputS.reset (sampleRate, 0.03);
        outputS.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputP->load()));

        // 30 ms parameter smoothing feeds the sub-block coefficient refresh.
        for (int b = 0; b < kNumBands; ++b)
        {
            followers[b].prepare (sampleRate);
            followers[b].setTimes (attackP[(size_t) b]->load(), releaseP[(size_t) b]->load());
            dynamicActive[b] = false;
            lastBandType[b] = (int) typeP[(size_t) b]->load();
            lastBandMode[b] = (int) modeP[(size_t) b]->load();
            processingModes[(size_t) b] = bandMode (b);
            uiDynamicGain[(size_t) b].store (0.0f, std::memory_order_relaxed);
            uiDetectorDb[(size_t) b].store (-100.0f, std::memory_order_relaxed);
            fS[b].reset (sampleRate, 0.03); fS[b].setCurrentAndTargetValue (freqP[(size_t) b]->load());
            gS[b].reset (sampleRate, 0.03); gS[b].setCurrentAndTargetValue (gainP[(size_t) b]->load());
            qS[b].reset (sampleRate, 0.03); qS[b].setCurrentAndTargetValue (qP[(size_t) b]->load());
        }
    }

    void EqProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ignoreUnused (midi);
        juce::ScopedNoDenormals noDenormals;

        auto main = getBusBuffer (buffer, false, 0);
        auto side = getBusCount (true) > 1 ? getBusBuffer (buffer, true, 1)
                                           : juce::AudioBuffer<float>();
        const bool external = side.getNumChannels() > 0;
        uiExternalSidechain.store (external, std::memory_order_relaxed);
        analyser.pushBlock (main);

        bool exactIdentity = hpP->load() <= 20.5f && lpP->load() >= 19900.0f
                             && std::abs (outputP->load()) < 1.0e-6f
                             && ! outputS.isSmoothing()
                             && std::abs (outputS.getCurrentValue() - 1.0f) < 1.0e-5f;
        for (int band = 0; band < kNumBands; ++band)
            exactIdentity = exactIdentity
                && bandType (band) != BandType::notch
                && std::abs (gainP[(size_t) band]->load()) < 1.0e-6f
                && ! gS[band].isSmoothing()
                && std::abs (gS[band].getCurrentValue()) < 1.0e-5f
                && std::abs (dynRangeP[(size_t) band]->load()) < 0.05f;

        if (exactIdentity)
        {
            // Keep frequency/Q smoothers tracking current parameters even while
            // flat so waking a band never jumps from stale values.
            for (int band = 0; band < kNumBands; ++band)
            {
                fS[band].setCurrentAndTargetValue (freqP[(size_t) band]->load());
                gS[band].setCurrentAndTargetValue (0.0f);
                qS[band].setCurrentAndTargetValue (qP[(size_t) band]->load());
            }
            outputS.setCurrentAndTargetValue (1.0f);
            if (! identityBypass)
            {
                for (auto& channel : bands) for (auto& filter : channel) filter.reset();
                for (auto& channel : detectors) for (auto& filter : channel) filter.reset();
                for (auto& follower : followers) follower.reset();
                for (int channel = 0; channel < 2; ++channel)
                    for (int index = 0; index < 2; ++index)
                    {
                        hp[channel][index].reset();
                        lp[channel][index].reset();
                    }
            }
            identityBypass = true;
            coefficientPhase = 0;
            for (int band = 0; band < kNumBands; ++band)
            {
                uiDynamicGain[(size_t) band].store (0.0f, std::memory_order_relaxed);
                uiDetectorDb[(size_t) band].store (-100.0f, std::memory_order_relaxed);
            }
            analyserOut.pushBlock (main);     // nothing changed: after is the same as before
            return;
        }
        identityBypass = false;

        for (int band = 0; band < kNumBands; ++band)
        {
            fS[band].setTargetValue (freqP[(size_t) band]->load());
            gS[band].setTargetValue (gainP[(size_t) band]->load());
            qS[band].setTargetValue (qP[(size_t) band]->load());
            followers[band].setTimes (attackP[(size_t) band]->load(),
                                      releaseP[(size_t) band]->load());
        }
        outputS.setTargetValue (juce::Decibels::decibelsToGain (outputP->load()));

        const int channels = juce::jmin (2, main.getNumChannels());
        if (channels == 0)
        {
            analyserOut.pushBlock (main);     // keeps the two analysers in step
            return;
        }

        const float hpFrequency = hpP->load(), lpFrequency = lpP->load();
        const bool hpOn = hpFrequency > 20.5f, lpOn = lpFrequency < 19900.0f;
        const bool hpSteep = hpSlopeP->load() > .5f, lpSteep = lpSlopeP->load() > .5f;
        for (int channel = 0; channel < 2; ++channel)
        {
            if (hpOn)
            {
                hp[(size_t) channel][0].makeHighpass (sr, hpFrequency, .707f);
                hp[(size_t) channel][1].makeHighpass (sr, hpFrequency, .707f);
            }
            if (lpOn)
            {
                lp[(size_t) channel][0].makeLowpass (sr, lpFrequency, .707f);
                lp[(size_t) channel][1].makeLowpass (sr, lpFrequency, .707f);
            }
        }

        auto* leftData = main.getWritePointer (0);
        auto* rightData = channels > 1 ? main.getWritePointer (1) : nullptr;
        const auto& detectorSource = external ? side : main;
        const int detectorChannels = juce::jmin (2, detectorSource.getNumChannels());

        for (int sample = 0; sample < main.getNumSamples(); ++sample)
        {
            std::array<float, kNumBands> frequencies {}, staticGains {}, qualities {};
            for (int band = 0; band < kNumBands; ++band)
            {
                frequencies[(size_t) band] = fS[band].getNextValue();
                staticGains[(size_t) band] = gS[band].getNextValue();
                qualities[(size_t) band] = qS[band].getNextValue();
            }

            if (coefficientPhase == 0)
            {
                for (int band = 0; band < kNumBands; ++band)
                {
                    const auto type = bandType (band);
                    const auto mode = bandMode (band);
                    if ((int) type != lastBandType[band] || (int) mode != lastBandMode[band])
                    {
                        for (auto& channel : bands) channel[(size_t) band].reset();
                        for (auto& channel : detectors) channel[(size_t) band].reset();
                        followers[band].reset();
                        dynamicActive[band] = false;
                        lastBandType[band] = (int) type;
                        lastBandMode[band] = (int) mode;
                    }
                    processingModes[(size_t) band] = mode;

                    const float range = dynRangeP[(size_t) band]->load();
                    const bool active = type != BandType::notch && std::abs (range) >= .05f;
                    if (active && ! dynamicActive[band])
                    {
                        followers[band].reset();
                        for (auto& channel : detectors) channel[(size_t) band].reset();
                    }
                    dynamicActive[band] = active;

                    float dynamicGain = 0.0f;
                    if (active)
                    {
                        const float levelDb = juce::Decibels::gainToDecibels (
                            followers[band].getEnvelope(), -100.0f);
                        dynamicGain = dsp::dynamicEqGainDb (
                            levelDb, thresholdP[(size_t) band]->load(), range);
                        uiDetectorDb[(size_t) band].store (levelDb, std::memory_order_relaxed);
                    }
                    else
                    {
                        uiDetectorDb[(size_t) band].store (-100.0f, std::memory_order_relaxed);
                    }
                    uiDynamicGain[(size_t) band].store (dynamicGain, std::memory_order_relaxed);

                    for (int channel = 0; channel < 2; ++channel)
                    {
                        auto& detector = detectors[(size_t) channel][(size_t) band];
                        switch (type)
                        {
                            case BandType::lowShelf:
                                detector.makeLowpass (sr, frequencies[(size_t) band], .707f); break;
                            case BandType::highShelf:
                                detector.makeHighpass (sr, frequencies[(size_t) band], .707f); break;
                            case BandType::peak:
                                detector.makeBandpass (sr, frequencies[(size_t) band],
                                                       qualities[(size_t) band]); break;
                            case BandType::notch: break;
                        }

                        auto& filter = bands[(size_t) channel][(size_t) band];
                        const float gain = juce::jlimit (-36.0f, 36.0f,
                            staticGains[(size_t) band] + dynamicGain);
                        switch (type)
                        {
                            case BandType::lowShelf:
                                filter.makeLowShelf (sr, frequencies[(size_t) band], gain); break;
                            case BandType::highShelf:
                                filter.makeHighShelf (sr, frequencies[(size_t) band], gain); break;
                            case BandType::peak:
                                filter.makePeak (sr, frequencies[(size_t) band],
                                                 qualities[(size_t) band], gain); break;
                            case BandType::notch:
                                filter.makeNotch (sr, frequencies[(size_t) band],
                                                  qualities[(size_t) band]); break;
                        }
                    }
                }
            }

            for (int band = 0; band < kNumBands; ++band)
            {
                if (! dynamicActive[band])
                    continue;
                float detectorPeak = 0.0f;
                const auto mode = processingModes[(size_t) band];
                if (mode == BandMode::stereo)
                {
                    for (int channel = 0; channel < detectorChannels; ++channel)
                        detectorPeak = juce::jmax (detectorPeak, std::abs (
                            detectors[(size_t) channel][(size_t) band].process (
                                detectorSource.getSample (channel, sample))));
                }
                else
                {
                    const float left = detectorChannels > 0
                        ? detectorSource.getSample (0, sample) : 0.0f;
                    const float right = detectorChannels > 1
                        ? detectorSource.getSample (1, sample) : left;
                    const float key = mode == BandMode::mid
                        ? .5f * (left + right)
                        : (detectorChannels > 1 ? .5f * (left - right) : 0.0f);
                    detectorPeak = std::abs (
                        detectors[0][(size_t) band].process (key));
                }
                followers[band].process (detectorPeak);
            }

            float left = leftData[sample];
            float right = rightData != nullptr ? rightData[sample] : 0.0f;
            if (hpOn)
            {
                left = hp[0][0].process (left);
                if (hpSteep) left = hp[0][1].process (left);
                if (rightData != nullptr)
                {
                    right = hp[1][0].process (right);
                    if (hpSteep) right = hp[1][1].process (right);
                }
            }

            for (int band = 0; band < kNumBands; ++band)
            {
                switch (processingModes[(size_t) band])
                {
                    case BandMode::stereo:
                        left = bands[0][(size_t) band].process (left);
                        if (rightData != nullptr)
                            right = bands[1][(size_t) band].process (right);
                        break;
                    case BandMode::mid:
                        if (rightData != nullptr)
                        {
                            float mid = .5f * (left + right);
                            const float sideSignal = .5f * (left - right);
                            mid = bands[0][(size_t) band].process (mid);
                            left = mid + sideSignal; right = mid - sideSignal;
                        }
                        else
                        {
                            left = bands[0][(size_t) band].process (left);
                        }
                        break;
                    case BandMode::side:
                        if (rightData != nullptr)
                        {
                            const float mid = .5f * (left + right);
                            float sideSignal = .5f * (left - right);
                            sideSignal = bands[0][(size_t) band].process (sideSignal);
                            left = mid + sideSignal; right = mid - sideSignal;
                        }
                        break;
                }
            }

            if (lpOn)
            {
                left = lp[0][0].process (left);
                if (lpSteep) left = lp[0][1].process (left);
                if (rightData != nullptr)
                {
                    right = lp[1][0].process (right);
                    if (lpSteep) right = lp[1][1].process (right);
                }
            }

            const float outputGain = outputS.getNextValue();
            leftData[sample] = left * outputGain;
            if (rightData != nullptr) rightData[sample] = right * outputGain;
            coefficientPhase = (coefficientPhase + 1) & 31;
        }

        analyserOut.pushBlock (main);         // the finished output, for the editor's "after" spectrum
    }

    void EqProcessor::setBandFreq (int b, float hz)
    {
        if (auto* p = apvts.getParameter (juce::String (kBands[b].id) + "_freq"))
            p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (20.0f, 20000.0f, hz)));
    }
    void EqProcessor::setBandGain (int b, float db)
    {
        if (auto* p = apvts.getParameter (juce::String (kBands[b].id) + "_gain"))
            p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (-18.0f, 18.0f, db)));
    }
    void EqProcessor::setBandQ (int b, float q)
    {
        if (auto* p = apvts.getParameter (juce::String (kBands[b].id) + "_q"))
            p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (0.1f, 10.0f, q)));
    }

    void EqProcessor::setHpFreq (float hz)
    {
        if (auto* p = apvts.getParameter ("hp_freq"))
            p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (20.0f, 1000.0f, hz)));
    }
    void EqProcessor::setLpFreq (float hz)
    {
        if (auto* p = apvts.getParameter ("lp_freq"))
            p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (1000.0f, 20000.0f, hz)));
    }
    void EqProcessor::toggleHpSlope()
    {
        if (auto* p = apvts.getParameter ("hp_slope"))
            p->setValueNotifyingHost (hpSteep() ? 0.0f : 1.0f);
    }
    void EqProcessor::toggleLpSlope()
    {
        if (auto* p = apvts.getParameter ("lp_slope"))
            p->setValueNotifyingHost (lpSteep() ? 0.0f : 1.0f);
    }

    juce::AudioProcessorEditor* EqProcessor::createEditor()
    {
        return new EqEditor (*this);
    }
}

#if ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::EqProcessor();
}
#endif
