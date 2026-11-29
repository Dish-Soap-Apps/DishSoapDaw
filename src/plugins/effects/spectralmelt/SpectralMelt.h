#pragma once

#include "core/PluginBase.h"

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <cstdint>

namespace dishsoap
{
    class SpectralMeltProcessor final : public PluginBase
    {
    public:
        static constexpr int fftOrder = 11;
        static constexpr int fftSize = 1 << fftOrder;
        static constexpr int hopSize = fftSize / 4;
        static constexpr int binCount = fftSize / 2 + 1;
        static constexpr int displayBands = 48;

        SpectralMeltProcessor();
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        double getTailLengthSeconds() const override
        { return freezeParam->load() > .5f ? std::numeric_limits<double>::infinity() : (double) tailSeconds; }
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        std::array<std::atomic<float>, displayBands> uiSpectrum {};
        std::atomic<float> uiInputLevel { 0.0f }, uiOutputLevel { 0.0f };
        std::atomic<bool> uiFrozen { false }, uiExternalSidechain { false };
        std::atomic<float> uiMotion { 0.0f };   // the formant sweep right now, -1..1 scaled by Formant Motion
        // For the editor: the input's spectrum in the same bands and on the same
        // scale as uiSpectrum (which is the melted sound), and the sidechain's level.
        std::array<std::atomic<float>, displayBands> uiSpectrumIn {};
        std::atomic<float> uiSidechainLevel { 0.0f };

    private:
        void processWetBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&);
        struct ChannelState
        {
            std::array<float, fftSize> input {}, side {}, dry {}, output {};
            std::array<float, binCount> historyMag {}, feedbackMag {}, frozenMag {}, frozenPhase {};
            bool frozenValid = false;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static float protect (float) noexcept;
        void processFrame (int channel, bool hasSidechain, bool freeze,
                           float blur, float shift, float stretch, float formant,
                           float cross, float smear, float feedback, float stereo, float motion);
        float randomBipolar() noexcept;

        juce::dsp::FFT fft { fftOrder };
        std::array<float, fftSize> window {};
        std::array<float, fftSize * 2> fftData {}, sideFftData {}, synthesis {};
        std::array<float, binCount> sourceMag {}, sourcePhase {}, shapedMag {}, shapedPhase {};
        std::array<ChannelState, 2> channels;
        int ringPosition = 0, samplesUntilFrame = hopSize, samplesReceived = 0;
        double sr = 48000.0;
        double motionPhase = 0.0;
        std::uint32_t randomState = 0x4d454c54u;
        bool wasFrozen = false;
        juce::SmoothedValue<float> mixSmooth, outputSmooth;

        std::atomic<float>* freezeParam = nullptr;
        std::atomic<float>* blurParam = nullptr;
        std::atomic<float>* shiftParam = nullptr;
        std::atomic<float>* stretchParam = nullptr;
        std::atomic<float>* formantParam = nullptr;
        std::atomic<float>* crossParam = nullptr;
        std::atomic<float>* motionParam = nullptr;
        std::atomic<float>* rateParam = nullptr;
        std::atomic<float>* smearParam = nullptr;
        std::atomic<float>* feedbackParam = nullptr;
        std::atomic<float>* stereoParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
