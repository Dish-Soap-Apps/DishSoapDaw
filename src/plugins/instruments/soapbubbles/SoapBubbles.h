#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <vector>

namespace dishsoap
{
class SoapBubblesProcessor final : public PluginBase
{
public:
    SoapBubblesProcessor();
    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

    static constexpr int scopeSize = 360;
    std::array<std::atomic<float>, scopeSize> uiScope {};
    std::array<std::atomic<float>, 4> uiLayerEnergy {};
    std::atomic<int> uiScopeWrite { 0 }, uiActiveVoices { 0 };
    std::atomic<float> uiMotion { 0 }, uiWetEnergy { 0 };

    // For the voice display, written once a block on the audio thread: one
    // entry per voice slot, so the editor can draw the voices that are
    // really sounding.
    static constexpr int numVoices = 12;
    std::array<std::atomic<int>, numVoices> uiVoiceNote {};         // MIDI note + 1; 0 while the slot is silent
    std::array<std::atomic<int>, numVoices> uiVoiceHeld {};         // 1 while a key or the pedal holds it, 0 once it is fading out
    std::array<std::atomic<float>, numVoices> uiVoiceEnvelope {};   // its envelope, 0..1
    // Levels as plain peaks over the last block (1.0 = full scale).
    std::array<std::atomic<float>, 4> uiLayerPeak {};               // loudest single voice's share of each layer, before the filter
    std::atomic<float> uiOutPeak { 0 };                             // the output
    std::atomic<float> uiWetPeak { 0 };                             // the reverb's part of the output (after Space and Output)

private:
    enum class EnvelopeStage { off, attack, decay, sustain, release };
    struct Voice
    {
        int note = -1, channel = 1;
        float velocity = 0, envelope = 0, releaseStart = 0;
        bool keyDown = false, sustained = false;
        EnvelopeStage stage = EnvelopeStage::off;
        std::array<double, 4> phase {};
        std::array<float, 4> morph {}, level {}, detune {}, motion {};
        std::array<float, 2> filterState {}, filterBand {};
        float pan = 0, pressure = 0, timbre = 0;
        std::uint64_t age = 0;
    };
    struct DelayLine { std::vector<float> data; int write = 0; };

    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    void pullParameters();
    void handleMidi (const juce::MidiMessage&);
    void processRange (juce::AudioBuffer<float>&, int, int);
    Voice& allocateVoice();
    float oscillator (double&, float, float) const noexcept;
    float processFilter (Voice&, int, float, float, float) const noexcept;
    std::array<float, 2> processSpace (float, float) noexcept;
    static float protect (float) noexcept;

    double sr = 48000, motionPhase = 0, currentBpm = 120;
    std::array<Voice, numVoices> voices {};
    std::array<float, 16> pitchBend {}, channelPressure {}, channelTimbre {};
    std::uint64_t ageCounter = 0;
    bool sustainDown = false;
    float modWheel = 0;

    std::array<float, 4> layerMorph { 0, 1, 2, 3 };
    std::array<float, 4> layerLevel { .8f, .58f, .42f, .24f };
    std::array<int, 4> layerOctave { 0, 0, 1, -1 };
    std::array<float, 4> layerDetune { 0, 7, -9, 3 };
    std::array<float, 4> layerMotion { .12f, -.18f, .26f, -.31f };
    std::array<std::atomic<float>*, 4> morphParams {}, levelParams {}, octaveParams {};
    std::array<std::atomic<float>*, 4> detuneParams {}, layerMotionParams {};
    float attack = .65f, decay = 1.8f, sustain = .82f, release = 4.5f;
    float cutoff = 4200, resonance = .22f, filterMotion = .35f;
    float motionRate = .12f, bloom = .45f, drift = .32f, shimmer = .18f, space = .58f;
    float width = .85f, diffusion = .62f, reverb = .55f, outputDb = -14;
    int motionSync = 0;

    std::array<juce::SmoothedValue<float>, 4> morphSmooth, levelSmooth, detuneSmooth, layerMotionSmooth;
    juce::SmoothedValue<float> cutoffSmooth, resonanceSmooth, bloomSmooth, driftSmooth;
    juce::SmoothedValue<float> shimmerSmooth, spaceSmooth, widthSmooth, diffusionSmooth, reverbSmooth, outputSmooth;
    bool smoothersReady = false;
    std::array<DelayLine, 4> diffusionLines;
    std::array<float, 4> fdnState {};
    std::array<float, 2> dcInput {}, dcOutput {};
    int scopeDivider = 0;
    // Audio-thread-only: peaks gathered over one block for the ui* values.
    std::array<float, 4> blockLayerPeak {};
    float blockOutPeak = 0, blockWetPeak = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoapBubblesProcessor)
};
}
