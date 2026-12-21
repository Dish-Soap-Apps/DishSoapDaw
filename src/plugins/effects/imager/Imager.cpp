#include "Imager.h"
#include "ImagerEditor.h"
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout ImagerProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "wlo", 1 }, "Low Width",
                   NormalisableRange<float> (0.0f, 2.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "wmid", 1 }, "Mid Width",
                   NormalisableRange<float> (0.0f, 2.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "whi", 1 }, "High Width",
                   NormalisableRange<float> (0.0f, 2.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "xlo", 1 }, "Low/Mid Split",
                   NormalisableRange<float> (60.0f, 1000.0f, 1.0f, 0.4f), 250.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "xhi", 1 }, "Mid/High Split",
                   NormalisableRange<float> (1000.0f, 12000.0f, 1.0f, 0.4f), 3000.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "gain", 1 }, "Gain",
                   NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "mono", 1 }, "Mono", StringArray { "Stereo", "Mono" }, 0));
        // Appended studio utility controls (preserving legacy parameter indices 0..6).
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "balance", 1 }, "Balance",
                   NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f));
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "invert_l", 1 }, "Invert L", false));
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "invert_r", 1 }, "Invert R", false));
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "swap_lr", 1 }, "Swap L/R", false));
        return l;
    }

    ImagerProcessor::ImagerProcessor()
        : PluginBase ("Dish Soap Imager", layout(), false)
    {
        wLoParam     = apvts.getRawParameterValue ("wlo");
        wMidParam    = apvts.getRawParameterValue ("wmid");
        wHiParam     = apvts.getRawParameterValue ("whi");
        xLoParam     = apvts.getRawParameterValue ("xlo");
        xHiParam     = apvts.getRawParameterValue ("xhi");
        gainParam    = apvts.getRawParameterValue ("gain");
        monoParam    = apvts.getRawParameterValue ("mono");
        balanceParam = apvts.getRawParameterValue ("balance");
        invertLParam = apvts.getRawParameterValue ("invert_l");
        invertRParam = apvts.getRawParameterValue ("invert_r");
        swapLRParam  = apvts.getRawParameterValue ("swap_lr");

        factoryPresets = {
            { "Bass Mono",   { { "wlo", 0.0f }, { "wmid", 1.0f }, { "whi", 1.3f }, { "xlo", 150.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Wide Highs",  { { "wlo", 1.0f }, { "wmid", 1.2f }, { "whi", 1.7f }, { "xlo", 250.0f }, { "xhi", 4000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Narrow",      { { "wlo", 0.6f }, { "wmid", 0.6f }, { "whi", 0.6f }, { "xlo", 250.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Mono Check",  { { "wlo", 1.0f }, { "wmid", 1.0f }, { "whi", 1.0f }, { "xlo", 250.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 1.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Init",        { { "wlo", 1.0f }, { "wmid", 1.0f }, { "whi", 1.0f }, { "xlo", 250.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            // -- Mix-bus safe --
            { "Master Glue", { { "wlo", 0.8f }, { "wmid", 1.05f }, { "whi", 1.25f }, { "xlo", 120.0f }, { "xhi", 3500.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Sub Tight",   { { "wlo", 0.0f }, { "wmid", 1.0f }, { "whi", 1.1f }, { "xlo", 100.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            // -- Wide --
            { "Big Wide",    { { "wlo", 0.7f }, { "wmid", 1.4f }, { "whi", 1.8f }, { "xlo", 180.0f }, { "xhi", 2500.0f }, { "gain", -1.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Pad Spread",  { { "wlo", 1.0f }, { "wmid", 1.5f }, { "whi", 1.6f }, { "xlo", 300.0f }, { "xhi", 2000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Drum Overheads", { { "wlo", 0.5f }, { "wmid", 1.2f }, { "whi", 1.5f }, { "xlo", 200.0f }, { "xhi", 4000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            // -- Focus --
            { "Lead Focus",  { { "wlo", 0.8f }, { "wmid", 0.7f }, { "whi", 1.1f }, { "xlo", 200.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Vinyl Safe",  { { "wlo", 0.0f }, { "wmid", 0.9f }, { "whi", 1.0f }, { "xlo", 300.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            // -- Utility --
            { "Polarity Fix L", { { "wlo", 1.0f }, { "wmid", 1.0f }, { "whi", 1.0f }, { "xlo", 250.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 1.0f }, { "invert_r", 0.0f }, { "swap_lr", 0.0f } } },
            { "Swap Channels",  { { "wlo", 1.0f }, { "wmid", 1.0f }, { "whi", 1.0f }, { "xlo", 250.0f }, { "xhi", 3000.0f }, { "gain", 0.0f }, { "mono", 0.0f }, { "balance", 0.0f }, { "invert_l", 0.0f }, { "invert_r", 0.0f }, { "swap_lr", 1.0f } } },
        };
    }

    juce::AudioProcessorEditor* ImagerProcessor::createEditor() { return new ImagerEditor (*this); }

    void ImagerProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        for (auto& x : xo) x.reset();
        lastXLo = lastXHi = -1.0f;
        corrSmoothed = 1.0f;
        const bool mono = monoParam->load() > 0.5f;
        wLoS.reset  (sampleRate, 0.02); wLoS.setCurrentAndTargetValue  (mono ? 0.0f : wLoParam->load());
        wMidS.reset (sampleRate, 0.02); wMidS.setCurrentAndTargetValue (mono ? 0.0f : wMidParam->load());
        wHiS.reset  (sampleRate, 0.02); wHiS.setCurrentAndTargetValue  (mono ? 0.0f : wHiParam->load());
        gainS.reset (sampleRate, 0.02); gainS.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (gainParam->load()));
        balanceS.reset (sampleRate, 0.02);  balanceS.setCurrentAndTargetValue (balanceParam->load());
        invLS.reset    (sampleRate, 0.005); invLS.setCurrentAndTargetValue    (invertLParam->load() > 0.5f ? -1.0f : 1.0f);
        invRS.reset    (sampleRate, 0.005); invRS.setCurrentAndTargetValue    (invertRParam->load() > 0.5f ? -1.0f : 1.0f);
        swapS.reset    (sampleRate, 0.005); swapS.setCurrentAndTargetValue    (swapLRParam->load()  > 0.5f ?  1.0f : 0.0f);
        for (auto& v : scopeInL) v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : scopeInR) v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : scopeL) v.store (0.0f, std::memory_order_relaxed);
        for (auto& v : scopeR) v.store (0.0f, std::memory_order_relaxed);
        scopeWrite.store (0, std::memory_order_relaxed);
        uiCorrValid.store (false, std::memory_order_relaxed);
    }

    void ImagerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        sanitiseAudioInput (buffer);
        juce::ScopedNoDenormals noDenormals;

        const bool mono = monoParam->load() > 0.5f;
        wLoS.setTargetValue  (mono ? 0.0f : wLoParam->load());
        wMidS.setTargetValue (mono ? 0.0f : wMidParam->load());
        wHiS.setTargetValue  (mono ? 0.0f : wHiParam->load());
        gainS.setTargetValue (juce::Decibels::decibelsToGain (gainParam->load()));
        balanceS.setTargetValue (balanceParam->load());
        invLS.setTargetValue    (invertLParam->load() > 0.5f ? -1.0f : 1.0f);
        invRS.setTargetValue    (invertRParam->load() > 0.5f ? -1.0f : 1.0f);
        swapS.setTargetValue    (swapLRParam->load()  > 0.5f ?  1.0f : 0.0f);

        const int numSamples = buffer.getNumSamples();

        if (buffer.getNumChannels() < 2)
        {
            for (int n = 0; n < numSamples; ++n)
                buffer.setSample (0, n, buffer.getSample (0, n) * invLS.getNextValue() * gainS.getNextValue());
            return;
        }

        const float xLo = xLoParam->load();
        const float xHi = juce::jmax (xLo + 50.0f, xHiParam->load());
        if (std::abs (xLo - lastXLo) > 0.5f || std::abs (xHi - lastXHi) > 0.5f)
        {
            for (auto& x : xo) x.design (sr, xLo, xHi);
            lastXLo = xLo; lastXHi = xHi;
        }

        double sLR = 0.0, sLL = 0.0, sRR = 0.0;

        for (int n = 0; n < numSamples; ++n)
        {
            const float wLo = wLoS.getNextValue(), wMid = wMidS.getNextValue(), wHi = wHiS.getNextValue();
            const float g = gainS.getNextValue();
            const float bal = balanceS.getNextValue();
            const float invL = invLS.getNextValue(), invR = invRS.getNextValue();
            const float sw = swapS.getNextValue();

            const float rawL = buffer.getSample (0, n), rawR = buffer.getSample (1, n);
            const float swappedL = rawL + sw * (rawR - rawL);
            const float swappedR = rawR + sw * (rawL - rawR);
            const float inL = swappedL * invL;
            const float inR = swappedR * invR;

            float loL, midL, hiL, loR, midR, hiR;
            xo[0].split (inL, loL, midL, hiL);
            xo[1].split (inR, loR, midR, hiR);

            // Per-band mid/side width, then recombine.
            auto band = [] (float L, float R, float w, float& outL, float& outR)
            {
                const float m = 0.5f * (L + R), s = 0.5f * (L - R) * w;
                outL = m + s; outR = m - s;
            };
            float l0, r0, l1, r1, l2, r2;
            band (loL, loR, wLo, l0, r0);
            band (midL, midR, wMid, l1, r1);
            band (hiL, hiR, wHi, l2, r2);

            const float balL = bal > 0.0f ? 1.0f - bal : 1.0f;
            const float balR = bal < 0.0f ? 1.0f + bal : 1.0f;
            const float outL = (l0 + l1 + l2) * g * balL;
            const float outR = (r0 + r1 + r2) * g * balR;
            buffer.setSample (0, n, outL);
            buffer.setSample (1, n, outR);

            sLR += (double) outL * outR; sLL += (double) outL * outL; sRR += (double) outR * outR;

            const int w = scopeWrite.load (std::memory_order_relaxed);
            scopeInL[(size_t) w].store (rawL, std::memory_order_relaxed);
            scopeInR[(size_t) w].store (rawR, std::memory_order_relaxed);
            scopeL[(size_t) w].store (outL, std::memory_order_relaxed);
            scopeR[(size_t) w].store (outR, std::memory_order_relaxed);
            scopeWrite.store ((w + 1) % scopeN, std::memory_order_relaxed);
        }

        // Correlation needs sound to measure: below about -80 dB there is
        // none, and the reading is held and marked as not valid.
        const bool audible = numSamples > 0 && (sLL + sRR) / (double) numSamples > 1.0e-8;
        if (audible)
        {
            const double denom = std::sqrt (sLL * sRR) + 1.0e-9;
            const float corr = (float) juce::jlimit (-1.0, 1.0, sLR / denom);
            corrSmoothed = corrSmoothed * 0.8f + corr * 0.2f;
            uiCorr.store (corrSmoothed, std::memory_order_relaxed);
        }
        uiCorrValid.store (audible, std::memory_order_relaxed);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ImagerProcessor();
}
#endif
