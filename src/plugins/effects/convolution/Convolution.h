#pragma once

#include "core/PluginBase.h"
#include "dsp/Biquad.h"
#include "dsp/DelayLine.h"
#include "dsp/ImpulseResponseMailbox.h"
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>

namespace dishsoap
{
    // Convolution reverb: plays back a real space (or anything else) by
    // convolving the signal with an impulse response you load from disk.
    //
    // Why alongside the algorithmic reverb rather than instead of it: an
    // algorithm gives you knobs that change the ROOM (size, decay, damping); a
    // convolution gives you one particular room, exactly, and no way to make it
    // bigger. They are different instruments, and mixes want both.
    //
    // New states embed the response as float WAV; old path-only states still
    // load when the file exists. Decoding stays on the message thread and a
    // bounded mailbox hands the response to convolution at a process boundary.
    class ConvolutionProcessor : public PluginBase
    {
    public:
        ConvolutionProcessor();

        void prepareToPlay (double sampleRate, int maxBlock) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;
        double getTailLengthSeconds() const override { return irTail.load (std::memory_order_relaxed); }

        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        // MESSAGE THREAD. Never calls Convolution concurrently with process.
        juce::Result loadImpulseResponse (const juce::File& file);
        juce::File currentIrFile() const;
        juce::String currentIrName() const;

        // For the editor: true once an IR is in place, so the UI can say
        // "no impulse response loaded" instead of pretending to be a reverb.
        bool hasImpulseResponse() const noexcept { return irLoaded.load (std::memory_order_relaxed); }

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void applyFactoryPresetExtraState (const juce::String&) override;
        void loadGeneratedResponse (int);
        juce::Result installResponse (juce::AudioBuffer<float>, double sampleRate);
        void processChunk (juce::AudioBuffer<float>&);

        juce::dsp::Convolution conv;
        std::atomic<bool> irLoaded { false };
        std::atomic<double> irTail { 0.0 };
        dsp::ImpulseResponseMailbox irMailbox;
        juce::AudioBuffer<float> savedIR;
        double irRate = 48000.0;
        juce::SmoothedValue<float> wetMix;

        // Pre-delay sits on the WET path only: it is the gap before the room
        // answers, and delaying the dry signal too would just be latency.
        std::array<dsp::DelayLine, 2> preDelay;
        dsp::Biquad wetHP[2], wetLP[2];
        float lastHp = -1.0f, lastLp = -1.0f;

        juce::AudioBuffer<float> wet;
        double sr = 44100.0;
        int preparedBlock = 1;
        bool prepared = false;

        std::atomic<float>* mixParam   = nullptr;
        std::atomic<float>* preParam   = nullptr;
        std::atomic<float>* hpParam    = nullptr;
        std::atomic<float>* lpParam    = nullptr;
        std::atomic<float>* levelParam = nullptr;
    };
}
