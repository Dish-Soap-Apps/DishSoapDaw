#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <vector>

namespace dishsoap
{
class DroneMachineProcessor final : public PluginBase
{
public:
    DroneMachineProcessor();
    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

    static constexpr int scopeSize = 384;
    std::array<std::atomic<float>, scopeSize> uiScope {};
    std::array<std::atomic<float>, 4> uiEngineEnergy {}, uiOrbit {};
    std::atomic<int> uiScopeWrite { 0 }, uiAnchorNote { 48 };
    std::atomic<float> uiFeedbackEnergy { 0 }, uiMasterEnergy { 0 };
    // The peak of what leaves the plug-in, as a gain (1 = 0 dBFS), falling
    // back between blocks; and uiOrbit above is each engine's place in its
    // motion cycle, 0 to 1.
    std::atomic<float> uiOutputPeak { 0 };

private:
    struct Engine
    {
        double phase = 0, subPhase = 0, motionPhase = 0;
        float noise = 0, noiseTarget = 0, noiseCounter = 0;
        std::uint32_t random = 1;
    };
    struct FilterState { float ic1 = 0, ic2 = 0; };
    struct DelayLine { std::vector<float> data; int write = 0; };

    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    void pullParameters();
    void handleMidi (const juce::MidiMessage&);
    // Projects saved before "Play" existed keep the free-running drone they had.
    float valueForParameterMissingFromState (const juce::String& paramID,
                                             float defaultValue) const override
    {
        return paramID == "playMode" ? 1.0f : defaultValue;
    }
    void processRange (juce::AudioBuffer<float>&, int, int);
    int selectedAnchor() const noexcept;
    float quantizedTune (float) const noexcept;
    float renderEngine (int, float, float, float) noexcept;
    float filter (FilterState&, float, float, float) const noexcept;
    std::array<float, 2> processSpace (float, float) noexcept;
    void clearFeedback() noexcept;
    static float protect (float) noexcept;

    double sr = 48000, currentBpm = 120;
    std::array<Engine, 4> engines {};
    std::array<bool, 128> held {};
    // Play mode 0 = while notes (or the sustain pedal) hold it, 1 = always.
    // The gate fades the engines in and out; the chamber still rings out.
    int playMode = 0, heldCount = 0, sustainedCount = 0;
    bool sustainDown = false;
    std::array<bool, 128> sustained {};
    float gate = 0, gateRise = 0, gateFall = 0;
    std::array<std::uint32_t, 128> noteOrder {};
    std::uint32_t orderCounter = 0;
    float pitchBend = 0, pressure = 0, modWheel = 0;
    int baseNote = 48, anchorMode = 0, scale = 1, motionSync = 0;
    bool anchorHold = true;
    float anchorCurrent = 48, anchorTarget = 48, anchorGlide = .4f;

    std::array<bool, 4> engineOn { true, true, true, true };
    std::array<int, 4> engineTexture { 0, 1, 4, 5 };
    std::array<float, 4> engineTune { 0, 7, 12, -12 };
    std::array<float, 4> engineFine { 0, 3, -5, 8 };
    std::array<float, 4> engineLevel { .72f, .52f, .38f, .24f };
    std::array<float, 4> engineMotion { .22f, .31f, .18f, .4f };
    std::array<int, 4> engineRatio { 3, 4, 2, 5 };
    std::array<float, 4> engineCross { .18f, .22f, .15f, .28f };
    std::array<std::atomic<float>*, 4> onParams {}, textureParams {}, tuneParams {}, fineParams {};
    std::array<std::atomic<float>*, 4> levelParams {}, engineMotionParams {}, ratioParams {}, crossParams {};

    float motionRate = .045f, motionDepth = .42f, crossFeedback = .32f;
    float colour = 2600, resonance = .28f, drive = .18f;
    float orbit = .72f, space = .48f, diffusion = .56f, outputDb = -12;
    bool emergencySilence = false, feedbackCleared = false;

    std::array<juce::SmoothedValue<float>, 4> tuneSmooth, fineSmooth, levelSmooth;
    std::array<juce::SmoothedValue<float>, 4> motionSmooth, crossSmooth;
    juce::SmoothedValue<float> anchorSmooth, motionDepthSmooth, feedbackSmooth;
    juce::SmoothedValue<float> colourSmooth, resonanceSmooth, driveSmooth;
    juce::SmoothedValue<float> orbitSmooth, spaceSmooth, diffusionSmooth, outputSmooth, silenceSmooth;
    bool smoothersReady = false;

    std::array<float, 4> crossState {};
    std::array<FilterState, 2> colourFilter;
    std::array<DelayLine, 4> spaceLines;
    std::array<float, 4> spaceState {};
    std::array<float, 2> dcInput {}, dcOutput {};
    int scopeDivider = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DroneMachineProcessor)
};
}
