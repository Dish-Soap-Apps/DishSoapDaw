#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/EnvelopeFollower.h"
#include "dsp/FdnReverb.h"
#include "dsp/ImpulseResponseMailbox.h"
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace dishsoap
{
    // A guitar rig: ordered stompboxes can run before a three-stage, 4×-oversampled
    // preamp or in its effects loop, followed by an interactive tone stack, sagging
    // push-pull power stage, transformer/speaker dynamics, cabinet response and room.
    class AmpSimProcessor : public PluginBase
    {
    public:
        AmpSimProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }
        juce::Result loadCabinetIR (const juce::File&);
        juce::String getCabinetIRName() const { return irName; }
        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;
        double getTailLengthSeconds() const override;

        // The cab/mic voicing — shared with the editor so its tone curve matches.
        struct CabVoice { float hp, lp, scoopF, scoopDb, presF, presDb; };
        static CabVoice voiceFor (int cab, int mic) noexcept;

        static constexpr int pedalSlotCount = 4;
        void swapPedals (int first, int second);

        // For the editor's read-outs, each the worst of the last block:
        // how far the Sag and Power stages turned the signal down (0 = not at
        // all, 0.5 = to half), the input peak after Input trim, and the gain
        // of whichever gate is in use (1 = open; the Natural gate's expander
        // or the Tight Metal gate).
        std::atomic<float> uiSagReduction { 0.0f };
        std::atomic<float> uiPowerReduction { 0.0f };
        std::atomic<float> uiInputPeak { 0.0f }, uiGateGain { 1.0f };
        // The rate the preamp and tone stack run at (the host rate times the
        // oversampling), so the editor can draw their filters as they are.
        std::atomic<double> uiOversampledRate { 0.0 };

        // One modeled cabinet's impulse (cabinet 0-2 = 1x12, 2x12, 4x12; mic
        // 0-2), as the amp builds it: shared with the editor so its tone
        // curve includes the same cabinet the sound goes through.
        static constexpr int cabinetKernelSize = 512;
        static void makeCabinetKernel (int cabinet, int mic, double sampleRate,
                                       std::array<float, cabinetKernelSize>& kernel) noexcept;
        static float triodeShape (float x, float drive, float biasOffset, float asym) noexcept;

    private:
        struct PedalRuntime
        {
            void prepare (double sampleRate);
            void reset() noexcept;
            void setType (int type) noexcept;
            float process (int channel, int type, float input, float amount,
                           float tone, float mix, float levelDb) noexcept;

            struct Channel
            {
                std::vector<float> delay;
                int writeIndex = 0, validDelaySamples = 0;
                float envelope = 0.0f, hpInput = 0.0f, hpOutput = 0.0f;
                float toneState = 0.0f, wahLow = 0.0f, wahBand = 0.0f;
                float delayTone = 0.0f, lfoPhase = 0.0f;
                std::array<float, 4> phaserState {};
            };

            std::array<Channel, 2> channels;
            double rate = 192000.0;
            int currentType = -1;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void buildCabinetKernels();
        float processCabinetKernel (int channel, float input, int cab, int mic) noexcept;
        void processChunk (juce::AudioBuffer<float>&);
        juce::Result installCabinetIR (juce::AudioBuffer<float>, double, juce::String);

        double baseSr = 44100.0, osSr = 176400.0;
        std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;
        int preparedBlock = 1;
        juce::dsp::Convolution userCabinet;
        dsp::ImpulseResponseMailbox irMailbox;
        juce::AudioBuffer<float> irWet, savedIR;
        double irRate = 48000.0;
        juce::String irName;
        juce::SmoothedValue<float> irBlend, micBlend, cabinetGain;

        std::array<dsp::Biquad, 2> inputHP, boostHP, brightCap, interHP1, interHP2,
                                   interLP1, interLP2, interLP3, dcBlock,
                                   low, mid, high, presence, reson,
                                   cabHP1, cabHP2, cabScoop, cabPres, cabLP1, cabLP2,
                                   tightHP, deliveryHP, deliveryLP, finalDC;
        std::array<dsp::EnvelopeFollower, 2> gateEnv, gridEnv, sagEnv, speakerEnv;
        std::array<PedalRuntime, pedalSlotCount> pedals;
        std::array<float, 2> transformerState {};
        std::array<std::vector<float>, 2> roomDelay;
        std::array<float, 2> roomTone {};
        int roomWrite = 0;

        std::array<std::array<float, cabinetKernelSize>, 9> cabinetKernels {};
        std::array<std::array<float, cabinetKernelSize>, 2> cabinetHistory {};
        std::array<int, 2> cabinetWrite {};
        dsp::FdnReverb verb;                       // runs at base rate, post-cab
        bool verbWasActive = false;
        juce::SmoothedValue<float> driveGain, outLevel;
        juce::SmoothedValue<float> inputGain, tightGain, masterValue, powerValue, boostValue, biasValue, sagValue;
        std::array<juce::SmoothedValue<float>, pedalSlotCount> pedalEnabled;
        std::array<juce::SmoothedValue<float>, pedalSlotCount> pedalAmountSmooth, pedalToneSmooth, pedalMixSmooth, pedalLevelSmooth;
        dsp::EnvelopeFollower tightGateDetector;
        float gateGain = 0.0f;
        int gateHoldRemaining = 0;
        bool gateOpen = false;

        std::atomic<float>* gateParam     = nullptr;
        std::atomic<float>* channelParam  = nullptr;
        std::atomic<float>* driveParam    = nullptr;
        std::atomic<float>* boostParam    = nullptr;
        std::atomic<float>* biasParam     = nullptr;
        std::atomic<float>* sagParam      = nullptr;
        std::atomic<float>* masterParam   = nullptr;
        std::atomic<float>* powerParam    = nullptr;
        std::atomic<float>* bassParam     = nullptr;
        std::atomic<float>* midParam      = nullptr;
        std::atomic<float>* trebleParam   = nullptr;
        std::atomic<float>* presenceParam = nullptr;
        std::atomic<float>* resonParam    = nullptr;
        std::atomic<float>* cabParam      = nullptr;
        std::atomic<float>* micParam      = nullptr;
        std::atomic<float>* reverbParam   = nullptr;
        std::atomic<float>* roomParam     = nullptr;
        std::atomic<float>* levelParam    = nullptr;
        std::atomic<float>* inputParam = nullptr;
        std::atomic<float>* tightParam = nullptr;
        std::atomic<float>* gateModeParam = nullptr;
        std::atomic<float>* gateHoldParam = nullptr;
        std::atomic<float>* gateReleaseParam = nullptr;
        std::atomic<float>* cabSourceParam = nullptr;
        std::atomic<float>* cabLowParam = nullptr;
        std::atomic<float>* cabHighParam = nullptr;
        std::atomic<float>* micBlendParam = nullptr;
        std::atomic<float>* cabGainParam = nullptr;
        std::array<std::atomic<float>*, pedalSlotCount> pedalEnabledParam {};
        std::array<std::atomic<float>*, pedalSlotCount> pedalTypeParam {};
        std::array<std::atomic<float>*, pedalSlotCount> pedalWhereParam {};
        std::array<std::atomic<float>*, pedalSlotCount> pedalAmountParam {};
        std::array<std::atomic<float>*, pedalSlotCount> pedalToneParam {};
        std::array<std::atomic<float>*, pedalSlotCount> pedalMixParam {};
        std::array<std::atomic<float>*, pedalSlotCount> pedalLevelParam {};
    };
}
