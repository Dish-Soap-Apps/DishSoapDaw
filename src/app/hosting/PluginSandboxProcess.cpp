#include "PluginSandboxProcess.h"

#include <new>

namespace dishsoap::plugin_sandbox
{
    Process::Process (juce::File workerExecutable) : worker (std::move (workerExecutable)) {}

    Process::~Process()
    {
        stop();
    }

    juce::File Process::helperBesideCurrentExecutable()
    {
        const auto executable = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
       #if JUCE_WINDOWS
        return executable.getSiblingFile ("Dish Soap Plugin Worker.exe");
       #else
        return executable.getSiblingFile ("Dish Soap Plugin Worker");
       #endif
    }

    bool Process::createExchangeFiles (const Configuration& config)
    {
        const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory);
        const auto stem = "dishsoap-plugin-worker-" + juce::Uuid().toString();
        mapFile = temp.getChildFile (stem + ".map");
        configFile = temp.getChildFile (stem + ".xml");
        stateFile = temp.getChildFile (stem + ".state");
        editorStateFile = temp.getChildFile (stem + ".editor-state");

        {
            juce::FileOutputStream stream (mapFile);
            if (! stream.openedOk()
                || ! stream.setPosition ((juce::int64) sizeof (dsp::PluginSandboxShared) - 1))
                return false;
            stream.writeByte (0);
            stream.flush();
            if (stream.getStatus().failed()) return false;
        }

        mapping = std::make_unique<juce::MemoryMappedFile> (
            mapFile, juce::MemoryMappedFile::readWrite);
        if (mapping->getData() == nullptr
            || mapping->getSize() != sizeof (dsp::PluginSandboxShared))
            return false;
        shared = ::new (mapping->getData()) dsp::PluginSandboxShared();
        dsp::initialisePluginSandboxShared (*shared);
        pipeline = std::make_unique<dsp::PluginSandboxPipeline> (*shared);
        offlineInput = std::make_unique<dsp::SandboxPayload>();
        offlineOutput = std::make_unique<dsp::SandboxPayload>();

