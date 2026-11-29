#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/EnvelopeFollower.h"
#include "dsp/Oscillator.h"
#include "dsp/Vocoder.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    class VocoderProcessor : public PluginBase
    {
    public:
        VocoderProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& state() noexcept { return apvts; }

        // For the editor's band display. uiEnvelope is the voice's level in
        // each band, as the vocoder follows it. uiOutput is the level of the
        // finished output (after Mix and Output) measured in the same bands,
        // so the two can be compared bar for bar. The output is only measured
        // while an editor is open (uiEditorsOpen), and reads zero otherwise.
        static constexpr int displayBands = dsp::VocoderBank::maxBands;
        std::array<std::atomic<float>, displayBands> uiEnvelope {}, uiOutput {};
        std::atomic<int> uiEditorsOpen { 0 };
        std::atomic<int> uiBands { 16 };
        std::atomic<float> uiModLevel { 0.0f }, uiCarrierLevel { 0.0f }, uiWetLevel { 0.0f };
        std::atomic<bool> uiExternalCarrier { false }, uiExternalSelected { false },
                          uiMidiActive { false };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        struct CarrierVoice
        {
            dsp::Oscillator saw, pulse;
            int note = -1;
            float gain = 0.0f, target = 0.0f, velocity = 0.0f, pan = 0.0f;
            uint32_t age = 0;
        };

        void noteOn (int note, float velocity) noexcept;
        void noteOff (int note) noexcept;
        void allNotesOff() noexcept;
        std::array<float, 2> renderCarrier (float waveBlend, float stereo) noexcept;
        float noise() noexcept;

        void configureOutputMeter (int bands) noexcept;

        dsp::VocoderBank vocoder;

        // Measures the output in the vocoder's own bands, for the display
        // only: nothing here is heard.
        std::array<dsp::Biquad, displayBands> meterFilters {};
        std::array<dsp::EnvelopeFollower, displayBands> meterFollowers {};
        int meterBands = 0;
        float meterFirstHz = 0.0f, meterSecondHz = 0.0f, meterFocus = 0.0f,
              meterAttack = 0.0f, meterRelease = 0.0f;
        std::array<CarrierVoice, 8> voices {};
        dsp::Oscillator droneSawL, droneSawR, dronePulseL, dronePulseR;
        dsp::Biquad consonantHp[2];
        dsp::EnvelopeFollower inputFollower, carrierFollower, wetFollower;
        juce::SmoothedValue<float> mixSmooth, outputSmooth, sensitivitySmooth;
        double sr = 44100.0;
        uint32_t voiceAge = 1, rng = 0x7a31b40du;
        int heldNotes = 0, lastDroneNote = -1;
        float lastDroneStereo = -1.0f, droneGain = 1.0f;

        std::atomic<float>* sourceP = nullptr;
        std::atomic<float>* bandsP = nullptr;
        std::atomic<float>* lowP = nullptr;
        std::atomic<float>* highP = nullptr;
        std::atomic<float>* attackP = nullptr;
        std::atomic<float>* releaseP = nullptr;
        std::atomic<float>* formantP = nullptr;
        std::atomic<float>* bandwidthP = nullptr;
        std::atomic<float>* tiltP = nullptr;
        std::atomic<float>* consonantsP = nullptr;
        std::atomic<float>* sensitivityP = nullptr;
        std::atomic<float>* waveP = nullptr;
        std::atomic<float>* pitchP = nullptr;
        std::atomic<float>* noiseP = nullptr;
        std::atomic<float>* stereoP = nullptr;
        std::atomic<float>* mixP = nullptr;
        std::atomic<float>* outputP = nullptr;
    };
}
