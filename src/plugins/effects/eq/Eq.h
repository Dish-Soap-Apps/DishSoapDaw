#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/DynamicEq.h"
#include "dsp/EnvelopeFollower.h"
#include "dsp/SpectrumAnalyser.h"

namespace dishsoap
{
    namespace eq
    {
        static constexpr int kNumBands = 5;

        enum class BandType { lowShelf = 0, peak, notch, highShelf };
        enum class BandMode { stereo = 0, mid, side };

        struct BandSpec { const char* id; const char* name; BandType type; float defFreq; };

        // A classic 5-band layout: low shelf · 3 peaks · high shelf.
        static const BandSpec kBands[kNumBands] = {
            { "b0", "Low",   BandType::lowShelf,    80.0f },
            { "b1", "Low Mid", BandType::peak,       250.0f },
            { "b2", "Mid",   BandType::peak,      1000.0f },
            { "b3", "High Mid", BandType::peak,      4000.0f },
            { "b4", "High",  BandType::highShelf, 12000.0f },
        };
    }

    // A 5-band parametric EQ with a graphical, draggable editor (EqEditor).
    class EqProcessor : public PluginBase
    {
    public:
        EqProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;

        // ── Read/write band params (used by the editor) ──────────────────────
        float  bandFreq (int b) const noexcept { return freqP[(size_t) b]->load(); }
        float  bandGain (int b) const noexcept { return gainP[(size_t) b]->load(); }
        float  bandQ    (int b) const noexcept { return qP[(size_t) b]->load(); }
        float  bandDynamicRange (int b) const noexcept { return dynRangeP[(size_t) b]->load(); }
        float  bandThreshold (int b) const noexcept { return thresholdP[(size_t) b]->load(); }
        eq::BandType bandType (int b) const noexcept
        {
            return static_cast<eq::BandType> (juce::jlimit (0, 3, (int) typeP[(size_t) b]->load()));
        }
        eq::BandMode bandMode (int b) const noexcept
        {
            return static_cast<eq::BandMode> (juce::jlimit (0, 2, (int) modeP[(size_t) b]->load()));
        }
        float  bandDynamicGain (int b) const noexcept
        {
            return uiDynamicGain[(size_t) b].load (std::memory_order_relaxed);
        }
        float  bandDetectorLevel (int b) const noexcept
        {
            return uiDetectorDb[(size_t) b].load (std::memory_order_relaxed);
        }

        // Dedicated high-pass / low-pass handles remain separate from the five
        // switchable tone bands because mix cuts are reached for constantly.
        // 20 Hz / 20 kHz mean OFF.
        float hpFreq()  const noexcept { return hpP->load(); }
        float lpFreq()  const noexcept { return lpP->load(); }
        bool  hpSteep() const noexcept { return hpSlopeP->load() > 0.5f; }
        bool  lpSteep() const noexcept { return lpSlopeP->load() > 0.5f; }
        double currentSampleRate() const noexcept { return sr; }

        void setBandFreq (int b, float hz);
        void setBandGain (int b, float db);
        void setBandQ    (int b, float q);
        void setHpFreq (float hz);
        void setLpFreq (float hz);
        void toggleHpSlope();
        void toggleLpSlope();

        // The spectrum of the sound going in, and of the sound coming out.
        // Both are fed the same samples' worth every block, so they stay in
        // step with each other.
        dsp::SpectrumAnalyser& spectrum() noexcept { return analyser; }
        dsp::SpectrumAnalyser& spectrumAfter() noexcept { return analyserOut; }
        std::atomic<bool> uiExternalSidechain { false };
        juce::AudioProcessorValueTreeState& state() noexcept { return apvts; }

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        std::atomic<float>* freqP[eq::kNumBands] {};
        std::atomic<float>* gainP[eq::kNumBands] {};
        std::atomic<float>* qP[eq::kNumBands] {};
        std::atomic<float>* dynRangeP[eq::kNumBands] {};
        std::atomic<float>* thresholdP[eq::kNumBands] {};
        std::atomic<float>* attackP[eq::kNumBands] {};
        std::atomic<float>* releaseP[eq::kNumBands] {};
        std::atomic<float>* typeP[eq::kNumBands] {};
        std::atomic<float>* modeP[eq::kNumBands] {};

        dsp::Biquad bands[2][eq::kNumBands];
        dsp::Biquad detectors[2][eq::kNumBands];
        dsp::EnvelopeFollower followers[eq::kNumBands];
        bool dynamicActive[eq::kNumBands] {};
        int lastBandType[eq::kNumBands] { -1, -1, -1, -1, -1 };
        int lastBandMode[eq::kNumBands] { -1, -1, -1, -1, -1 };
        std::array<std::atomic<float>, eq::kNumBands> uiDynamicGain {};
        std::array<std::atomic<float>, eq::kNumBands> uiDetectorDb {};
        // Two stages each: one gives 12 dB/oct, cascading both gives 24.
        dsp::Biquad hp[2][2], lp[2][2];
        std::atomic<float>* hpP = nullptr;
        std::atomic<float>* lpP = nullptr;
        std::atomic<float>* hpSlopeP = nullptr;
        std::atomic<float>* lpSlopeP = nullptr;
        std::atomic<float>* outputP = nullptr;
        dsp::SpectrumAnalyser analyser;       // before the EQ
        dsp::SpectrumAnalyser analyserOut;    // after it (display only)
        double sr = 44100.0;
        bool identityBypass = false;
        int coefficientPhase = 0;
        std::array<eq::BandMode, eq::kNumBands> processingModes {};

        // Parameter smoothing: coefficients refresh per 32-sample sub-block from
        // these, so fast freq/gain automation sweeps cleanly instead of stepping
        // once per buffer (audible zipper).
        juce::SmoothedValue<float> fS[eq::kNumBands], gS[eq::kNumBands], qS[eq::kNumBands];
        juce::SmoothedValue<float> outputS;
    };
}
