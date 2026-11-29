#pragma once

#include "core/PluginBase.h"
#include "dsp/MidiEventScheduler.h"

#include <array>
#include <atomic>

namespace dishsoap
{
    class HumanizeProcessor : public PluginBase
    {
    public:
        HumanizeProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        std::atomic<int> uiInputVelocity { 100 }, uiOutputVelocity { 100 };
        std::atomic<float> uiDelayMs { 0.0f };
        std::atomic<std::uint32_t> uiPulse { 0 };

        // For the editor's display only: the last notes handled, in a ring.
        // uiHistoryCount is how many have ever been written, so the newest is
        // at (count - 1) % uiHistorySize and nothing has been played while it
        // is 0. Each entry is one word, so it is never read half-written:
        // bits 0-6 the velocity as played, 7-13 the velocity as sent, 14-23
        // the delay it was given in tenths of a millisecond.
        static constexpr int uiHistorySize = 32;
        std::array<std::atomic<std::uint32_t>, uiHistorySize> uiHistory {};
        std::atomic<std::uint32_t> uiHistoryCount { 0 };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        struct ActiveNote
        {
            std::uint32_t token = 0;
            std::int64_t onDue = 0;
            bool active = false;
            bool sounding = false;
            bool releaseQueued = false;
        };
        void emitScheduled (const juce::MidiMessage&, std::uint32_t);
        void releaseNoteNow (int channel, int note, int at, juce::MidiBuffer&);

        std::atomic<float>* curveParam = nullptr;
        std::atomic<float>* amountParam = nullptr;
        std::atomic<float>* fixedParam = nullptr;
        std::atomic<float>* velocityRandomParam = nullptr;
        std::atomic<float>* timingParam = nullptr;
        std::atomic<float>* seedParam = nullptr;
        double hostRate = 44100.0;
        std::int64_t sampleCounter = 0;
        std::uint32_t randomState = 1, nextToken = 1;
        int lastSeed = 1;
        std::array<std::array<ActiveNote, 128>, 16> active {};
        dsp::MidiEventScheduler<1024> scheduler;
    };
}
