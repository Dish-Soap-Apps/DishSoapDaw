#pragma once

#include "core/PluginBase.h"

#include <array>
#include <atomic>
#include <vector>
#include <mutex>
#include "core/SampleIO.h"

namespace dishsoap
{
    class LooperProcessor final : public PluginBase
    {
    public:
        LooperProcessor();
        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        void getStateInformation (juce::MemoryBlock&) override;
        void setStateInformation (const void*, int) override;
        juce::Result exportLoop (const juce::File&);
        bool hasUnsavedLoopChanges() const noexcept { return revision.load() != savedRevision.load(); }
        double getTailLengthSeconds() const override
        { return uiRecordedSeconds.load() > 0 ? std::numeric_limits<double>::infinity() : 0.0; }
        juce::AudioProcessorEditor* createEditor() override;
        juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }

        void requestRecord() noexcept { recordRequests.fetch_add (1, std::memory_order_relaxed); }
        void requestPlay() noexcept { playRequests.fetch_add (1, std::memory_order_relaxed); }
        void requestOverdub() noexcept { overdubRequests.fetch_add (1, std::memory_order_relaxed); }
        void requestClear() noexcept { clearRequests.fetch_add (1, std::memory_order_relaxed); }
        void requestUndo() noexcept { undoRequests.fetch_add (1, std::memory_order_relaxed); }
        void requestMutate() noexcept { mutateRequests.fetch_add (1, std::memory_order_relaxed); }

        static constexpr int waveformPoints = 256;
        std::array<std::atomic<float>, waveformPoints> uiWaveform {};
        std::atomic<float> uiPosition { 0 }, uiInputLevel { 0 }, uiOutputLevel { 0 };
        std::atomic<float> uiRecordedSeconds { 0 }, uiBpm { 120 };
        std::atomic<int> uiState { 0 }, uiMutationSeed { 0 };
        std::atomic<bool> uiUndoAvailable { false }, uiHostSync { false };

    private:
        // Atomic sample storage lets saves read a live overdub without a data
        // race or suspending its writer. Allocations stay off the audio thread.
        struct Sample
        {
            std::atomic<float> value { 0 };
            Sample() = default;
            Sample (const Sample& other) noexcept : value ((float) other) {}
            operator float() const noexcept { return value.load (std::memory_order_relaxed); }
            Sample& operator= (float v) noexcept { value.store (v, std::memory_order_relaxed); return *this; }
            Sample& operator= (const Sample& v) noexcept { return *this = (float) v; }
        };
        static_assert (std::atomic<float>::is_always_lock_free);
        struct LoopStorage
        {
            explicit LoopStorage (int size)
            { for (auto& audioBank : banks) for (auto& channel : audioBank) channel.resize ((size_t) size); }
            std::array<std::array<std::vector<Sample>, 2>, 2> banks;
            std::atomic<int> length { 0 }, bank { 0 };
            std::atomic<double> rate { 48000 }, bpm { 120 }, position { 0 };
            std::atomic<float> decayGain { 1 };
            std::atomic<bool> play { false };
            std::atomic<std::uint32_t> seed { 1 };
        };
        struct Snapshot
        {
            LoadedAudio audio;
            double bpm = 120, position = 0;
            float decayGain = 1;
            bool play = false;
            std::uint32_t seed = 1;
        };
        Snapshot snapshotLoopLocked() const;
        void publishStorageLocked (std::unique_ptr<LoopStorage>);
        void collectRetiredStorageLocked();
        void adoptPublishedStorage() noexcept;
        void publishLoopMetadata() noexcept;
        void refreshWaveform() noexcept;
        // Only non-audio methods take this mutex. Audio uses a reader counter
        // and a raw published pointer; retired storage is reclaimed off-thread.
        mutable std::mutex stateMutex;
        std::unique_ptr<LoopStorage> ownedStorage;
        std::vector<std::unique_ptr<LoopStorage>> retiredStorage;
        std::atomic<LoopStorage*> publishedStorage { nullptr };
        std::atomic<unsigned> audioReaders { 0 };
        std::atomic<std::uint64_t> revision { 0 }, savedRevision { 0 };
        LoopStorage* audioStorage = nullptr;
        int activeBank = 0;
        double sourceRate = 48000;
        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        static float protect (float) noexcept;
        static float readCubicWrapped (const std::vector<Sample>&, int length, double position) noexcept;
        void resetSmoother (juce::SmoothedValue<float>&, float, double);
        void beginRecording (double bpm);
        void finishRecording();
        void clearLoop();
        void toggleOverdub();
        void performUndo();
        bool consumeRequest (std::atomic<std::uint32_t>&, std::uint32_t&) noexcept;

        double sr = 48000.0, internalPpq = 0.0, playPosition = 0.0;
        double pendingRecordPpq = 0.0, recordedBpm = 120.0;
        int maximumSamples = 0, loopLength = 0, recordPosition = 0, targetRecordSamples = 0;
        int backupCount = 0, lastBackupIndex = -1;
        bool pendingRecord = false, recording = false, playing = false, overdubbing = false;
        bool undoAvailable = false;
        float playbackDecayGain = 1.0f;
        std::array<float, 2> toneState {}, dcInput {}, dcOutput {};
        double wowPhase = 0.0;
        std::uint32_t mutationSeed = 1;

        std::atomic<std::uint32_t> recordRequests { 0 }, playRequests { 0 }, overdubRequests { 0 };
        std::atomic<std::uint32_t> clearRequests { 0 }, undoRequests { 0 }, mutateRequests { 0 };
        std::uint32_t handledRecord = 0, handledPlay = 0, handledOverdub = 0;
        std::uint32_t handledClear = 0, handledUndo = 0, handledMutate = 0;
        std::array<bool, 6> lastTriggerState {};

        juce::SmoothedValue<float> inputSmooth, overdubSmooth, decaySmooth, mutationSmooth;
        juce::SmoothedValue<float> wowSmooth, toneSmooth, driveSmooth, mixSmooth, outputSmooth;
        std::atomic<float>* barsParam = nullptr;
        std::atomic<float>* quantizeParam = nullptr;
        std::atomic<float>* followTempoParam = nullptr;
        std::atomic<float>* reverseParam = nullptr;
        std::atomic<float>* halfSpeedParam = nullptr;
        std::atomic<float>* inputParam = nullptr;
        std::atomic<float>* overdubParam = nullptr;
        std::atomic<float>* decayParam = nullptr;
        std::atomic<float>* mutationParam = nullptr;
        std::atomic<float>* wowParam = nullptr;
        std::atomic<float>* toneParam = nullptr;
        std::atomic<float>* driveParam = nullptr;
        std::atomic<float>* mixParam = nullptr;
        std::atomic<float>* outputParam = nullptr;
        std::array<std::atomic<float>*, 6> triggerParams {};
    };
}
