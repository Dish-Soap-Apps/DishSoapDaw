#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/Oscillator.h"
#include "dsp/StateVariableFilter.h"
#include "dsp/VoiceExpression.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace dishsoap
{
    enum class CircuitSource
    {
        off = 0,
        macro1, macro2, macro3, macro4, macro5, macro6, macro7, macro8,
        lfo, velocity, random, modWheel, pressure, timbre
    };

    enum class CircuitDestination
    {
        off = 0,
        pitch, oscillatorMix, cutoff, resonance,
        sag, jitter, bits, contact, feedback, fold
    };

    struct CircuitRoute
    {
        CircuitSource source = CircuitSource::off;
        CircuitDestination destination = CircuitDestination::off;
        float amount = 0.0f;
    };

    struct CircuitParams
    {
        dsp::Oscillator::Wave osc1Wave = dsp::Oscillator::Wave::saw;
        dsp::Oscillator::Wave osc2Wave = dsp::Oscillator::Wave::square;
        float tuneCents = 7.0f;
        float oscillatorMix = 0.45f;
        float cutoff = 5200.0f;
        float resonance = 0.22f;
        float envelopeAmount = 0.35f;
        juce::ADSR::Parameters envelope { 0.008f, 0.22f, 0.72f, 0.28f };

        float sag = 0.0f;
        float jitter = 0.0f;
        float bits = 0.0f;
        float contact = 0.0f;
        float feedback = 0.0f;
        float fold = 0.0f;
        float lfoRateHz = 0.7f;
        float stereoWidth = 0.55f;
        float level = 0.32f;
        bool shortCircuit = false;

        std::array<float, 8> macros {};
        std::array<CircuitRoute, 8> routes {};

        // Appended toy-keyboard voice & true hardware circuit-bending parameters
        // (all default to 0 so every legacy preset recalls bit-identically).
        int   toyVoice = 0;         // 0 Classic Dual, 1 Kitty Meow, 2 Toy Piano, 3 Cheap FM,
                                    // 4 Plastic Organ, 5 Speak & Bend, 6 Toy Brass
        float clockStarve = 0.0f;   // 0..1 DAC sample-and-hold master clock underclocking
        float pinBend     = 0.0f;   // 0..1 8-bit ROM data-bus XOR pin cross-wiring
        float stutter     = 0.0f;   // 0..1 ROM address-line micro-loop freeze
        float speaker     = 0.0f;   // 0..1 2-inch plastic toy speaker resonance
        float touchX      = 0.0f;   // 0..1 body-contact PCB pad X (clock/formant bend)
        float touchY      = 0.0f;   // 0..1 body-contact PCB pad Y (pin-short/loop-freeze bend)
    };

    // For the editor's route meters: what the modulation sources of the
    // newest sounding voice read at the end of the block. The voices fill it
    // while they render and the processor publishes it, all on the audio
    // thread, so it needs no atomics of its own.
    struct CircuitSourceTap
    {
        static constexpr int numSources = 15;                 // every CircuitSource
        std::array<float, numSources> values {};
        const juce::SynthesiserVoice* voice = nullptr;        // whose values these are; none = no voice sounded
    };

    class CircuitVoice final : public juce::SynthesiserVoice
    {
    public:
        CircuitVoice (const CircuitParams& parameters,
                      const dsp::ExpressiveSynthesiser& expressiveSynth,
                      std::uint32_t identity)
            : params (parameters), expressionSource (expressiveSynth), identitySeed (identity) {}

        bool canPlaySound (juce::SynthesiserSound*) override { return true; }
        void setCurrentPlaybackSampleRate (double) override;
        void startNote (int, float, juce::SynthesiserSound*, int) override;
        void stopNote (float, bool) override;
        void pitchWheelMoved (int value) override { expression.pitchWheelMoved (value); }
        void controllerMoved (int controller, int value) override
        {
            expression.controllerMoved (controller, value);
        }
        void aftertouchChanged (int value) override { expression.aftertouchChanged (value); }
        void channelPressureChanged (int value) override { expression.channelPressureChanged (value); }
        void renderNextBlock (juce::AudioBuffer<float>&, int, int) override;

        // Where this voice reports its source values for the editor.
        void setSourceTap (CircuitSourceTap* tap) noexcept { sourceTap = tap; }

    private:
        struct BendValues
        {
            float pitchSemitones = 0.0f;
            float oscillatorMix = 0.0f;
            float cutoffOctaves = 0.0f;
            float resonance = 0.0f;
            float sag = 0.0f;
            float jitter = 0.0f;
            float bits = 0.0f;
            float contact = 0.0f;
            float feedback = 0.0f;
            float fold = 0.0f;
        };

        float nextRandom() noexcept;
        float sourceValue (CircuitSource, float lfo) const noexcept;
        BendValues evaluateRoutes (float lfo) const noexcept;

        const CircuitParams& params;
        const dsp::ExpressiveSynthesiser& expressionSource;
        dsp::VoiceExpressionState expression;
        dsp::Oscillator osc1, osc2;
        dsp::StateVariableFilter filter;
        // Toy-keyboard voice state (formant resonators, FM/organ/tine phases).
        dsp::Biquad formant1, formant2, formant3;
        double toyPhase1 = 0.0, toyPhase2 = 0.0, toyPhase3 = 0.0;
        double noteAgeSec = 0.0;
        // Hardware circuit-bend state (master clock S&H, ROM stutter buffer, toy speaker).
        double clockPhase = 0.0;
        float  clockHeld = 0.0f;
        std::vector<float> stutterBuf;
        int    stutterWrite = 0, stutterRead = 0, stutterLen = 512, stutterValid = 0;
        bool   stutterLatched = false;
        dsp::Biquad spkHp, spkBox, spkPiezo, spkLp;
        juce::ADSR envelope;
        std::uint32_t randomState = 0x6d2b79f5u;
        int randomCountdown = 0;
        float heldRandom = 0.0f;
        float contactGain = 1.0f;
        float previousBent = 0.0f;
        float dcInput = 0.0f, dcOutput = 0.0f;
        float dcCoefficient = 0.995f;   // the DC blocker's; follows the sample rate
        BendValues smoothedBend {};
        float settledSag = 0.0f;
        bool smoothingInitialised = false;
        double lfoPhase = 0.0;
        float noteHz = 440.0f;
        float velocity = 1.0f;
        float panBasis = 0.0f;
        std::uint32_t identitySeed = 0;
        CircuitSourceTap* sourceTap = nullptr;
    };

    struct CircuitSound final : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override { return true; }
        bool appliesToChannel (int) override { return true; }
    };

    class CircuitProcessor final : public PluginBase
    {
    public:
        CircuitProcessor();

        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;

        // Message-thread patch mutation. The resulting ordinary APVTS state is
        // fully host-automatable and travels in projects/user presets.
        void randomizePatch (float intensity, bool routesOnly, std::uint32_t seed = 0);
        bool restoreBeforeRandomize();
        bool canRestoreBeforeRandomize() const noexcept { return previousRandomState.isValid(); }

        static juce::StringArray sourceNames();
        static juce::StringArray destinationNames();
        juce::String routeSummary (int slot) const;

        static constexpr int scopeSize = 512;
        std::array<std::atomic<float>, scopeSize> scope {};
        std::atomic<int> scopeWrite { 0 };
        std::atomic<float> uiEnergy { 0.0f };

        // For the editor's route meters, indexed by CircuitSource: what each
        // modulation source reads now. The Mystery knobs are their settings;
        // the others (LFO, velocity, random, wheel, pressure, timbre) belong
        // to a note, and are those of the newest sounding voice. With no
        // voice sounding uiVoiceSounding is false and they read zero.
        std::array<std::atomic<float>, CircuitSourceTap::numSources> uiSource {};
        std::atomic<bool> uiVoiceSounding { false };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParams();
        void setRealParameter (const juce::String&, float);

        dsp::ExpressiveSynthesiser synth;
        CircuitParams params;
        CircuitSourceTap sourceTap;
        juce::ValueTree previousRandomState;
        std::atomic<std::uint32_t> randomizeCounter { 1 };
    };
}
