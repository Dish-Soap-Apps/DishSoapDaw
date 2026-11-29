#pragma once

#include "core/PluginBase.h"
#include "dsp/GlitchEngine.h"
#include <array>
#include <atomic>
#include <limits>

namespace dishsoap
{
    // One effect of the Glitch plug-in: a lane of the step pattern, with a
    // name, a line saying what it does, and its own few controls.
    struct GlitchLaneInfo
    {
        const char* id;                         // prefix of its parameter ids
        const char* name;
        const char* description;
        std::array<const char*, 3> controls;    // parameter ids; unused slots are nullptr
        std::array<const char*, 3> controlNames;
    };

    class GlitchProcessor : public PluginBase
    {
    public:
        static constexpr int numLanes = dsp::glitch::numLanes;
        static constexpr int maxSteps = dsp::glitch::maxSteps;

        static const std::array<GlitchLaneInfo, numLanes>& lanes() noexcept;
        static juce::String stepsId (int lane)  { return juce::String (lanes()[(size_t) lane].id) + "Steps"; }
        static juce::String chanceId (int lane) { return juce::String (lanes()[(size_t) lane].id) + "Chance"; }

        // A lane's steps as text, first step on the left: "x---x-------x---".
        static juce::String stepsToText (int mask);
        static int textToSteps (const juce::String& text);

        GlitchProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        void setStateInformation (const void* data, int size) override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        // The pattern.
        int laneSteps (int lane) const noexcept;
        bool stepIsOn (int lane, int step) const noexcept { return ((laneSteps (lane) >> step) & 1) != 0; }
        void setLaneSteps (int lane, int mask);
        void setStep (int lane, int step, bool on);
        int patternLength() const noexcept;
        bool rollsItsPattern() const noexcept;

        // The pad: holds an effect on for as long as it is pressed. Not a
        // parameter, so a session can never be saved with one stuck down.
        void setHeld (int lane, bool held) noexcept;
        bool isHeld (int lane) const noexcept
        {
            return (heldLanes.load (std::memory_order_relaxed) & dsp::glitch::bit (lane)) != 0;
        }

        // Every control as the engine wants it. Safe on any thread.
        dsp::GlitchSettings settingsNow() const noexcept;
        // The length of one step, in beats.
        double stepBeats() const noexcept;

        // For the editor: the step being played and the effects sounding.
        std::atomic<int> uiStep { -1 };
        std::atomic<uint32_t> uiActive { 0 };

        // Sessions saved by the first Glitch (one shared set of dials, one
        // effect per step) are translated to the nearest pattern here.
        static bool isLegacyState (const juce::XmlElement& xml);
        static std::unique_ptr<juce::XmlElement> upgradeLegacyState (const juce::XmlElement& xml);

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        dsp::GlitchEngine glitch;
        double sr = 44100.0;
        double internalPpq = 0.0;
        juce::SmoothedValue<float> mixSmooth, outputSmooth;
        std::atomic<uint32_t> heldLanes { 0 };

        std::array<std::atomic<float>*, numLanes> stepsParams {}, chanceParams {};
        std::atomic<float>* playParam = nullptr;
        std::atomic<float>* rateParam = nullptr;
        std::atomic<float>* lengthParam = nullptr;
        std::atomic<float>* amountParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
        std::atomic<float>* stutterRepeats = nullptr;
        std::atomic<float>* stutterSlide = nullptr;
        std::atomic<float>* stutterFade = nullptr;
        std::atomic<float>* reverseLength = nullptr;
        std::atomic<float>* reverseFade = nullptr;
        std::atomic<float>* scatterReach = nullptr;
        std::atomic<float>* scatterSlices = nullptr;
        std::atomic<float>* scatterBackwards = nullptr;
        std::atomic<float>* tapeTime = nullptr;
        std::atomic<float>* tapeSpin = nullptr;
        std::atomic<float>* gateChops = nullptr;
        std::atomic<float>* gateWidth = nullptr;
        std::atomic<float>* gateSoft = nullptr;
        std::atomic<float>* chaosWild = nullptr;
        std::atomic<float>* pitchSemis = nullptr;
        std::atomic<float>* pitchGlide = nullptr;
        std::atomic<float>* crushBits = nullptr;
        std::atomic<float>* crushRate = nullptr;
        std::atomic<float>* filterDirection = nullptr;
        std::atomic<float>* filterReso = nullptr;
        std::atomic<float>* freezeGrain = nullptr;
        std::atomic<float>* freezeDrift = nullptr;
        std::atomic<float>* shuffleSlices = nullptr;
        std::atomic<float>* shuffleOrder = nullptr;
    };
}
