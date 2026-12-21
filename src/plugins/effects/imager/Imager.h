#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // Multiband stereo imager. Splits into Low / Mid / High with Linkwitz-Riley
    // crossovers and sets the mid-side width of each band independently — so you
    // can mono the bass (Low width 0, vinyl/club-safe) while widening the highs.
    // Plus output Gain and a Mono fold. Publishes the L/R sound going in and
    // coming out for the goniometer, and the output's phase correlation for
    // the mono-compatibility meter.
    class ImagerProcessor : public PluginBase
    {
    public:
        ImagerProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        static constexpr int scopeN = 256;
        std::array<std::atomic<float>, scopeN> scopeInL {}, scopeInR {};   // the sound going in
        std::array<std::atomic<float>, scopeN> scopeL {}, scopeR {};       // the sound coming out
        std::atomic<int>   scopeWrite { 0 };
        std::atomic<float> uiCorr { 1.0f };           // phase correlation of the output, -1..+1
        // False while the output is silent: there is nothing to correlate, so
        // the meter says so instead of reading 0.
        std::atomic<bool>  uiCorrValid { false };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        // Per-channel Linkwitz-Riley (LR4) 3-band splitter.
        struct XOver
        {
            dsp::Biquad lpLoA, lpLoB, hpLoA, hpLoB, lpHiA, lpHiB, hpHiA, hpHiB, loAp;
            void reset() { for (auto* f : { &lpLoA,&lpLoB,&hpLoA,&hpLoB,&lpHiA,&lpHiB,&hpHiA,&hpHiB,&loAp }) f->reset(); }
            void design (double srate, float xLo, float xHi)
            {
                lpLoA.makeLowpass  (srate, xLo, 0.707f); lpLoB.makeLowpass  (srate, xLo, 0.707f);
                hpLoA.makeHighpass (srate, xLo, 0.707f); hpLoB.makeHighpass (srate, xLo, 0.707f);
                lpHiA.makeLowpass  (srate, xHi, 0.707f); lpHiB.makeLowpass  (srate, xHi, 0.707f);
                hpHiA.makeHighpass (srate, xHi, 0.707f); hpHiB.makeHighpass (srate, xHi, 0.707f);
                // The mid+hi pair acquire an LR4 phase rotation at xHi that the
                // low band never sees; run the low band through the matching
                // 2nd-order allpass so all three recombine flat.
                loAp.makeAllpass (srate, xHi, 0.707f);
            }
            void split (float x, float& lo, float& mid, float& hi) noexcept
            {
                lo = loAp.process (lpLoB.process (lpLoA.process (x)));
                const float hp = hpLoB.process (hpLoA.process (x));
                mid = lpHiB.process (lpHiA.process (hp));
                hi  = hpHiB.process (hpHiA.process (hp));
            }
        };

        double sr = 44100.0;
        XOver xo[2];
        float lastXLo = -1.0f, lastXHi = -1.0f;
        float corrSmoothed = 1.0f;
        juce::SmoothedValue<float> wLoS, wMidS, wHiS, gainS, balanceS;
        juce::SmoothedValue<float> invLS, invRS, swapS;

        std::atomic<float>* wLoParam     = nullptr;
        std::atomic<float>* wMidParam    = nullptr;
        std::atomic<float>* wHiParam     = nullptr;
        std::atomic<float>* xLoParam     = nullptr;
        std::atomic<float>* xHiParam     = nullptr;
        std::atomic<float>* gainParam    = nullptr;
        std::atomic<float>* monoParam    = nullptr;
        std::atomic<float>* balanceParam = nullptr;
        std::atomic<float>* invertLParam = nullptr;
        std::atomic<float>* invertRParam = nullptr;
        std::atomic<float>* swapLRParam  = nullptr;
    };
}
