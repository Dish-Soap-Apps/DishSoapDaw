#pragma once

#include "core/PluginBase.h"
#include "dsp/Oscillator.h"
#include "dsp/StateVariableFilter.h"
#include "dsp/Lfo.h"
#include "dsp/ModMatrix.h"
#include "dsp/VoiceExpression.h"
#include <array>

namespace dishsoap
{
    // Shared, message-thread-written / audio-thread-read parameter snapshot.
    // The processor copies APVTS values into this once per block; every voice
    // reads from it, so there's one source of truth and no per-voice atomics.
    struct SubSynthParams
    {
        dsp::Oscillator::Wave osc1Wave = dsp::Oscillator::Wave::saw;
        dsp::Oscillator::Wave osc2Wave = dsp::Oscillator::Wave::saw;
        float detuneCents = 0.0f;
        float oscMix      = 0.5f;

        float cutoff      = 8000.0f;
        float resonance   = 0.2f;
        float filterEnvAmt = 0.5f;     // octaves of cutoff sweep at full env

        juce::ADSR::Parameters ampEnv    { 0.005f, 0.1f, 0.8f, 0.2f };
        juce::ADSR::Parameters filterEnv { 0.005f, 0.2f, 0.3f, 0.2f };

        // Sub-oscillator and noise: the two cheapest ways to make a thin patch
        // sound finished. Both default to zero, so nothing already saved moves.
        float subLevel   = 0.0f;    // square, one octave down
        float noiseLevel = 0.0f;    // white
        float glideMs    = 0.0f;    // portamento time; 0 = off

        std::array<dsp::LfoShape, 2> lfoShape { dsp::LfoShape::sine,
                                                dsp::LfoShape::triangle };
        std::array<float, 2> lfoRateHz { 1.0f, 0.25f };
        std::array<dsp::ModSlot, 4> modSlots {};

        float level = 0.4f;
    };

    // Audio-thread-owned state shared across voices. Glide needs to know what
    // note was played LAST, wherever it was played - which is a fact about the
    // instrument, not about any one voice.
    struct SubSynthShared
    {
        float lastNoteHz = 0.0f;
    };

    // One polyphonic voice: two oscillators → resonant lowpass (swept by its
    // own envelope) → amp envelope.
    class SubSynthVoice : public juce::SynthesiserVoice
    {
    public:
        SubSynthVoice (const SubSynthParams& sharedParams, SubSynthShared& sharedState,
                       const dsp::ExpressiveSynthesiser& expressiveSynth)
            : params (sharedParams), shared (sharedState), expressionSource (expressiveSynth) {}

        bool canPlaySound (juce::SynthesiserSound*) override { return true; }

        void setCurrentPlaybackSampleRate (double sr) override
        {
            juce::SynthesiserVoice::setCurrentPlaybackSampleRate (sr);
            if (sr > 0.0)
            {
                osc1.setSampleRate (sr); osc2.setSampleRate (sr); subOsc.setSampleRate (sr);
                filter.setSampleRate (sr);
                ampEnv.setSampleRate (sr); filterEnv.setSampleRate (sr);
            }
        }

        void startNote (int midiNote, float velocity, juce::SynthesiserSound*, int wheel) override
        {
            rng.setSeed (0x53756253 + midiNote);   // a note's noise is the same each time it is rendered
            expression.startNote (expressionSource.expressionForChannel (
                                      expressionSource.channelForStartingVoice()), wheel);
            noteHz = (float) juce::MidiMessage::getMidiNoteInHertz (midiNote);
            level  = velocity;

            // Glide starts from whatever was played last, so a legato line
            // slides even in a polyphonic voice pool. With glide off it just
            // starts on pitch.
            currentHz = (params.glideMs > 1.0f && shared.lastNoteHz > 0.0f)
                            ? shared.lastNoteHz : noteHz;
            shared.lastNoteHz = noteHz;

            osc1.reset(); osc2.reset(); subOsc.reset(); filter.reset();
            lfoCycles = {};
            ampEnv.noteOn(); filterEnv.noteOn();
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
        const SubSynthParams& params;
        SubSynthShared& shared;
        const dsp::ExpressiveSynthesiser& expressionSource;
        dsp::VoiceExpressionState expression;
        dsp::Oscillator osc1, osc2, subOsc;
        dsp::StateVariableFilter filter;
        juce::ADSR ampEnv, filterEnv;
        juce::Random rng;             // white noise; no allocation, audio-thread safe
        std::array<double, 2> lfoCycles {};
        float noteHz = 440.0f, level = 1.0f;
        float currentHz = 440.0f;     // glides toward noteHz
    };

    struct SubSynthSound : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override    { return true; }
        bool appliesToChannel (int) override { return true; }
    };

    class SubSynthProcessor : public PluginBase
    {
    public:
        SubSynthProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;   // bespoke synth panel

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParams();

        dsp::ExpressiveSynthesiser synth;
        SubSynthParams params;
        SubSynthShared shared;
    };
}
