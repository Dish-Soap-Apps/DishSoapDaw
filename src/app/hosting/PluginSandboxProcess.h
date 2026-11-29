#pragma once

#include "PluginSandboxConfig.h"
#include "PluginRenderProxy.h"
#include "dsp/PluginSandboxTransport.h"

#include <atomic>
#include <memory>
#include <optional>

namespace dishsoap::plugin_sandbox
{
    // Owns one native-plugin worker process and its shared-memory exchange.
    // start(), poll() and stop() are control-thread operations. Once start()
    // succeeds, processBlock() is allocation-free and must be the only method
    // called by the audio thread. The owner must detach it from audio before
    // stop() or destruction.
    class Process final : public PluginRenderProxy
    {
    public:
        enum class State { stopped, starting, ready, failed };

        static juce::File helperBesideCurrentExecutable();
        explicit Process (juce::File workerExecutable = helperBesideCurrentExecutable());
        ~Process() override;

        juce::Result start (const Configuration&, int timeoutMilliseconds = 10000);
        void stop (int timeoutMilliseconds = 2000);

        // Never waits for the worker. Output is one block late; if the matching
        // wet response misses its boundary, PluginSandboxPipeline emits the
        // corresponding delayed dry block and rejects any later stale result.
        bool processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) noexcept;
        bool processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&,
                           const juce::AudioPlayHead::PositionInfo&) noexcept override;
        bool prepareOfflinePass (std::uint64_t passSerial) noexcept override;
        void setOfflineMode (bool enabled) noexcept;
        bool isOfflineMode() const noexcept
        {
            return offlineMode.load (std::memory_order_acquire);
        }

        bool setParameterValue (int parameterIndex, float normalisedValue) noexcept override;
        juce::Result setStateInformation (const juce::MemoryBlock&);
        bool isStateUpdatePending() const noexcept;
        bool didLastStateUpdateFail() const noexcept;
        std::uint64_t getStateCommandSequence() const noexcept;
        std::uint64_t getWorkerStateCommandSequence() const noexcept;
        int getParameterCount() const noexcept override;
        int getLatencySamples() const noexcept override
        {
            return isOfflineMode() ? getPluginLatencySamples() : getTotalLatencySamples();
        }
        bool acceptsMidi() const noexcept override
        {
            return (getPluginFlags() & dsp::sandboxAcceptsMidi) != 0;
        }
        bool parameterCapacityWasExceeded() const noexcept;
        std::optional<float> getParameterValue (int parameterIndex) const noexcept;
        std::uint32_t getParameterRevision (int parameterIndex) const noexcept;
        std::uint64_t getEditorGestureBeginSequence (int parameterIndex) const noexcept;
        std::uint64_t getEditorGestureEndSequence (int parameterIndex) const noexcept;
        bool hasNativeEditor() const noexcept;
        // ownerWindow: native id of the window the worker's editor should stay
        // above (X11; 0 = none). Read by the worker each time it opens.
        bool openNativeEditor (std::uint64_t ownerWindow = 0) noexcept;
        void closeNativeEditor() noexcept;
        // The worker's open editor window (X11 id; 0 when closed or elsewhere).
        std::uint64_t getNativeEditorWindow() const noexcept;
        dsp::SandboxEditorStatus getNativeEditorStatus() const noexcept;
        std::uint64_t getEditorCommandSequence() const noexcept;
        std::uint64_t getWorkerEditorCommandSequence() const noexcept;
        bool requestNativeEditorStateSnapshot() noexcept;
        bool consumeNativeEditorState (juce::MemoryBlock& destination);

        // Refreshes child/status state without blocking. Call from a control
        // thread periodically; audio remains on the delayed-dry path if a
        // worker disappears until the engine replaces this controller.
        State poll();
        State getState() const noexcept { return state.load (std::memory_order_acquire); }
        bool isReady() const noexcept { return getState() == State::ready; }

        // Linux: how many running workers were told they may ask for a
        // realtime processing thread, and the most that are at once.
        static int realtimeAllowancesInUse() noexcept   { return realtimeWorkersInUse.load (std::memory_order_acquire); }
        static int realtimeAllowanceLimit() noexcept    { return maximumRealtimeWorkers; }
        const juce::String& getLastError() const noexcept { return lastError; }
        int getLastExitCode() const noexcept { return lastExitCode; }

        int getPluginLatencySamples() const noexcept;
        int getPipelineLatencySamples() const noexcept { return maximumBlockSize; }
        int getTotalLatencySamples() const noexcept
        {
            return getPipelineLatencySamples() + getPluginLatencySamples();
        }
        std::uint32_t getPluginFlags() const noexcept;
        std::uint32_t getClapHostChangeFlags() const noexcept;
        std::uint64_t getClapHostChangeSequence() const noexcept;
        std::uint64_t getLoadedStateBytes() const noexcept;
        std::uint64_t getFallbackCount() const noexcept;
        std::uint64_t getWorkerHeartbeat() const noexcept;
        std::uint64_t getWorkerPlayheadSequence() const noexcept;

    private:
        juce::Result failStart (juce::String);
        void teardown (int timeoutMilliseconds);
        bool createExchangeFiles (const Configuration&);
        bool publishEditorCommand (bool open) noexcept;

        juce::File worker, mapFile, configFile, stateFile, editorStateFile;
        std::unique_ptr<juce::ChildProcess> child;
        // How many workers at once are told they may ask for a realtime
        // thread, and whether this one is among them.
        static constexpr int maximumRealtimeWorkers = 8;
        static inline std::atomic<int> realtimeWorkersInUse { 0 };
        bool holdsRealtimeAllowance = false;
        std::unique_ptr<juce::MemoryMappedFile> mapping;
        dsp::PluginSandboxShared* shared = nullptr;
        std::unique_ptr<dsp::PluginSandboxPipeline> pipeline;
        std::atomic<State> state { State::stopped };
        juce::String lastError;
        int lastExitCode = 0;
        int maximumBlockSize = 0;
        std::unique_ptr<dsp::SandboxPayload> offlineInput, offlineOutput;
        std::atomic<bool> offlineMode { false };
        std::uint64_t offlineSequence = 1;
        std::uint64_t preparedOfflinePass = 0;

        JUCE_DECLARE_NON_COPYABLE (Process)
    };
}
