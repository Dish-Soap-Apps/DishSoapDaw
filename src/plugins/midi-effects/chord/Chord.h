#pragma once

#include "core/PluginBase.h"
#include "dsp/MidiEventScheduler.h"

#include <array>
#include <atomic>

namespace dishsoap
{
    class ChordProcessor : public PluginBase
    {
    public:
        ChordProcessor();
        void prepareToPlay (double sampleRate, int) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() { return apvts; }

        std::array<std::atomic<int>, 6> uiNotes {};
        std::atomic<int> uiVoiceCount { 0 };
        std::atomic<int> uiRoot { 60 };
        std::atomic<std::uint32_t> uiPulse { 0 };

        // For the editor's display only, written at the end of a block in
        // which something changed. One bit per MIDI note (note 0 is bit 0 of
        // the first word): the keys held coming in, and the notes sounding
        // going out, on any channel. Then the velocity each was last played
        // or sent with.
        std::array<std::atomic<std::uint64_t>, 2> uiPlayedKeys {}, uiSentKeys {};
        std::array<std::atomic<std::uint8_t>, 128> uiPlayedVelocity {}, uiSentVelocity {};

    private:
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static int buildIntervals (int quality, std::array<int, 6>& intervals) noexcept;

        struct Voice { int note = -1; bool sounding = false; };
        struct ActiveChord
        {
            std::array<Voice, 6> voices {};
            std::uint32_t token = 0;
            int count = 0;
            bool active = false;
        };

        void releaseChord (int channel, int inputNote, int at, juce::MidiBuffer& output);
        // A chord voice is about to sound `message`. Records ownership and
        // writes it to `output`, re-striking (off, then on) a pitch another
        // held chord already owns so every note-on meets exactly one note-off.
        void startVoice (const juce::MidiMessage& message, int at, juce::MidiBuffer& output);
        void markScheduledOn (const juce::MidiMessage&, std::uint32_t token, int at,
                              juce::MidiBuffer& output);
        void publishKeys() noexcept;
        bool keysChanged = false;   // audio thread: the display's key state is stale

        std::atomic<float>* qualityParam = nullptr;
        std::atomic<float>* inversionParam = nullptr;
        std::atomic<float>* spreadParam = nullptr;
        std::atomic<float>* transposeParam = nullptr;
        std::atomic<float>* strumParam = nullptr;
        std::atomic<float>* falloffParam = nullptr;

        double hostRate = 44100.0;
        std::int64_t sampleCounter = 0;
        std::uint32_t nextToken = 1;
        std::array<std::array<ActiveChord, 128>, 16> active {};
        std::array<std::array<int, 128>, 16> noteOwners {};
        dsp::MidiEventScheduler<512> scheduler;
        juce::MidiBuffer scheduledScratch;   // strummed notes, filtered before output
    };
}
