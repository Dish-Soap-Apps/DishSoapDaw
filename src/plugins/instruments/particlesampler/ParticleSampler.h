#pragma once

#include "../sampler/Sampler.h"

#include <atomic>

namespace dishsoap
{
    class ParticleSamplerProcessor final : public SamplerProcessor
    {
    public:
        ParticleSamplerProcessor();

        void prepareToPlay (double, int) override;
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;

        void beginRecording();
        bool finishRecording();
        bool isRecording() const noexcept { return (requestedCapture.load() & 1u) != 0; }
        bool hasPendingRecording() const noexcept
        {
            const auto request = requestedCapture.load();
            return (request & 1u) == 0 && readyCapture.load() != 0
                && readyCapture.load() == (request >> 1);
        }
        float recordingProgress() const noexcept;

        // True when the sound being played is the user's own (loaded, dropped
        // or recorded), not one of the built-in generated ones. Choosing a
        // program then changes the settings and leaves that sound alone.
        bool hasOwnSource() const;
        // Goes back to the current program's built-in sound.
        void useBuiltInSource();

        // ── For the editor's display ─────────────────────────────────────────
        // Written once a block on the audio thread, read by the editor. The
        // grains themselves live inside the sampler voices and are not
        // visible from here, so this is what can honestly be known: how loud
        // the output is, how many keys are down, and where the newest note's
        // scan has got to (its LFO phases, and with Freeze off how far it
        // has travelled through the sound).
        std::atomic<float> uiLevel { 0.0f };            // output peak, falling back over about a second
        std::atomic<int>   uiKeysHeld { 0 };            // keys down right now
        std::atomic<int>   uiNewestNote { -1 };         // the note the scan values below belong to
        std::atomic<float> uiLfo1Cycles { 0.0f };       // LFO 1 cycles since the newest note began
        std::atomic<float> uiLfo2Cycles { 0.0f };       // LFO 2 cycles since the newest note began
        std::atomic<float> uiTravelSeconds { 0.0f };    // seconds of source the newest note has moved through (signed)
        std::atomic<float> uiStartPosition { 0.5f };    // Position when the newest note began

    protected:
        void applyFactoryPresetExtraState (const juce::String&) override;

    private:
        void installGeneratedSource (int seed);
        void publishDisplayState (const juce::AudioBuffer<float>&, const juce::MidiBuffer&) noexcept;

        juce::AudioBuffer<float> recordingBuffer;
        std::atomic<int> recordedSamples { 0 };
        // The audio callback owns capture writes. The UI requests a generation
        // restart and only copies after recording is disabled and no writer is
        // active. Neither start nor stop clears memory under an in-flight block.
        std::atomic<bool> captureWriterActive { false };
        std::atomic<std::uint64_t> requestedCapture { 0 }, appliedCapture { 0 };
        std::atomic<std::uint64_t> readyCapture { 0 };
        std::uint64_t nextCapture = 0; // message-thread-only generation producer
        std::atomic<int> captureCapacity { 0 };
        double runningSampleRate = 48000.0;
        std::array<float, 2> dcInput {}, dcOutput {};

        // Audio-thread-only bookkeeping behind the ui* values above.
        std::array<bool, 128> displayKeyDown {};
        int displayKeysHeld = 0, displayNewestNote = -1;
        double displayLfoCycles[2] { 0.0, 0.0 }, displayTravel = 0.0, displayDirection = 1.0;
        float displayLevel = 0.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParticleSamplerProcessor)
    };
}
