#pragma once

#include "core/PluginBase.h"
#include "core/SampleIO.h"
#include "dsp/AntialiasedNonlinearity.h"
#include "dsp/Oscillator.h"
#include "dsp/WavetableOsc.h"
#include "dsp/UserWavetable.h"
#include "dsp/StateVariableFilter.h"
#include "dsp/StereoChorus.h"
#include "dsp/Lfo.h"
#include "dsp/ModMatrix.h"
#include "dsp/VoiceExpression.h"
#include <array>
#include <atomic>

namespace dishsoap
{
    // ── Dish Soap WaveTable ──────────────────────────────────────────────────
    // A wavetable synth: mipmapped morphable tables (dsp::WavetableOsc), a
    // unison stack with detune + stereo spread, a state-variable filter with
    // its own envelope, and an LFO routable to the morph position or the
    // cutoff. Same architecture as SubSynth: 8 voices on juce::Synthesiser,
    // one message-thread-written / audio-thread-read parameter snapshot.
    struct WaveTableParams
    {
        const dsp::Wavetable* table = nullptr;
        float position    = 0.0f;     // 0..1 morph across the table's frames

        int   unison      = 1;        // 1..7 stacked oscillators
        float detuneCents = 12.0f;    // spread across the stack
        float width       = 0.6f;     // stereo spread of the stack

        int   filterType  = 0;        // 0 LP / 1 HP / 2 BP
        float cutoff      = 9000.0f;
        float resonance   = 0.2f;
        float filterEnvAmt = 0.4f;    // 0..1 → up to 4 octaves of sweep

        juce::ADSR::Parameters ampEnv    { 0.005f, 0.15f, 0.8f, 0.25f };
        juce::ADSR::Parameters filterEnv { 0.005f, 0.25f, 0.3f, 0.25f };

        dsp::LfoShape lfoShape = dsp::LfoShape::sine;
        float lfoRateHz = 1.0f;
        float lfoDepth  = 0.0f;      // 0..1
        int   lfoTarget = 0;         // 0 = position, 1 = cutoff
        dsp::LfoShape lfo2Shape = dsp::LfoShape::triangle;
        float lfo2RateHz = 0.25f;
        std::array<dsp::ModSlot, 4> modSlots {};

        float glideSec = 0.0f;       // portamento
        float level    = 0.4f;
        // Appended modern weight, saturation and stereo space controls (default 0 = legacy identical).
        float subLevel = 0.0f;       // clean octave-down sine sub oscillator
        float drive    = 0.0f;       // pre-filter ADAA harmonic warmth
        float chorus   = 0.0f;       // built-in stereo ensemble chorus
    };

    // What the voices tell the editor's display, written from the audio thread
    // once per block: the morph position each voice is really reading, with
    // the LFO and every modulation route applied (-1 while that voice is
    // silent), and which voice started last.
    struct WaveTableLive
    {
        static constexpr int numVoices = 8;
        WaveTableLive() { for (auto& p : position) p.store (-1.0f, std::memory_order_relaxed); }
        std::array<std::atomic<float>, numVoices> position;
        std::atomic<int> newest { -1 };
    };

    class WaveTableVoice : public juce::SynthesiserVoice
    {
    public:
        static constexpr int maxUnison = 7;

        WaveTableVoice (const WaveTableParams& shared,
                        const dsp::ExpressiveSynthesiser& expressiveSynth,
                        WaveTableLive& liveForEditor, int voiceIndex)
            : params (shared), expressionSource (expressiveSynth),
              live (liveForEditor),
              liveIndex ((size_t) juce::jlimit (0, WaveTableLive::numVoices - 1, voiceIndex)) {}

        bool canPlaySound (juce::SynthesiserSound*) override { return true; }

        void setCurrentPlaybackSampleRate (double sr) override
        {
            juce::SynthesiserVoice::setCurrentPlaybackSampleRate (sr);
            if (sr > 0.0)
            {
                for (auto& o : oscs) o.setSampleRate (sr);
                subOsc.setSampleRate (sr);
                filterL.setSampleRate (sr);
                filterR.setSampleRate (sr);
                ampEnv.setSampleRate (sr); filterEnv.setSampleRate (sr);
            }
        }

