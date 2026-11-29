#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/Dynamics.h"
#include "dsp/EnvelopeFollower.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // Three-band compressor. The single-band Compressor turns the WHOLE mix
    // down when the kick hits; this one lets the low band duck while the vocal
    // and the cymbals carry on, which is the entire reason multiband exists.
    //
    // Crossovers are Linkwitz-Riley 4th order (two cascaded Butterworth
    // sections), because LR is the one crossover whose bands sum FLAT rather
    // than with a bump at the crossing point. There is one wrinkle that catches
    // everyone: with two crossovers in series the low band leaves as LP1 while
    // mid+high leave as HP1 * (LP2+HP2), and (LP2+HP2) is an allpass. So the
    // low band has to go through that SAME allpass or the two halves meet with
    // a phase error. It is one SECOND-order section, not two - an LR4 pair sums
    // to a second-order allpass, and cascading two applies twice the phase the
    // other bands actually picked up. (DspTests pins both facts down; the
    // doubled version passed a lazier test and failed this one.)
    class MultibandProcessor : public PluginBase
    {
    public:
        static constexpr int kNumBands = 3;

        MultibandProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // Per-band gain reduction for the editor (dB, <= 0). Relaxed atomics:
        // a torn read on a meter is harmless.
        std::array<std::atomic<float>, kNumBands> uiGrDb {};
        // Per-band level in dB, for setting Threshold by eye. In: the level
        // the band's compressor measures and compares with its threshold.
        // Out: that level after the gain reduction and the band's Gain.
        std::array<std::atomic<float>, kNumBands> uiInDb {};
        std::array<std::atomic<float>, kNumBands> uiOutDb {};

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        // Two crossover points, four filter stages each (2 sections x 2 channels).
        dsp::Biquad lp1[2][2], hp1[2][2], lp2[2][2], hp2[2][2];
        dsp::Biquad lowAp[2];         // ONE section per channel - see above
        float lastX1 = -1.0f, lastX2 = -1.0f;

        std::array<dsp::EnvelopeFollower, kNumBands> follower;
        juce::AudioBuffer<float> bandBuf;   // kNumBands * 2 channels

        double sr = 44100.0;

        std::atomic<float>* x1Param = nullptr;
        std::atomic<float>* x2Param = nullptr;
        std::array<std::atomic<float>*, kNumBands> threshP {}, ratioP {}, attP {}, relP {}, gainP {}, soloP {};
    };
}