        return configFile.replaceWithText (makeConfigurationXml (config)->toString(), false, false);
    }

    juce::Result Process::failStart (juce::String message)
    {
        teardown (1000);
        lastError = std::move (message);
        state.store (State::failed, std::memory_order_release);
        return juce::Result::fail (lastError);
    }

    juce::Result Process::start (const Configuration& config, int timeoutMilliseconds)
    {
        stop();
        state.store (State::starting, std::memory_order_release);
        lastError.clear();
        lastExitCode = 0;
        maximumBlockSize = config.maximumBlockSize;

        if (! worker.existsAsFile())
            return failStart ("Plugin worker helper is missing: " + worker.getFullPathName());
        if (! createExchangeFiles (config))
            return failStart ("Could not create the plugin worker exchange files");

        // The first few workers may ask the desktop's RealtimeKit service for a
        // realtime processing thread (Linux; see core/LinuxRealtime.h). The
        // service serves 15 processes per user by default, and this program
        // and whatever else the user runs need their share, so the rest keep
        // ordinary priority, as every worker did before.
        juce::StringArray arguments { worker.getFullPathName(),
                                      "--plugin-worker", mapFile.getFullPathName(),
                                      "--config", configFile.getFullPathName(),
                                      "--state-exchange", stateFile.getFullPathName(),
                                      "--editor-state-exchange",
                                      editorStateFile.getFullPathName() };
        if (realtimeWorkersInUse.fetch_add (1, std::memory_order_acq_rel) < maximumRealtimeWorkers)
        {
            holdsRealtimeAllowance = true;
            arguments.add ("--realtime");
        }
        else
            realtimeWorkersInUse.fetch_sub (1, std::memory_order_acq_rel);

        child = std::make_unique<juce::ChildProcess>();
        if (! child->start (arguments, 0))
            return failStart ("Could not launch the plugin worker helper");

        const auto timeout = juce::jmax (100, timeoutMilliseconds);
        const auto started = juce::Time::getMillisecondCounterHiRes();
        while (juce::Time::getMillisecondCounterHiRes() - started < (double) timeout)
        {
            const auto workerState = (dsp::SandboxWorkerStatus) shared->workerStatus.load (
                std::memory_order_acquire);
            if (workerState == dsp::SandboxWorkerStatus::ready)
            {
                configFile.deleteFile();
                state.store (State::ready, std::memory_order_release);
                return juce::Result::ok();
            }
            if (workerState == dsp::SandboxWorkerStatus::failed)
            {
                const auto error = dsp::readSandboxWorkerError (*shared);
                lastExitCode = child->isRunning() ? shared->workerErrorCode.load()
                                                  : (int) child->getExitCode();
                return failStart (error.isNotEmpty() ? error : "Plugin worker failed during startup");
            }
            if (child->waitForProcessToFinish (1))
            {
                lastExitCode = (int) child->getExitCode();
                return failStart ("Plugin worker exited during startup with code "
                                  + juce::String (lastExitCode));
            }
        }
        return failStart ("Plugin worker startup exceeded " + juce::String (timeout) + " ms");
    }

    bool Process::processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) noexcept
    {
        if (pipeline == nullptr) return false;
        if (isOfflineMode())
        {
            if (shared == nullptr || offlineInput == nullptr || offlineOutput == nullptr
                || ! isReady()
                || ! dsp::encodeSandboxPayload (*offlineInput, audio, midi))
                return false;

            dsp::PluginSandboxTransport transport (*shared);
            const auto sequence = offlineSequence++;
            if (! transport.submit (*offlineInput, sequence))
                return false;

            const auto started = juce::Time::getMillisecondCounterHiRes();
            while (juce::Time::getMillisecondCounterHiRes() - started < 10000.0)
            {
                if (transport.consume (*offlineOutput, sequence))
                {
                    dsp::decodeSandboxPayload (*offlineOutput, audio, midi);
                    return true;
                }
                const auto workerState = (dsp::SandboxWorkerStatus)
                    shared->workerStatus.load (std::memory_order_acquire);
                if (workerState == dsp::SandboxWorkerStatus::failed
                    || workerState == dsp::SandboxWorkerStatus::stopped)
                    return false;
                juce::Thread::sleep (1);
            }
            transport.abandon (sequence);
            return false;
        }
        return pipeline->process (audio, midi);
    }

    bool Process::processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi,
                                const juce::AudioPlayHead::PositionInfo& position) noexcept
    {
        if (shared != nullptr) dsp::publishSandboxPlayhead (*shared, position);
        return processBlock (audio, midi);
    }

    void Process::setOfflineMode (bool enabled) noexcept
    {
        offlineMode.store (enabled, std::memory_order_release);
        preparedOfflinePass = 0;
        if (shared != nullptr)
        {
            const auto lastSeq = shared->hostHeartbeat.load (std::memory_order_acquire);
            if (lastSeq > 0)
            {
                dsp::PluginSandboxTransport transport (*shared);
                const auto firstToAbandon = lastSeq >= (std::uint64_t) dsp::sandboxSlotCount
                    ? lastSeq - (std::uint64_t) dsp::sandboxSlotCount + 1 : 1;
                for (auto seq = firstToAbandon; seq <= lastSeq; ++seq)
                    transport.abandon (seq);
            }
            if (enabled && isReady())
            {
                const auto started = juce::Time::getMillisecondCounterHiRes();
                while (juce::Time::getMillisecondCounterHiRes() - started < 1000.0)
                {
                    bool allEmpty = true;
                    for (const auto& slot : shared->slots)
                        if (slot.state.load (std::memory_order_acquire)
                            != (std::uint32_t) dsp::SandboxSlotState::empty)
                            allEmpty = false;
                    if (allEmpty) break;
                    const auto workerState = (dsp::SandboxWorkerStatus)
                        shared->workerStatus.load (std::memory_order_acquire);
                    if (workerState == dsp::SandboxWorkerStatus::failed
                        || workerState == dsp::SandboxWorkerStatus::stopped)
                        break;
                    juce::Thread::sleep (1);
                }
            }
            const auto nextSeq = juce::jmax<std::uint64_t> (
                lastSeq + 1, shared->minimumAcceptedSequence.load (std::memory_order_acquire));
            offlineSequence = nextSeq > 0 ? nextSeq : 1;
            if (! enabled && pipeline != nullptr)
                pipeline->syncSequence (offlineSequence);
        }
        else
        {
            offlineSequence = 1;
        }
    }

    bool Process::prepareOfflinePass (std::uint64_t passSerial) noexcept
    {
        if (! isOfflineMode()) return true;
        if (passSerial != 0 && preparedOfflinePass == passSerial) return true;
        if (shared == nullptr || ! isReady()) return false;

        auto sequence = shared->resetCommandSequence.load (std::memory_order_relaxed) + 1;
        if (sequence == 0) sequence = 1;
        shared->resetCommandSequence.store (sequence, std::memory_order_release);
        const auto started = juce::Time::getMillisecondCounterHiRes();
        while (juce::Time::getMillisecondCounterHiRes() - started < 10000.0)
        {
            if (shared->workerResetCommandSequence.load (std::memory_order_acquire)
                == sequence)
            {
                preparedOfflinePass = passSerial;
                return true;
            }
            const auto workerState = (dsp::SandboxWorkerStatus)
                shared->workerStatus.load (std::memory_order_acquire);
            if (workerState == dsp::SandboxWorkerStatus::failed
                || workerState == dsp::SandboxWorkerStatus::stopped)
                return false;
            juce::Thread::sleep (1);
        }
        return false;
    }

    bool Process::setParameterValue (int parameterIndex, float normalisedValue) noexcept
    {
        return shared != nullptr
            && dsp::publishSandboxParameterCommand (*shared, parameterIndex, normalisedValue);
    }

    juce::Result Process::setStateInformation (const juce::MemoryBlock& stateToApply)
    {
        if (! isReady() || shared == nullptr)
            return juce::Result::fail ("Plugin worker is not ready");
        if ((std::int64_t) stateToApply.getSize() > maximumStateBytes)
            return juce::Result::fail ("Plugin state exceeds 16 MB");
        if (isStateUpdatePending())
            return juce::Result::fail ("A plugin state update is already pending");

        juce::TemporaryFile temporary (stateFile);
        auto stream = temporary.getFile().createOutputStream();
        if (stream == nullptr
            || (stateToApply.getSize() > 0
                && ! stream->write (stateToApply.getData(), stateToApply.getSize())))
            return juce::Result::fail ("Could not write the plugin state exchange file");
        stream->flush();
        if (stream->getStatus().failed())
            return juce::Result::fail ("Could not flush the plugin state exchange file");
        stream.reset();
        if (! temporary.overwriteTargetFileWithTemporary())
            return juce::Result::fail ("Could not publish the plugin state exchange file");

        auto sequence = shared->stateCommandSequence.load (std::memory_order_relaxed) + 1;
        if (sequence == 0) sequence = 1;
        shared->stateCommandBytes.store (stateToApply.getSize(), std::memory_order_relaxed);
        shared->stateCommandStatus.store (
            (std::uint32_t) dsp::SandboxStateCommandStatus::pending,
            std::memory_order_relaxed);
        shared->stateCommandSequence.store (sequence, std::memory_order_release);
        return juce::Result::ok();
    }

    bool Process::isStateUpdatePending() const noexcept
    {
        return shared != nullptr
            && shared->stateCommandSequence.load (std::memory_order_acquire)
                != shared->workerStateCommandSequence.load (std::memory_order_acquire);
    }

    bool Process::didLastStateUpdateFail() const noexcept
    {
        return shared != nullptr
            && ! isStateUpdatePending()
            && (dsp::SandboxStateCommandStatus) shared->stateCommandStatus.load (
                   std::memory_order_acquire) == dsp::SandboxStateCommandStatus::failed;
    }

    std::uint64_t Process::getStateCommandSequence() const noexcept
    {
        return shared != nullptr
            ? shared->stateCommandSequence.load (std::memory_order_acquire) : 0;
    }

    std::uint64_t Process::getWorkerStateCommandSequence() const noexcept
    {
        return shared != nullptr
            ? shared->workerStateCommandSequence.load (std::memory_order_acquire) : 0;
    }

    int Process::getParameterCount() const noexcept
    {
        return shared != nullptr ? (int) shared->parameterCount.load (std::memory_order_acquire) : 0;
    }

    bool Process::parameterCapacityWasExceeded() const noexcept
    {
        return shared != nullptr
            && shared->parameterCapacityExceeded.load (std::memory_order_relaxed) != 0;
    }

    std::optional<float> Process::getParameterValue (int parameterIndex) const noexcept
    {
        if (shared == nullptr || parameterIndex < 0 || parameterIndex >= getParameterCount())
            return std::nullopt;
        const auto packed = shared->parameterValues[(size_t) parameterIndex].load (
            std::memory_order_acquire);
        return dsp::sandboxBitsFloat ((std::uint32_t) packed);
    }

    std::uint32_t Process::getParameterRevision (int parameterIndex) const noexcept
    {
        if (shared == nullptr || parameterIndex < 0 || parameterIndex >= getParameterCount())
            return 0;
        return (std::uint32_t) (shared->parameterValues[(size_t) parameterIndex].load (
            std::memory_order_acquire) >> 32);
    }

    std::uint64_t Process::getEditorGestureBeginSequence (int parameterIndex) const noexcept
    {
        return shared != nullptr && parameterIndex >= 0
                && parameterIndex < getParameterCount()
            ? shared->editorGestureBegin[(size_t) parameterIndex].load (
                  std::memory_order_acquire) : 0;
    }

    std::uint64_t Process::getEditorGestureEndSequence (int parameterIndex) const noexcept
    {
        return shared != nullptr && parameterIndex >= 0
                && parameterIndex < getParameterCount()
            ? shared->editorGestureEnd[(size_t) parameterIndex].load (
                  std::memory_order_acquire) : 0;
    }

    bool Process::hasNativeEditor() const noexcept
    {
        return shared != nullptr
            && (getPluginFlags() & dsp::sandboxHasNativeEditor) != 0;
    }

    bool Process::publishEditorCommand (bool open) noexcept
    {
        if (shared == nullptr || ! isReady() || isOfflineMode()
            || (open && ! hasNativeEditor()))
            return false;
        auto sequence = shared->editorCommandSequence.load (std::memory_order_relaxed) + 1;
        if (sequence == 0) sequence = 1;
        shared->editorCommandOpen.store (open ? 1u : 0u, std::memory_order_relaxed);
        shared->editorCommandSequence.store (sequence, std::memory_order_release);
        return true;
    }

    bool Process::openNativeEditor (std::uint64_t ownerWindow) noexcept
    {
        if (shared != nullptr)
            shared->editorOwnerWindow.store (ownerWindow, std::memory_order_relaxed);
        return publishEditorCommand (true);   // its release store publishes the owner too
    }

    std::uint64_t Process::getNativeEditorWindow() const noexcept
    {
        return shared != nullptr
            ? shared->workerEditorWindow.load (std::memory_order_acquire) : 0;
    }

    void Process::closeNativeEditor() noexcept
    {
        (void) publishEditorCommand (false);
        (void) requestNativeEditorStateSnapshot();
    }

    dsp::SandboxEditorStatus Process::getNativeEditorStatus() const noexcept
    {
        return shared != nullptr
            ? (dsp::SandboxEditorStatus) shared->editorStatus.load (std::memory_order_acquire)
            : dsp::SandboxEditorStatus::unavailable;
    }

    std::uint64_t Process::getEditorCommandSequence() const noexcept
    {
        return shared != nullptr
            ? shared->editorCommandSequence.load (std::memory_order_acquire) : 0;
    }

    std::uint64_t Process::getWorkerEditorCommandSequence() const noexcept
    {
        return shared != nullptr
            ? shared->workerEditorCommandSequence.load (std::memory_order_acquire) : 0;
    }

    bool Process::requestNativeEditorStateSnapshot() noexcept
    {
        if (shared == nullptr || ! isReady() || isOfflineMode()) return false;
        auto sequence = shared->editorStateRequestSequence.load (
            std::memory_order_relaxed) + 1;
        if (sequence == 0) sequence = 1;
        shared->editorStateRequestSequence.store (sequence, std::memory_order_release);
        return true;
    }

    bool Process::consumeNativeEditorState (juce::MemoryBlock& destination)
    {
        destination.reset();
        if (shared == nullptr || ! isReady()) return false;
        const auto sequence = shared->workerEditorStateSequence.load (
            std::memory_order_acquire);
        if (sequence == 0
            || sequence == shared->hostEditorStateSequence.load (
                               std::memory_order_relaxed))
            return false;
        const auto bytes = shared->editorStateBytes.load (std::memory_order_relaxed);
        if (bytes > (std::uint64_t) maximumStateBytes
            || ! editorStateFile.existsAsFile()
            || editorStateFile.getSize() != (juce::int64) bytes
            || (bytes > 0 && ! editorStateFile.loadFileAsData (destination))
            || destination.getSize() != (size_t) bytes)
            return false;
        shared->hostEditorStateSequence.store (sequence, std::memory_order_release);
        return true;
    }

    Process::State Process::poll()
    {
        if (shared != nullptr)
        {
            const auto workerState = (dsp::SandboxWorkerStatus) shared->workerStatus.load (
                std::memory_order_acquire);
            if (workerState == dsp::SandboxWorkerStatus::failed)
            {
                lastError = dsp::readSandboxWorkerError (*shared);
                lastExitCode = shared->workerErrorCode.load (std::memory_order_relaxed);
                state.store (State::failed, std::memory_order_release);
            }
        }
        if (child != nullptr && ! child->isRunning() && getState() == State::ready)
        {
            lastExitCode = (int) child->getExitCode();
            if (lastError.isEmpty())
                lastError = "Plugin worker exited unexpectedly with code "
                            + juce::String (lastExitCode);
            state.store (State::failed, std::memory_order_release);
        }
        return getState();
    }

    void Process::teardown (int timeoutMilliseconds)
    {
        if (shared != nullptr)
            shared->shutdown.store (1, std::memory_order_release);
        if (child != nullptr && child->isRunning())
        {
            if (! child->waitForProcessToFinish (juce::jmax (0, timeoutMilliseconds)))
            {
                child->kill();
                child->waitForProcessToFinish (1000);
            }
        }
        child.reset();
        if (holdsRealtimeAllowance)
        {
            holdsRealtimeAllowance = false;
            realtimeWorkersInUse.fetch_sub (1, std::memory_order_acq_rel);
        }
        pipeline.reset();
        offlineInput.reset();
        offlineOutput.reset();
        offlineMode.store (false, std::memory_order_relaxed);
        offlineSequence = 1;
        preparedOfflinePass = 0;
        if (shared != nullptr)
        {
            shared->~PluginSandboxShared();
            shared = nullptr;
        }
        mapping.reset();
        if (configFile.existsAsFile()) configFile.deleteFile();
        if (stateFile.existsAsFile()) stateFile.deleteFile();
        if (editorStateFile.existsAsFile()) editorStateFile.deleteFile();
        if (mapFile.existsAsFile()) mapFile.deleteFile();
        configFile = juce::File();
        stateFile = juce::File();
        editorStateFile = juce::File();
        mapFile = juce::File();
        maximumBlockSize = 0;
    }

    void Process::stop (int timeoutMilliseconds)
    {
        teardown (timeoutMilliseconds);
        state.store (State::stopped, std::memory_order_release);
    }

    int Process::getPluginLatencySamples() const noexcept
    {
        return shared != nullptr ? shared->pluginLatencySamples.load (std::memory_order_relaxed) : 0;
    }

    std::uint32_t Process::getPluginFlags() const noexcept
    {
        return shared != nullptr ? shared->pluginFlags.load (std::memory_order_relaxed) : 0;
    }

    std::uint32_t Process::getClapHostChangeFlags() const noexcept
    {
        return shared != nullptr
            ? shared->clapHostChangeFlags.load (std::memory_order_acquire) : 0;
    }

    std::uint64_t Process::getClapHostChangeSequence() const noexcept
    {
        return shared != nullptr
            ? shared->clapHostChangeSequence.load (std::memory_order_acquire) : 0;
    }

    std::uint64_t Process::getLoadedStateBytes() const noexcept
    {
        return shared != nullptr ? shared->loadedStateBytes.load (std::memory_order_relaxed) : 0;
    }

    std::uint64_t Process::getFallbackCount() const noexcept
    {
        return pipeline != nullptr ? pipeline->getFallbackCount() : 0;
    }

    std::uint64_t Process::getWorkerHeartbeat() const noexcept
    {
        return shared != nullptr ? shared->workerHeartbeat.load (std::memory_order_relaxed) : 0;
    }

    std::uint64_t Process::getWorkerPlayheadSequence() const noexcept
    {
        return shared != nullptr
            ? shared->workerPlayheadSequence.load (std::memory_order_relaxed) : 0;
    }
}
