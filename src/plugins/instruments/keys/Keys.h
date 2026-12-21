#pragma once

#include "core/PluginBase.h"
#include "dsp/AntialiasedNonlinearity.h"
#include "dsp/FdnReverb.h"
#include "dsp/KeyboardModels.h"
#include "dsp/StereoChorus.h"
#include "dsp/VoiceExpression.h"

#include <array>
#include <atomic>

namespace dishsoap
{
    struct KeysParams
    {
        int engine = 0;
        int algorithm = 0;
        float feedback = 0.04f;
        std::array<float, 6> ratio {}, fixedHz {}, level {}, index {}, attack {}, decay {}, sustain {}, release {};
        std::array<float, 6> velocity {}, keyScale {};
        std::array<int, 6> frequencyMode {};
        std::array<float, 9> drawbars {};
        float keyClick = 0.2f, leakage = 0.015f, percussion = 0.25f, chorus = 0.22f;
        int percussionHarmonic = 1, rotaryMode = 1;
        float rotaryMix = 1.0f;
        float tone = 15000.0f, width = 0.4f, levelOut = 0.72f;
        // Appended studio finishing FX (default 0 = bit-identical legacy recall).
        float drive = 0.0f, fxChorus = 0.0f, room = 0.0f;
    };

    class KeysVoice final : public juce::SynthesiserVoice
    {
    public:
        KeysVoice (const KeysParams&, const dsp::ExpressiveSynthesiser&);
        bool canPlaySound (juce::SynthesiserSound*) override { return true; }
        void setCurrentPlaybackSampleRate (double) override;
        void startNote (int, float, juce::SynthesiserSound*, int) override;
        void stopNote (float, bool) override;
        void pitchWheelMoved (int) override;
        void controllerMoved (int, int) override;
        void aftertouchChanged (int) override;
        void channelPressureChanged (int) override;
        void renderNextBlock (juce::AudioBuffer<float>&, int, int) override;

    private:
        dsp::keys::FmPatch makeFmPatch() const noexcept;
        dsp::keys::TonewheelPatch makeOrganPatch() const noexcept;
        void updateExpression() noexcept;

        const KeysParams& params;
        const dsp::ExpressiveSynthesiser& expressionSource;
        dsp::VoiceExpressionState expression;
        dsp::keys::FmVoice fm;
        dsp::keys::TonewheelVoice organ;
        double rate = 48000.0, chorusPhase = 0.0;
        int engine = 0, note = 60;
    };

    struct KeysSound final : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override { return true; }
        bool appliesToChannel (int) override { return true; }
    };

    class KeysProcessor final : public PluginBase
    {
    public:
        KeysProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;

        std::atomic<float> uiOutputLeft { 0.0f }, uiOutputRight { 0.0f };
        std::atomic<float> uiHornHz { 0.0f }, uiDrumHz { 0.0f };
        // For the editor's keyboard: one bit per MIDI note, set while a voice
        // is sounding that note (held or still ringing out). Written once a
        // block from the audio thread.
        std::array<std::atomic<juce::uint32>, 4> uiNotesSounding {};

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void pullParams();

        dsp::ExpressiveSynthesiser synth;
        // The synth owns the voices; these are the same ones, kept so the
        // audio thread can ask each what it is playing without the synth's lock.
        std::array<juce::SynthesiserVoice*, 16> voices {};
        KeysParams params;
        dsp::keys::RotarySpeaker rotary;
        std::array<dsp::AntialiasedTanh, 2> driveSat {};
        bool driveWasActive = false;
        dsp::StereoChorus stereoChorus;
        dsp::FdnReverb roomVerb;
        bool roomWasActive = false;
        std::array<float, 2> toneState {};
        double hostRate = 48000.0;
        int previousEngine = -1;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeysProcessor)
    };
}
