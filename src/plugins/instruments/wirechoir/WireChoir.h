#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace dishsoap
{
    class WireChoirProcessor final : public PluginBase
    {
    public:
        WireChoirProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        static constexpr int scopeSize = 320;
        std::array<std::atomic<float>, 24> uiKeyEnergy {};
        std::array<std::atomic<float>, scopeSize> uiScope {};
        std::atomic<int> uiScopeWrite { 0 }, uiActiveVoices { 0 }, uiCircuit { 0 };
        std::atomic<float> uiEnsembleA { 0.0f }, uiEnsembleB { 0.0f }, uiEnsembleC { 0.0f };
        std::atomic<float> uiOutputLevel { 0.0f };

        // For the editor's displays (audio thread writes, relaxed).
        // One entry per voice, so the wires and keyboard show the notes that
        // are really sounding.
        static constexpr int numVoices = 24;
        std::array<std::atomic<int>, numVoices> uiVoiceNote {};         // MIDI note + 1; 0 while the voice is silent
        std::array<std::atomic<float>, numVoices> uiVoiceEnvelope {};   // its envelope, 0..1
        // The ensemble's delay lines as they are right now: the delay time of
        // line A, line B, line C on the left and line C on the right, in
        // milliseconds, and the depth that sweeps them (Depth plus mod wheel).
        std::array<std::atomic<float>, 4> uiLineMs {};
        std::atomic<float> uiEnsembleDepthNow { 0.0f };

        enum ParameterIndex
        {
            circuit, bass16, cello8, viola8, violin4, brass, bowNoise, attack, release,
            brightness, resonance, ensembleRate, ensembleDepth, ensembleSpread, drift,
            phaser, drive, room, width, output, pitchRange, parameterCount
        };

    private:
        struct Voice
        {
            int note = -1, channel = 1;
            float velocity = 0.0f, pressure = 0.0f, timbre = 0.0f, envelope = 0.0f;
            std::array<double, 4> phase {};
            bool keyDown = false, sustained = false, releasing = false;
            std::uint64_t age = 0;
            std::uint32_t noise = 1;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParameters();
        void handleMidi (const juce::MidiMessage&);
        void processRange (juce::AudioBuffer<float>&, int, int);
        Voice& allocateVoice();
        float renderVoice (Voice&, const std::array<float, parameterCount>&) noexcept;
        static float polyBlep (float, float) noexcept;
        static float noiseSample (std::uint32_t&) noexcept;
        static float protect (float) noexcept;

        std::array<std::atomic<float>*, parameterCount> parameterPointers {};
        std::array<float, parameterCount> values {};
        std::array<juce::SmoothedValue<float>, parameterCount> smoothers;
        std::array<bool, parameterCount> smoothed {};
        std::array<Voice, numVoices> voices {};
        std::array<float, 16> pitchBend {}, channelPressure {}, channelTimbre {};
        std::uint64_t ageCounter = 0;
        bool sustainDown = false, smoothersReady = false;
        float expression = 1.0f, modWheel = 0.0f;
        double sampleRate = 48000.0, ensemblePhase = 0.0;

        std::array<std::vector<float>, 2> ensembleDelay, roomDelay;
        int ensembleWrite = 0, roomWrite = 0, scopeDivider = 0;
        std::array<float, 2> filterIc1 {}, filterIc2 {}, dcInput {}, dcOutput {}, roomState {};
        std::array<std::array<float, 4>, 2> phaserState {};
        // The circuit's voicing: a low and a high one-pole split per channel,
        // and the voicing's settings eased towards the chosen circuit so a
        // change does not click.
        std::array<float, 2> circuitLow {}, circuitHigh {}, circuitSoft {};
        std::array<float, 7> circuitNow { 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f };
        float circuitLowCoefficient = 0.03f, circuitHighCoefficient = 0.3f, circuitSoftCoefficient = 0.2f, circuitEase = 0.001f;
        bool circuitSettled = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WireChoirProcessor)
    };
}
