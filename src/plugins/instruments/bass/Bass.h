#pragma once

#include "core/PluginBase.h"
#include "dsp/Oscillator.h"
#include "dsp/StateVariableFilter.h"

#include <array>
#include <atomic>
#include <vector>

namespace dishsoap
{
    class BassProcessor final : public PluginBase
    {
    public:
        BassProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        // What the editor draws. The scope is the left output, one point every
        // `scopeDecimation` samples. uiEnergy is the output peak; uiHarmonics
        // is the peak of the growl harmonics as they reach the output (after
        // the amp envelope, velocity and output gain, so it is silent when no
        // note sounds); uiCutoff is the frequency the filter is running at,
        // with its envelope and aftertouch; uiFundamental is the note's pitch.
        static constexpr int scopeSize = 384, scopeDecimation = 8;
        std::array<std::atomic<float>, scopeSize> uiScope {};
        std::atomic<int> uiScopeWrite { 0 }, uiNote { -1 };
        std::atomic<float> uiEnergy { 0 }, uiFundamental { 0 }, uiHarmonics { 0 }, uiPressure { 0 };
        std::atomic<float> uiCutoff { 0 };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParameters();
        void handleMidi (const juce::MidiMessage&);
        void processRange (juce::AudioBuffer<float>&, int, int);
        int selectNote() const noexcept;
        void beginNote (int, float, bool);
        void releaseNote();
        static float protect (float) noexcept;

        double sr = 48000.0;
        dsp::Oscillator oscillator1, oscillator2, subOscillator;
        dsp::StateVariableFilter filter;
        juce::ADSR ampEnvelope, filterEnvelope, pluckEnvelope;
        std::array<bool, 128> held {}, sustained {};
        std::array<std::uint32_t, 128> noteOrder {};
        std::array<float, 128> noteVelocity {};
        std::uint32_t orderCounter = 0, randomState = 0x42535331u;
        int activeNote = -1, currentChannel = 1;
        bool sustainDown = false, gateOpen = false;
        float targetHz = 55, currentHz = 55, pitchBend = 0, pressure = 0, modWheel = 0;
        float punchPhase = 0, punchAge = 1, pickState = 0, bodyState = 0, growlState = 0;
        double chorusPhase = 0.0;
        float stereoState = 0, dcInput = 0, dcOutput = 0, lastEnergy = 0;
        std::vector<float> stereoDelay;
        int stereoWrite = 0, scopeDivider = 0;

        int wave = 2, subOctave = 0, priority = 0;
        bool legato = true, phaseLock = true;
        float sub = .55f, detune = 4, glide = 65;
        float attack = .002f, decay = .18f, sustain = .82f, release = .16f;
        float cutoff = 1150, resonance = .2f, filterAmount = .55f, filterDecay = .24f;
        float drive = .18f, growl = .18f, growlTone = 620;
        float pluck = .1f, pickTone = 3200, punch = .28f, body = .22f, velocityAmount = .72f;
        float width = .12f, chorus = .05f, outputDb = -8;
        bool smoothersReady = false;
        juce::SmoothedValue<float> subSmooth, detuneSmooth, cutoffSmooth, resonanceSmooth;
        juce::SmoothedValue<float> filterAmountSmooth, driveSmooth, growlSmooth, growlToneSmooth;
        juce::SmoothedValue<float> widthSmooth, chorusSmooth, outputDbSmooth;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BassProcessor)
    };
}