        void startNote (int midiNote, float velocity, juce::SynthesiserSound*, int wheel) override
        {
            expression.startNote (expressionSource.expressionForChannel (
                                      expressionSource.channelForStartingVoice()), wheel);
            targetHz = (float) juce::MidiMessage::getMidiNoteInHertz (midiNote);
            // Glide starts from the previous pitch when one is still ringing.
            if (currentHz <= 0.0f || params.glideSec <= 0.0f)
                currentHz = targetHz;
            level = velocity;
            filterL.reset();
            filterR.reset();
            subOsc.reset();
            driveSatL.reset();
            driveSatR.reset();
            driveWasActive = false;
            for (int k = 0; k < maxUnison; ++k)
            {
                oscs[(size_t) k].setTable (params.table);
                // Slightly scattered start phases so the unison stack doesn't
                // comb-cancel on the first cycle.
                oscs[(size_t) k].reset (k * 0.137);
            }
            ampEnv.noteOn(); filterEnv.noteOn();
            live.newest.store ((int) liveIndex, std::memory_order_relaxed);
        }

        void stopNote (float, bool allowTailOff) override
        {
            ampEnv.noteOff(); filterEnv.noteOff();
            if (! allowTailOff)
            {
                ampEnv.reset(); filterEnv.reset();
                clearCurrentNote();
            }
        }

        void pitchWheelMoved (int value) override { expression.pitchWheelMoved (value); }
        void controllerMoved (int controller, int value) override
        {
            expression.controllerMoved (controller, value);
        }
        void aftertouchChanged (int value) override { expression.aftertouchChanged (value); }
        void channelPressureChanged (int value) override
        {
            expression.channelPressureChanged (value);
        }

        void renderNextBlock (juce::AudioBuffer<float>& out, int start, int num) override;

    private:
        const WaveTableParams& params;
        const dsp::ExpressiveSynthesiser& expressionSource;
        dsp::VoiceExpressionState expression;
        std::array<dsp::WavetableOscillator, maxUnison> oscs;
        dsp::Oscillator subOsc;
        dsp::AntialiasedTanh driveSatL, driveSatR;
        bool driveWasActive = false;
        dsp::StateVariableFilter filterL, filterR;
        juce::ADSR ampEnv, filterEnv;
        WaveTableLive& live;
        const size_t liveIndex;
        double lfoCycles = 0.0, lfo2Cycles = 0.0;
        float  currentHz = 0.0f, targetHz = 440.0f, level = 1.0f;
    };

    struct WaveTableSound : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override    { return true; }
        bool appliesToChannel (int) override { return true; }
    };

    class WaveTableProcessor : public PluginBase
    {
    public:
        WaveTableProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;

        juce::AudioProcessorEditor* createEditor() override;   // bespoke visual panel

        juce::Result loadUserWavetable (const juce::File&, dsp::WavetableImportMode);
        void clearUserWavetable();
        std::shared_ptr<const dsp::ImportedWavetable> userWavetableSnapshot() const
        {
            return std::atomic_load_explicit (&userTable, std::memory_order_acquire);
        }
        const dsp::Wavetable* tableForEditor (
            std::shared_ptr<const dsp::ImportedWavetable>& heldUser) const;
        int userTableChoiceIndex() const noexcept
        {
            return (int) dsp::factoryWavetables().size();
        }
        // The morph position being played: the newest sounding voice's, with
        // the LFO and modulation routes applied, or the dial's when silent.
        std::atomic<float> uiPosition { 0.0f };
        WaveTableLive uiLive;                      // every voice's position, for the display
        std::atomic<int>   uiTableIndex { 0 };
        juce::AudioFormatManager formats;

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParams();

        dsp::ExpressiveSynthesiser synth;
        WaveTableParams params;
        dsp::StereoChorus stereoChorus;
        std::shared_ptr<const dsp::ImportedWavetable> userTable;
        std::shared_ptr<const dsp::ImportedWavetable> audioUserTable;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveTableProcessor)
    };
}
