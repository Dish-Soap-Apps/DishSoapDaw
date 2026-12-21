#include "Multiband.h"
#include "MultibandEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    static const char* kBandName[MultibandProcessor::kNumBands] = { "Low", "Mid", "High" };

    APVTS::ParameterLayout MultibandProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        const auto frequency = AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float value, int)
            {
                return value >= 1000.0f ? String (value / 1000.0f, 1) + " kHz"
                                        : String (value, 0) + " Hz";
            });
        const auto decibels = AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float value, int) { return String (value, 1) + " dB"; });
        const auto ratio = AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float value, int) { return String (value, 1) + ":1"; });
        const auto milliseconds = AudioParameterFloatAttributes().withStringFromValueFunction (
            [] (float value, int) { return String (value, value < 10.0f ? 1 : 0) + " ms"; });

        NormalisableRange<float> x1r (40.0f, 1000.0f);  x1r.setSkewForCentre (200.0f);
        NormalisableRange<float> x2r (800.0f, 12000.0f); x2r.setSkewForCentre (3000.0f);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "x1", 1 }, "Low/Mid",  x1r, 200.0f, frequency));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "x2", 1 }, "Mid/High", x2r, 3000.0f, frequency));

        for (int b = 0; b < MultibandProcessor::kNumBands; ++b)
        {
            const String id = String (b);
            const String nm = kBandName[b];
            l.add (std::make_unique<AudioParameterFloat> (
                       ParameterID { "th" + id, 1 }, nm + " Threshold",
                       NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -18.0f, decibels));
            l.add (std::make_unique<AudioParameterFloat> (
                       ParameterID { "ra" + id, 1 }, nm + " Ratio",
                       NormalisableRange<float> (1.0f, 20.0f, 0.1f, 0.5f), 3.0f, ratio));
            l.add (std::make_unique<AudioParameterFloat> (
                       ParameterID { "at" + id, 1 }, nm + " Attack",
                       NormalisableRange<float> (0.1f, 100.0f, 0.1f, 0.4f), 15.0f, milliseconds));
            l.add (std::make_unique<AudioParameterFloat> (
                       ParameterID { "re" + id, 1 }, nm + " Release",
                       NormalisableRange<float> (10.0f, 1000.0f, 1.0f, 0.4f), 150.0f, milliseconds));
            l.add (std::make_unique<AudioParameterFloat> (
                       ParameterID { "mg" + id, 1 }, nm + " Gain",
                       NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f, decibels));
            // Soloing a band is how you find out what you are actually
            // compressing; without it a multiband is guesswork with six knobs.
            l.add (std::make_unique<AudioParameterBool> (
                       ParameterID { "so" + id, 1 }, nm + " Solo", false));
        }
        return l;
    }

    MultibandProcessor::MultibandProcessor()
        : PluginBase ("Dish Soap Multiband", layout(), false)
    {
        x1Param = apvts.getRawParameterValue ("x1");
        x2Param = apvts.getRawParameterValue ("x2");
        for (int b = 0; b < kNumBands; ++b)
        {
            const juce::String id (b);
            threshP[(size_t) b] = apvts.getRawParameterValue ("th" + id);
            ratioP[(size_t) b]  = apvts.getRawParameterValue ("ra" + id);
            attP[(size_t) b]    = apvts.getRawParameterValue ("at" + id);
            relP[(size_t) b]    = apvts.getRawParameterValue ("re" + id);
            gainP[(size_t) b]   = apvts.getRawParameterValue ("mg" + id);
            soloP[(size_t) b]   = apvts.getRawParameterValue ("so" + id);
        }

        auto p = [] (const char* name, float x1, float x2,
                     float t0, float r0, float a0, float e0, float g0,
                     float t1, float r1, float a1, float e1, float g1,
                     float t2, float r2, float a2, float e2, float g2)
        {
            return PluginBase::FactoryPreset { name, {
                { "x1", x1 }, { "x2", x2 },
                { "th0", t0 }, { "ra0", r0 }, { "at0", a0 }, { "re0", e0 }, { "mg0", g0 }, { "so0", 0.0f },
                { "th1", t1 }, { "ra1", r1 }, { "at1", a1 }, { "re1", e1 }, { "mg1", g1 }, { "so1", 0.0f },
                { "th2", t2 }, { "ra2", r2 }, { "at2", a2 }, { "re2", e2 }, { "mg2", g2 }, { "so2", 0.0f } } };
        };

        factoryPresets = {
            //  name             x1     x2      LOW: th  ra   at    re    g     MID: th  ra   at    re    g     HIGH: th ra   at    re    g
            p ("Init",           200,   3000,   -18, 3,   15,   150,  0,    -18, 3,   15,   150,  0,    -18, 3,   15,   150,  0),
            p ("Master Glue",    180,   3500,   -16, 2,   30,   250,  0.5f, -14, 1.8f,25,   200,  0,    -16, 2,   20,   180,  0.5f),
            p ("Tame the Low",   140,   4000,   -24, 4,   10,   120,  0,    -12, 1.5f,30,   250,  0,    -12, 1.5f,25,   200,  0),
            p ("De-Harsh",       200,   4500,   -12, 1.5f,30,   250,  0,    -14, 2,   20,   180,  0,    -26, 4,   3,    90,   0),
            p ("Bus Punch",      120,   2500,   -20, 4,   35,   140,  1.5f, -18, 3,   20,   150,  0.5f, -18, 3,   15,   140,  1.0f),
            p ("Broadcast",      160,   3000,   -28, 6,   8,    100,  2.0f, -24, 5,   10,   120,  1.5f, -24, 5,   6,    100,  2.0f),
            p ("Vocal Balance",  160,   5200,   -24, 2.5f,18,   160,  0,    -22, 2,   12,   120,  0,    -26, 3,    2,    90,   0),
            p ("Bass Foundation",110,   1500,   -24, 3.5f,25,   180,  0,    -20, 2,   18,   140,  0,    -22, 2,    5,    100,  0),
            p ("Drum Low Control",90,   4200,   -22, 3,   35,   150,  0,    -16, 1.5f,25,   130,  0,    -22, 2,   12,    120,  0),
            p ("Overhead Smooth",180,   6000,   -18, 1.5f,30,   220,  0,    -20, 2,   18,   180,  0,    -26, 3,    4,    180,  0),
            p ("Speech Leveler", 150,   4000,   -26, 3,   12,   180,  0,    -24, 3,    8,   140,  0,    -26, 2.5f, 3,    110,  0),
            p ("Pad Breathing Room",220,2800,   -24, 2,   45,   400,  0,    -22, 1.5f,40,   350,  0,    -24, 2,   25,    300,  0),
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    juce::AudioProcessorEditor* MultibandProcessor::createEditor() { return new MultibandEditor (*this); }

    void MultibandProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = sampleRate;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 2; ++i)
            {
                lp1[ch][i].reset(); hp1[ch][i].reset();
                lp2[ch][i].reset(); hp2[ch][i].reset();
            }
        lastX1 = lastX2 = -1.0f;

        for (int ch = 0; ch < 2; ++ch) lowAp[ch].reset();

        for (auto& f : follower) { f.prepare (sampleRate); f.reset(); }
        bandBuf.setSize (kNumBands * 2, juce::jmax (1, maxBlock), false, false, true);
        for (auto& g : uiGrDb) g.store (0.0f, std::memory_order_relaxed);
        for (auto& level : uiInDb)  level.store (-100.0f, std::memory_order_relaxed);
        for (auto& level : uiOutDb) level.store (-100.0f, std::memory_order_relaxed);
    }

    void MultibandProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (2, buffer.getNumChannels());
        if (numSamples <= 0 || numChannels <= 0)
            return;

        // Crossover coefficients only when the controls move; x2 is held above
        // x1 so the mid band can never be inside-out.
        const float x1 = juce::jlimit (40.0f, 1000.0f, x1Param->load());
        const float x2 = juce::jmax (x1 * 1.2f, juce::jlimit (800.0f, 12000.0f, x2Param->load()));
        if (std::abs (x1 - lastX1) > 0.5f || std::abs (x2 - lastX2) > 0.5f)
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 2; ++i)
                {
                    lp1[ch][i].makeLowpass  (sr, x1, 0.707f);
                    hp1[ch][i].makeHighpass (sr, x1, 0.707f);
                    lp2[ch][i].makeLowpass  (sr, x2, 0.707f);
                    hp2[ch][i].makeHighpass (sr, x2, 0.707f);
                }
            for (int ch = 0; ch < 2; ++ch)
                lowAp[ch].makeAllpass (sr, x2, 0.707f);
            lastX1 = x1; lastX2 = x2;
        }

        for (int b = 0; b < kNumBands; ++b)
            follower[(size_t) b].setTimes (attP[(size_t) b]->load(), relP[(size_t) b]->load());

        const int maxChunk = juce::jmax (1, bandBuf.getNumSamples());
        bool anySolo = false;
        for (int b = 0; b < kNumBands; ++b)
            anySolo = anySolo || soloP[(size_t) b]->load() > 0.5f;

        std::array<float, kNumBands> worstGr { 0.0f, 0.0f, 0.0f };
        std::array<float, kNumBands> maxIn   { 0.0f, 0.0f, 0.0f };
        std::array<float, kNumBands> maxOut  { 0.0f, 0.0f, 0.0f };

        for (int offset = 0; offset < numSamples; offset += maxChunk)
        {
            const int chunkLen = juce::jmin (maxChunk, numSamples - offset);

            // 1) Split. LR4 = two Butterworth sections in series; the low band then
            //    goes through an allpass at the UPPER crossover so all three sum
            //    flat when they are added back together.
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float* in = buffer.getReadPointer (ch) + offset;
                float* lo = bandBuf.getWritePointer (0 * 2 + ch);
                float* md = bandBuf.getWritePointer (1 * 2 + ch);
                float* hi = bandBuf.getWritePointer (2 * 2 + ch);

                for (int i = 0; i < chunkLen; ++i)
                {
                    const float x = in[i];

                    float low = lp1[ch][1].process (lp1[ch][0].process (x));
                    low = lowAp[ch].process (low);

                    const float aboveX1 = hp1[ch][1].process (hp1[ch][0].process (x));
                    const float mid = lp2[ch][1].process (lp2[ch][0].process (aboveX1));
                    const float high = hp2[ch][1].process (hp2[ch][0].process (aboveX1));

                    lo[i] = low; md[i] = mid; hi[i] = high;
                }
            }

            // 2) Compress each band. Detection is stereo-linked per band, so a
            //    hard-panned hit does not tilt the image.
            for (int b = 0; b < kNumBands; ++b)
            {
                const float thresh = threshP[(size_t) b]->load();
                const float ratio  = ratioP[(size_t) b]->load();
                const float makeup = juce::Decibels::decibelsToGain (gainP[(size_t) b]->load());

                float* l = bandBuf.getWritePointer (b * 2 + 0);
                float* r = numChannels > 1 ? bandBuf.getWritePointer (b * 2 + 1) : nullptr;

                for (int i = 0; i < chunkLen; ++i)
                {
                    const float peak = r != nullptr ? juce::jmax (std::abs (l[i]), std::abs (r[i]))
                                                    : std::abs (l[i]);
                    const float level = follower[(size_t) b].process (peak);
                    const float levelDb = juce::Decibels::gainToDecibels (level, -100.0f);
                    const float grDb = dsp::compressorGainDb (levelDb, thresh, ratio, 6.0f);
                    const float g = juce::Decibels::decibelsToGain (grDb) * makeup;

                    l[i] *= g;
                    if (r != nullptr) r[i] *= g;
                    worstGr[(size_t) b] = juce::jmin (worstGr[(size_t) b], grDb);
                    maxIn[(size_t) b]   = juce::jmax (maxIn[(size_t) b], level);
                    maxOut[(size_t) b]  = juce::jmax (maxOut[(size_t) b], level * g);
                }
            }

            // 3) Recombine. Solo listens to one band in isolation - which is the
            //    point of having it - so it bypasses the sum rather than muting the
            //    others' gain.
            for (int ch = 0; ch < numChannels; ++ch)
            {
                float* out = buffer.getWritePointer (ch) + offset;
                const float* lo = bandBuf.getReadPointer (0 * 2 + ch);
                const float* md = bandBuf.getReadPointer (1 * 2 + ch);
                const float* hi = bandBuf.getReadPointer (2 * 2 + ch);

                for (int i = 0; i < chunkLen; ++i)
                {
                    if (! anySolo)
                    {
                        out[i] = lo[i] + md[i] + hi[i];
                    }
                    else
                    {
                        float s = 0.0f;
                        if (soloP[0]->load() > 0.5f) s += lo[i];
                        if (soloP[1]->load() > 0.5f) s += md[i];
                        if (soloP[2]->load() > 0.5f) s += hi[i];
                        out[i] = s;
                    }
                }
            }
        }

        for (int b = 0; b < kNumBands; ++b)
        {
            uiGrDb[(size_t) b].store (worstGr[(size_t) b], std::memory_order_relaxed);
            uiInDb[(size_t) b].store (juce::Decibels::gainToDecibels (maxIn[(size_t) b], -100.0f), std::memory_order_relaxed);
            uiOutDb[(size_t) b].store (juce::Decibels::gainToDecibels (maxOut[(size_t) b], -100.0f), std::memory_order_relaxed);
        }
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::MultibandProcessor();
}
#endif
