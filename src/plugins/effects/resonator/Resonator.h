#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace dishsoap
{
    class ResonatorProcessor final : public PluginBase
    {
    public:
        static constexpr int maximumVoices = 8;
        static constexpr int modeCount = 8;

        ResonatorProcessor();

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        std::array<std::atomic<float>, modeCount> uiModeEnergy {};
        std::atomic<float> uiRootHz { 110.0f };
        std::atomic<float> uiInputLevel { 0.0f };
        std::atomic<float> uiOutputLevel { 0.0f };
        std::atomic<int> uiActiveVoices { 3 };
        std::atomic<bool> uiMidiActive { false };

    private:
        struct ModeState
        {
            std::array<float, 2> y1 {};
            std::array<float, 2> y2 {};
            // Double: rounded to float, a1 and r2 near their limits can put a low mode
            // a few cents out (up to about 5 at the 32.7 Hz lowest root).
            double a1 = 0.0;
            double r2 = 0.0;
            float inputGain = 0.0f;
            float weight = 0.0f;
        };

        struct Voice
        {
            std::array<ModeState, modeCount> modes;
            int note = -1;
            bool defaultVoice = false;
            bool keyDown = false;
            bool sustained = false;
            float velocity = 1.0f;
            float gain = 0.0f;
            float target = 0.0f;
            float pluckImpulse = 0.0f;
            float pan = 0.0f;
            std::uint32_t age = 0;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static float protect (float sample) noexcept;
        static std::array<int, 3> chordIntervals (int chord) noexcept;
        void resetVoice (Voice&) noexcept;
        void configureDefaultVoices (int root, int chord) noexcept;
        void updateVoiceTuning (Voice&, int material, float decay, float damping,
                                float brightness, float inharmonicity, float coupling,
                                float body) noexcept;
        void noteOn (int note, float velocity, float pluck) noexcept;
        void noteOff (int note) noexcept;
        void sustainChanged (bool down) noexcept;
        void allNotesOff() noexcept;
        void restoreDefaultsIfIdle() noexcept;
        bool hasMidiNotes() const noexcept;
        void resetSmoother (juce::SmoothedValue<float>&, float value, double seconds);

        double sr = 48000.0;
        std::array<Voice, maximumVoices> voices;
        std::array<float, 2> previousInput {};
        std::array<float, 2> dcInput {};
        std::array<float, 2> dcOutput {};
        std::uint32_t voiceAge = 1;
        bool sustainDown = false;
        bool midiMode = false;
        int lastDefaultRoot = -1;
        int lastDefaultChord = -1;
        int coefficientCountdown = 0;

        juce::SmoothedValue<float> decaySmooth, dampingSmooth, brightnessSmooth;
        juce::SmoothedValue<float> inharmonicSmooth, couplingSmooth, strikeSmooth;
        juce::SmoothedValue<float> bodySmooth, driveSmooth, stereoSmooth;
        juce::SmoothedValue<float> pluckSmooth, mixSmooth, outputSmooth;

        std::atomic<float>* materialParam = nullptr;
        std::atomic<float>* rootParam = nullptr;
        std::atomic<float>* chordParam = nullptr;
        std::atomic<float>* decayParam = nullptr;
        std::atomic<float>* dampingParam = nullptr;
        std::atomic<float>* brightnessParam = nullptr;
        std::atomic<float>* inharmonicParam = nullptr;
        std::atomic<float>* couplingParam = nullptr;
        std::atomic<float>* strikeParam = nullptr;
        std::atomic<float>* bodyParam = nullptr;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* stereoParam = nullptr;
        std::atomic<float>* pluckParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
    };
}
