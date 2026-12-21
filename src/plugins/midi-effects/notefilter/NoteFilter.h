#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>

namespace dishsoap
{
    class NoteFilterProcessor : public PluginBase
    {
    public:
        NoteFilterProcessor();
        void prepareToPlay (double, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        std::atomic<int> uiInputNote { -1 }, uiOutputNote { -1 };
        std::atomic<bool> uiPassed { false };
        std::atomic<std::uint32_t> uiPulse { 0 };

        // For the editor's display only, written at the end of a block in
        // which something changed. One bit per MIDI note (note 0 is bit 0 of
        // the first word), over every channel: the keys held coming in, the
        // notes sounding going out, and the held keys that were stopped.
        std::array<std::atomic<std::uint64_t>, 2> uiPlayedKeys {}, uiSentKeys {}, uiStoppedKeys {};
        // Why the last note was stopped: 0 it passed, 1 its channel, 2 the
        // note range, 3 the velocity range, 4 it is outside the scale.
        std::atomic<int> uiLastReason { 0 };

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();

        std::atomic<float>* lowParam = nullptr;
        std::atomic<float>* highParam = nullptr;
        std::atomic<float>* minVelocityParam = nullptr;
        std::atomic<float>* maxVelocityParam = nullptr;
        std::atomic<float>* channelParam = nullptr;
        std::atomic<float>* transposeParam = nullptr;
        std::atomic<float>* rootParam = nullptr;
        std::atomic<float>* scaleParam = nullptr;
        std::atomic<float>* policyParam = nullptr;
        std::array<std::array<int, 128>, 16> mappedNotes {};
        std::array<std::array<int, 128>, 16> outputRefCount {};
        std::array<std::array<bool, 128>, 16> heldKeys {};   // display only: the keys down coming in
        void publishKeys() noexcept;
    };
}
