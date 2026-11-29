#pragma once

#include "core/PluginBase.h"
#include "dsp/KeyboardModels.h"

#include <array>
#include <atomic>
#include <vector>

namespace dishsoap
{
    class OrganProcessor final : public PluginBase
    {
    public:
        OrganProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        // What the editor draws. The scope is the left output, one point every
        // `scopeDecimation` samples. uiHornTurn and uiDrumTurn are how far
        // round the cabinet's two rotors are, 0 to 1 of a turn, kept in step
        // with the speeds the cabinet is really running at.
        static constexpr int scopeSize = 320, scopeDecimation = 8;
        std::array<std::atomic<float>, scopeSize> uiScope {};
        std::atomic<int> uiScopeWrite { 0 }, uiActiveVoices { 0 };
        std::atomic<float> uiHornHz { 0 }, uiDrumHz { 0 }, uiEnergy { 0 }, uiScanner { 0 };
        std::atomic<float> uiHornTurn { 0 }, uiDrumTurn { 0 };

    private:
        struct Voice
        {
            int note = -1, channel = 1; float velocity = 0, envelope = 0, click = 0, percussion = 0;
            bool keyDown = false, sustained = false, releasing = false, percussionEnabled = false;
            std::uint64_t age = 0; std::uint32_t noise = 1;
        };
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParameters();
        void handleMidi (const juce::MidiMessage&);
        void processRange (juce::AudioBuffer<float>&, int, int);
        Voice& allocateVoice();
        float wheel (int midiNote, int channel) const noexcept;
        static float protect (float) noexcept;

        double sr = 48000, sampleClock = 0;
        std::array<Voice, 16> voices {};
        std::array<float, 16> pitchBend {};
        std::array<double, 16> wheelClock {};
        std::array<double, 16> wheelSpeed {};
        std::array<juce::SmoothedValue<float>, 16> bendSmooth;
        std::uint64_t ageCounter = 0;
        bool sustainDown = false;
        std::array<float, 9> drawbars { .8f,0,.8f,.35f,0,.18f,0,0,.08f };
        std::array<std::atomic<float>*, 9> drawbarParams {};
        bool foldback = true;
        float click = .18f, leakage = .012f, percussion = .3f;
        int percussionHarmonic = 1, percussionDecay = 0, percussionVolume = 0, scanner = 2, rotary = 1;
        float expression = .8f, expressionCc = 1, drive = .18f, tone = 14000, rotaryMix = .8f, width = .8f, outputDb = -10;
        std::array<juce::SmoothedValue<float>, 9> drawbarSmooth;
        juce::SmoothedValue<float> expressionSmooth, driveSmooth, toneSmooth, rotaryMixSmooth, widthSmooth, outputSmooth;
        bool smoothersReady = false;
        dsp::keys::RotarySpeaker rotarySpeaker;
        std::vector<float> scannerDelay;
        int scannerWrite = 0, scopeDivider = 0;
        double scannerPhase = 0;
        std::array<float, 2> toneState {}, dcInput {}, dcOutput {};
        float uiPeak = 0;
        double hornTurn = 0, drumTurn = 0;   // display only: the rotors' angles, in turns
    };
}
