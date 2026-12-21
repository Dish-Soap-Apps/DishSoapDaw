#include "core/LinuxRealtime.h"
#include "PluginSandboxConfig.h"
#include "ClapPluginFormat.h"
#include "dsp/PluginSandboxTransport.h"
#include "ui/DesktopWindowOwnership.h"

#include <juce_audio_utils/juce_audio_utils.h>

#include <array>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>

namespace
{
    using Shared = dishsoap::dsp::PluginSandboxShared;

    class SandboxPlayHead final : public juce::AudioPlayHead
    {
    public:
        explicit SandboxPlayHead (Shared& memory) : shared (memory) {}

        juce::Optional<PositionInfo> getPosition() const override
        {
            dishsoap::dsp::SandboxPlayheadData data;
            std::uint64_t sequence = 0;
            if (! dishsoap::dsp::readSandboxPlayhead (shared, data, &sequence))
                return juce::nullopt;
            shared.workerPlayheadSequence.store (sequence, std::memory_order_relaxed);

            PositionInfo info;
            const auto flags = data.flags;
            if ((flags & dishsoap::dsp::sandboxHasTimeSamples) != 0)
                info.setTimeInSamples (data.timeInSamples);
            if ((flags & dishsoap::dsp::sandboxHasTimeSeconds) != 0)
                info.setTimeInSeconds (data.timeInSeconds);
            if ((flags & dishsoap::dsp::sandboxHasBpm) != 0)
                info.setBpm (data.bpm);
            if ((flags & dishsoap::dsp::sandboxHasTimeSignature) != 0)
                info.setTimeSignature (TimeSignature { data.timeSignatureNumerator,
                                                       data.timeSignatureDenominator });
            if ((flags & dishsoap::dsp::sandboxHasPpqPosition) != 0)
                info.setPpqPosition (data.ppqPosition);
            if ((flags & dishsoap::dsp::sandboxHasLastBarPpq) != 0)
                info.setPpqPositionOfLastBarStart (data.lastBarPpq);
            if ((flags & dishsoap::dsp::sandboxHasBarCount) != 0)
                info.setBarCount (data.barCount);
            if ((flags & dishsoap::dsp::sandboxHasLoopPoints) != 0)
                info.setLoopPoints (LoopPoints { data.loopStartPpq, data.loopEndPpq });
            info.setIsPlaying ((flags & dishsoap::dsp::sandboxIsPlaying) != 0);
            info.setIsRecording ((flags & dishsoap::dsp::sandboxIsRecording) != 0);
            info.setIsLooping ((flags & dishsoap::dsp::sandboxIsLooping) != 0);
            return info;
        }

        void acknowledgeForBlock() const
        {
            dishsoap::dsp::SandboxPlayheadData ignored;
            std::uint64_t sequence = 0;
            if (dishsoap::dsp::readSandboxPlayhead (shared, ignored, &sequence))
                shared.workerPlayheadSequence.store (sequence, std::memory_order_relaxed);
        }

    private:
        Shared& shared;
    };

    class ParameterMirror final : public juce::AudioProcessorListener,
                                  private juce::AudioProcessorParameter::Listener
    {
    public:
        ParameterMirror (juce::AudioProcessor& owner, Shared& memory)
            : processor (owner), shared (memory)
        {
            processor.addListener (this);
            for (auto* parameter : processor.getParameters())
                if (parameter != nullptr) parameter->addListener (this);
            publishClapHostChanges();
        }

        ~ParameterMirror() override
        {
            for (auto* parameter : processor.getParameters())
                if (parameter != nullptr) parameter->removeListener (this);
            processor.removeListener (this);
        }

        void audioProcessorParameterChanged (juce::AudioProcessor*, int index,
                                             float value) override
        {
            dishsoap::dsp::publishSandboxParameterValue (shared, index, value);
        }

        void audioProcessorChanged (juce::AudioProcessor* owner,
                                    const ChangeDetails& details) override
        {
            if (details.latencyChanged && owner != nullptr)
                shared.pluginLatencySamples.store (owner->getLatencySamples(),
                                                   std::memory_order_relaxed);
            if ((details.programChanged || details.nonParameterStateChanged)
                && ! suppressOpaqueState.load (std::memory_order_acquire))
                opaqueStateDirty.store (true, std::memory_order_release);
            publishClapHostChanges();
        }

        void parameterValueChanged (int, float) override {}

        void parameterGestureChanged (int index, bool starting) override
        {
            dishsoap::dsp::publishSandboxEditorGesture (shared, index, starting);
        }

        void beginHostStateMutation() noexcept
        {
            suppressOpaqueState.store (true, std::memory_order_release);
        }

        void endHostStateMutation() noexcept
        {
            suppressOpaqueState.store (false, std::memory_order_release);
        }

        bool consumeOpaqueStateDirty() noexcept
        {
            return opaqueStateDirty.exchange (false, std::memory_order_acq_rel);
        }

    private:
        void publishClapHostChanges()
        {
            auto* source = dynamic_cast<dishsoap::ClapHostChangeSource*> (&processor);
            if (source == nullptr) return;
            const auto changes = source->consumeClapHostChanges();
            if (changes == 0) return;
            shared.clapHostChangeFlags.fetch_or (changes, std::memory_order_acq_rel);
            auto sequence = shared.clapHostChangeSequence.load (std::memory_order_relaxed) + 1;
            if (sequence == 0) sequence = 1;
            shared.clapHostChangeSequence.store (sequence, std::memory_order_release);
        }

        juce::AudioProcessor& processor;
        Shared& shared;
        std::atomic<bool> suppressOpaqueState { false };
        std::atomic<bool> opaqueStateDirty { false };
    };

    void applyParameterCommands (Shared& shared, juce::AudioProcessor& processor)
    {
        const auto& parameters = processor.getParameters();
        for (int wordIndex = 0; wordIndex < dishsoap::dsp::sandboxParameterDirtyWords;
             ++wordIndex)
        {
            auto dirty = shared.parameterDirty[(size_t) wordIndex].exchange (
                0, std::memory_order_acquire);
            while (dirty != 0)
            {
                int bit = 0;
                auto probe = dirty;
                while ((probe & 1u) == 0) { ++bit; probe >>= 1; }
                dirty &= dirty - 1;
                const int index = wordIndex * 64 + bit;
                if (index >= parameters.size()) continue;
                const auto packed = shared.parameterCommands[(size_t) index].load (
                    std::memory_order_acquire);
                parameters[index]->setValueNotifyingHost (
                    dishsoap::dsp::sandboxBitsFloat ((std::uint32_t) packed));
            }
        }
    }

    void applyStateCommand (Shared& shared, juce::AudioProcessor& processor,
                            ParameterMirror& mirror, const juce::File& stateFile)
    {
        const auto requested = shared.stateCommandSequence.load (std::memory_order_acquire);
        if (requested == 0
            || requested == shared.workerStateCommandSequence.load (std::memory_order_relaxed))
            return;

        const auto expectedBytes = shared.stateCommandBytes.load (std::memory_order_relaxed);
        auto status = dishsoap::dsp::SandboxStateCommandStatus::failed;
        if (expectedBytes <= (std::uint64_t) dishsoap::plugin_sandbox::maximumStateBytes
            && stateFile.existsAsFile()
            && stateFile.getSize() == (juce::int64) expectedBytes)
        {
            juce::MemoryBlock state;
            const bool loaded = expectedBytes == 0 || stateFile.loadFileAsData (state);
            if (loaded && state.getSize() == (size_t) expectedBytes)
            {
                mirror.beginHostStateMutation();
                processor.setStateInformation (state.getData(), (int) state.getSize());
                mirror.endHostStateMutation();
                const auto& parameters = processor.getParameters();
                const int count = juce::jmin (parameters.size(),
                                              dishsoap::dsp::sandboxMaxParameters);
                for (int index = 0; index < count; ++index)
                    dishsoap::dsp::publishSandboxParameterValue (
                        shared, index, parameters[index]->getValue());
                shared.pluginLatencySamples.store (processor.getLatencySamples(),
                                                   std::memory_order_relaxed);
                shared.loadedStateBytes.store (state.getSize(), std::memory_order_relaxed);
                status = dishsoap::dsp::SandboxStateCommandStatus::applied;
            }
        }

        shared.stateCommandStatus.store ((std::uint32_t) status, std::memory_order_relaxed);
        shared.workerStateCommandSequence.store (requested, std::memory_order_release);
    }

    void applyResetCommand (Shared& shared, juce::AudioProcessor& processor)
    {
        const auto requested = shared.resetCommandSequence.load (std::memory_order_acquire);
        if (requested == 0
            || requested == shared.workerResetCommandSequence.load (
                                   std::memory_order_relaxed))
            return;
        processor.reset();
        shared.workerResetCommandSequence.store (requested, std::memory_order_release);
    }

    juce::String valueAfter (const juce::StringArray& args, const juce::String& option)
    {
        const int index = args.indexOf (option);
        return juce::isPositiveAndBelow (index + 1, args.size()) ? args[index + 1] : juce::String();
    }

    int fail (Shared& shared, int code, const juce::String& message)
    {
        dishsoap::dsp::publishSandboxWorkerFailure (shared, code, message);
        return code;
    }

    int runTransportSelfTest (Shared& shared)
    {
        shared.workerStatus.store ((std::uint32_t) dishsoap::dsp::SandboxWorkerStatus::ready,
                                   std::memory_order_release);
        dishsoap::dsp::PluginSandboxTransport transport (shared);
        while (shared.shutdown.load (std::memory_order_acquire) == 0)
        {
            if (auto* slot = transport.claimNext())
            {
                for (std::uint32_t channel = 0; channel < slot->payload.channels; ++channel)
                    juce::FloatVectorOperations::multiply (
                        slot->payload.audio[(size_t) channel].data(), 2.0f,
                        (int) slot->payload.samples);
                transport.complete (*slot);
            }
            else
                juce::Thread::sleep (1);
        }
        shared.workerStatus.store ((std::uint32_t) dishsoap::dsp::SandboxWorkerStatus::stopped,
                                   std::memory_order_release);
        return 0;
    }

    class NativeEditorWindow final : public juce::DocumentWindow
    {
    public:
        NativeEditorWindow (const juce::String& name, std::function<void()> closeRequested)
            : DocumentWindow (name, juce::Colours::black,
                              juce::DocumentWindow::closeButton
                                  | juce::DocumentWindow::minimiseButton,
                              true), onCloseRequested (std::move (closeRequested))
        {
            setUsingNativeTitleBar (true);
            setResizable (true, false);
            setAlwaysOnTop (false);
        }

        void closeButtonPressed() override
        {
            if (onCloseRequested) onCloseRequested();
        }

    private:
        std::function<void()> onCloseRequested;
    };

    // Lives on this helper's JUCE message thread. The audio thread continues
    // processing the same plugin instance, exactly as a conventional DAW runs
    // a native editor on its UI thread and processBlock on its audio thread.
    class NativeEditorController
    {
    public:
        NativeEditorController (Shared& memory, juce::AudioPluginInstance& owner,
                                ParameterMirror& parameterMirror,
                                std::mutex& accessMutex,
                                juce::File stateExchangeFile)
            : shared (memory), processor (owner), mirror (parameterMirror),
              pluginMutex (accessMutex), editorStateFile (std::move (stateExchangeFile))
        {
            shared.editorStatus.store (
                (std::uint32_t) (processor.hasEditor()
                    ? dishsoap::dsp::SandboxEditorStatus::closed
                    : dishsoap::dsp::SandboxEditorStatus::unavailable),
                std::memory_order_release);
        }

        ~NativeEditorController() { closeWindow(); }

        void poll()
        {
            if (userCloseRequested)
            {
                userCloseRequested = false;
                closeWindow();
                statePending = true;
                forcePublishState = true;
            }

            statePending = mirror.consumeOpaqueStateDirty() || statePending;
            const auto snapshotRequest = shared.editorStateRequestSequence.load (
                std::memory_order_acquire);
            if (snapshotRequest != shared.workerEditorStateRequestSequence.load (
                                       std::memory_order_relaxed))
            {
                pendingStateRequest = snapshotRequest;
                statePending = true;
            }
            publishStateIfReady();

            const auto requested = shared.editorCommandSequence.load (std::memory_order_acquire);
            if (requested == 0
                || requested == shared.workerEditorCommandSequence.load (
                                    std::memory_order_relaxed))
                return;

            if (shared.editorCommandOpen.load (std::memory_order_relaxed) != 0)
                openWindow();
            else
                closeWindow();
            shared.workerEditorCommandSequence.store (requested, std::memory_order_release);
        }

        void closeWindow()
        {
            shared.workerEditorWindow.store (0, std::memory_order_release);
            if (window != nullptr)
                window->setContentNonOwned (nullptr, false);
            window.reset();
            editor.reset();
            shared.editorStatus.store (
                (std::uint32_t) (processor.hasEditor()
                    ? dishsoap::dsp::SandboxEditorStatus::closed
                    : dishsoap::dsp::SandboxEditorStatus::unavailable),
                std::memory_order_release);
        }

    private:
        // X11 (desktop_windows does nothing elsewhere): keep this editor above
        // Dish Soap's main window as its tool window, like an in-process
        // plug-in window, and let drops through to the plug-in's own window
        // inside ours. Publishing the id lets the host recognise this window
        // under the pointer during a drag.
        void attachToHostWindow()
        {
            using namespace dishsoap::desktop_windows;
            const auto own = nativeWindowId (*window);
            const auto owner = shared.editorOwnerWindow.load (std::memory_order_relaxed);
            if (own == 0)
                return;
            if (owner != 0)
                setOwnerWindowId (own, owner);
            stopAcceptingDrops (own);
            shared.workerEditorWindow.store (own, std::memory_order_release);
        }

        void publishStateIfReady()
        {
            if (! statePending
                || shared.workerEditorStateSequence.load (std::memory_order_acquire)
                    != shared.hostEditorStateSequence.load (std::memory_order_acquire))
                return;
            // Defer unsolicited background snapshots while transport is playing,
            // but always honour explicit host snapshot requests and editor close.
            if (pendingStateRequest == 0 && ! forcePublishState)
            {
                dishsoap::dsp::SandboxPlayheadData position;
                if (dishsoap::dsp::readSandboxPlayhead (shared, position)
                    && (position.flags & dishsoap::dsp::sandboxIsPlaying) != 0)
                    return;
            }

            shared.editorStateStatus.store (
                (std::uint32_t) dishsoap::dsp::SandboxStateCommandStatus::pending,
                std::memory_order_relaxed);
            juce::MemoryBlock state;
            {
                std::lock_guard<std::mutex> lock (pluginMutex);
                processor.getStateInformation (state);
            }
            if ((std::int64_t) state.getSize()
                > dishsoap::plugin_sandbox::maximumStateBytes)
            {
                shared.editorStateStatus.store (
                    (std::uint32_t) dishsoap::dsp::SandboxStateCommandStatus::failed,
                    std::memory_order_release);
                statePending = false;
                if (pendingStateRequest != 0)
                    shared.workerEditorStateRequestSequence.store (
                        pendingStateRequest, std::memory_order_release);
                pendingStateRequest = 0;
                return;
            }

            juce::TemporaryFile temporary (editorStateFile);
            auto stream = temporary.getFile().createOutputStream();
            const bool wrote = stream != nullptr
                && (state.isEmpty() || stream->write (state.getData(), state.getSize()));
            if (stream != nullptr) stream->flush();
            const bool published = wrote && stream->getStatus().wasOk();
            stream.reset();
            if (! published || ! temporary.overwriteTargetFileWithTemporary())
            {
                shared.editorStateStatus.store (
                    (std::uint32_t) dishsoap::dsp::SandboxStateCommandStatus::failed,
                    std::memory_order_release);
                return;
            }

            auto sequence = shared.workerEditorStateSequence.load (
                std::memory_order_relaxed) + 1;
            if (sequence == 0) sequence = 1;
            shared.editorStateBytes.store (state.getSize(), std::memory_order_relaxed);
            shared.editorStateStatus.store (
                (std::uint32_t) dishsoap::dsp::SandboxStateCommandStatus::applied,
                std::memory_order_relaxed);
            shared.workerEditorStateSequence.store (sequence, std::memory_order_release);
            statePending = false;
            forcePublishState = false;
            if (pendingStateRequest != 0)
                shared.workerEditorStateRequestSequence.store (
                    pendingStateRequest, std::memory_order_release);
            pendingStateRequest = 0;
        }

        void openWindow()
        {
            if (window != nullptr)
            {
                attachToHostWindow();   // the host's window may have changed since
                window->setVisible (true);
                window->toFront (true);
                shared.editorStatus.store (
                    (std::uint32_t) dishsoap::dsp::SandboxEditorStatus::open,
                    std::memory_order_release);
                return;
            }
            if (! processor.hasEditor())
            {
                shared.editorStatus.store (
                    (std::uint32_t) dishsoap::dsp::SandboxEditorStatus::unavailable,
                    std::memory_order_release);
                return;
            }

            shared.editorStatus.store (
                (std::uint32_t) dishsoap::dsp::SandboxEditorStatus::opening,
                std::memory_order_release);
            editor.reset (processor.createEditorAndMakeActive());
            if (editor == nullptr)
            {
                shared.editorStatus.store (
                    (std::uint32_t) dishsoap::dsp::SandboxEditorStatus::failed,
                    std::memory_order_release);
                return;
            }

            window = std::make_unique<NativeEditorWindow> (
                processor.getName() + juce::String::fromUTF8 (" — isolated native editor"),
                [this] { userCloseRequested = true; });
            window->setContentNonOwned (editor.get(), true);
            const int width = juce::jmax (260, editor->getWidth());
            const int height = juce::jmax (90, editor->getHeight());
            window->centreWithSize (width, height);
            attachToHostWindow();   // before it is shown, so the window manager sees it at once
            window->setVisible (true);
            window->toFront (true);
            shared.editorStatus.store (
                (std::uint32_t) dishsoap::dsp::SandboxEditorStatus::open,
                std::memory_order_release);
        }

        Shared& shared;
        juce::AudioPluginInstance& processor;
        ParameterMirror& mirror;
        std::mutex& pluginMutex;
        juce::File editorStateFile;
        std::unique_ptr<juce::AudioProcessorEditor> editor;
        std::unique_ptr<NativeEditorWindow> window;
        bool userCloseRequested = false;
        bool statePending = false;
        bool forcePublishState = false;
        std::uint64_t pendingStateRequest = 0;
    };

    int runPluginWorker (Shared& shared, const juce::File& configFile,
                         const juce::File& stateFile,
                         const juce::File& editorStateFile,
                         bool mayAskForRealtime)
    {
        using namespace dishsoap;
        using namespace dishsoap::dsp;

        shared.workerStatus.store ((std::uint32_t) SandboxWorkerStatus::loading,
                                   std::memory_order_release);
        if (! configFile.existsAsFile() || configFile.getSize() <= 0
            || configFile.getSize() > plugin_sandbox::maximumConfigBytes)
            return fail (shared, 10, "Plugin worker configuration is missing or too large");

        plugin_sandbox::Configuration config;
        const auto parsed = plugin_sandbox::parseConfigurationXml (
            configFile.loadFileAsString(), config);
        if (parsed.failed())
            return fail (shared, 11, parsed.getErrorMessage());

        juce::AudioPluginFormatManager formats;
        juce::addDefaultFormatsToManager (formats);
        addClapFormatToManager (formats);
        juce::String error;
        auto instance = formats.createPluginInstance (config.description, config.sampleRate,
                                                      config.maximumBlockSize, error);
        if (instance == nullptr)
            return fail (shared, 12, "Plugin failed to load: "
                         + (error.isNotEmpty() ? error : config.description.name));

        // State may define a CLAP plugin's audio/note port list. Restore it
        // while the instance is still inactive, then let the adapter reconcile
        // its JUCE buses before applying the host's matching worker layout.
        if (! config.state.isEmpty())
        {
            instance->setStateInformation (config.state.getData(), (int) config.state.getSize());
            if (dynamic_cast<ClapHostChangeSource*> (instance.get()) != nullptr)
                if (auto* manager = juce::MessageManager::getInstanceWithoutCreating())
                    manager->runDispatchLoopUntil (20);
        }

        if (! config.busesLayout.inputBuses.isEmpty()
            || ! config.busesLayout.outputBuses.isEmpty())
        {
            if (! instance->setBusesLayout (config.busesLayout))
                return fail (shared, 15, "Plugin rejected the requested worker bus layout");
            instance->setRateAndBufferSizeDetails (config.sampleRate,
                                                   config.maximumBlockSize);
        }
        else
        {
            if (config.midiEffectOnly || instance->isMidiEffect())
                instance->setPlayConfigDetails (0, 0, config.sampleRate,
                                                config.maximumBlockSize);
            else
                instance->setPlayConfigDetails (config.description.isInstrument ? 0 : 2, 2,
                                                config.sampleRate,
                                                config.maximumBlockSize);
        }
        instance->prepareToPlay (config.sampleRate, config.maximumBlockSize);
        if (auto* source = dynamic_cast<ClapHostChangeSource*> (instance.get()))
        {
            source->consumeClapHostChanges();
            source->resumeAfterClapHostChanges();
            source->freezeClapParameterTopology();
        }

        SandboxPlayHead playHead (shared);
        instance->setPlayHead (&playHead);
        ParameterMirror parameterMirror (*instance, shared);
        const auto& parameters = instance->getParameters();
        const auto parameterCount = juce::jmin (parameters.size(), sandboxMaxParameters);
        shared.parameterCapacityExceeded.store (parameters.size() > sandboxMaxParameters ? 1u : 0u,
                                                std::memory_order_relaxed);
        for (int index = 0; index < parameterCount; ++index)
        {
            const auto word = sandboxParameterWord (1, parameters[index]->getValue());
            shared.parameterCommands[(size_t) index].store (word, std::memory_order_relaxed);
            shared.parameterValues[(size_t) index].store (word, std::memory_order_relaxed);
        }
        shared.parameterCount.store ((std::uint32_t) parameterCount, std::memory_order_release);

        std::uint32_t flags = 0;
        if (instance->acceptsMidi()) flags |= sandboxAcceptsMidi;
        if (instance->producesMidi()) flags |= sandboxProducesMidi;
        if (config.description.isInstrument) flags |= sandboxIsInstrument;
        if (config.midiEffectOnly || instance->isMidiEffect()) flags |= sandboxIsMidiEffect;
        if (instance->hasEditor()) flags |= sandboxHasNativeEditor;
        shared.pluginFlags.store (flags, std::memory_order_relaxed);
        shared.editorStatus.store (
            (std::uint32_t) (instance->hasEditor()
                ? SandboxEditorStatus::closed : SandboxEditorStatus::unavailable),
            std::memory_order_relaxed);
        shared.pluginLatencySamples.store (instance->getLatencySamples(), std::memory_order_relaxed);
        shared.loadedStateBytes.store (config.state.getSize(), std::memory_order_relaxed);
        shared.workerStatus.store ((std::uint32_t) SandboxWorkerStatus::ready,
                                   std::memory_order_release);

        PluginSandboxTransport transport (shared);
        juce::MidiBuffer midi;
        midi.ensureSize (sandboxMaxMidiBytes + sandboxMaxMidiEvents * 16);
        std::array<float*, sandboxMaxChannels> channels {};

        std::mutex pluginAccessMutex;
        NativeEditorController editorController (shared, *instance, parameterMirror,
                                                 pluginAccessMutex, editorStateFile);
        std::atomic<bool> processingFinished { false };
        std::atomic<int> processingThreadId { 0 };
        juce::uint32 realtimeAskNotBefore = 0;
        bool realtimeWasGranted = false, realtimeLossSeen = false;
        std::thread processingThread ([&]
        {
            processingThreadId.store (realtime::currentThreadId(), std::memory_order_release);
            try
            {
                while (shared.shutdown.load (std::memory_order_acquire) == 0)
                {
                    {
                        std::lock_guard<std::mutex> lock (pluginAccessMutex);
                        applyResetCommand (shared, *instance);
                    }
                    auto* slot = transport.claimNext();
                    if (slot == nullptr)
                    {
                        juce::Thread::sleep (1);
                        continue;
                    }

                    auto& payload = slot->payload;
                    {
                        std::lock_guard<std::mutex> lock (pluginAccessMutex);
                        applyParameterCommands (shared, *instance);
                        playHead.acknowledgeForBlock();
                        const int samples = juce::jlimit (0, sandboxMaxSamples,
                                                          (int) payload.samples);
                        const int suppliedChannels = juce::jlimit (0, sandboxMaxChannels,
                                                                   (int) payload.channels);
                        const bool midiEffect = config.midiEffectOnly || instance->isMidiEffect();
                        const int processChannels = midiEffect ? 0 : juce::jlimit (
                            1, sandboxMaxChannels,
                            juce::jmax (suppliedChannels, instance->getTotalNumOutputChannels()));
                        for (int channel = 0; channel < processChannels; ++channel)
                        {
                            channels[(size_t) channel] = payload.audio[(size_t) channel].data();
                            if (channel >= suppliedChannels)
                                juce::FloatVectorOperations::clear (channels[(size_t) channel],
                                                                    samples);
                        }
                        juce::AudioBuffer<float> audio (channels.data(), processChannels, samples);
                        decodeSandboxMidi (payload, midi, samples);
                        instance->processBlock (audio, midi);
                        // A MIDI-only insert transforms the timed MIDI stream but must
                        // leave the track's audio payload byte-for-byte unchanged.
                        payload.channels = (std::uint32_t) (midiEffect ? suppliedChannels
                                                                        : processChannels);
                        payload.samples = (std::uint32_t) samples;
                        encodeSandboxMidi (payload, midi, samples);
                        shared.pluginLatencySamples.store (instance->getLatencySamples(),
                                                           std::memory_order_relaxed);
                    }
                    transport.complete (*slot);
                }
            }
            catch (const std::exception& exception)
            {
                fail (shared, 13, "Plugin processing exception: "
                     + juce::String (exception.what()));
            }
            catch (...)
            {
                fail (shared, 14, "Unknown plugin processing exception");
            }
            processingFinished.store (true, std::memory_order_release);
        });

        while (shared.shutdown.load (std::memory_order_acquire) == 0
               && (SandboxWorkerStatus) shared.workerStatus.load (std::memory_order_acquire)
                    != SandboxWorkerStatus::failed
               && ! processingFinished.load (std::memory_order_acquire))
        {
            // Linux: the host's audio threads are realtime (core/LinuxRealtime.h)
            // and every block passes through this process's processing thread,
            // so it asks for the same where the host said it may (the service
            // only serves a few processes per user, and the host needs its own
            // share first). When a desktop scheduler service resets it, it
            // asks again, two seconds later so the host gets there first. A
            // plug-in that runs away with the processor uses up the realtime
            // budget and is put back to ordinary priority for good, which is
            // what isolating it is for.
            if (const int threadId = processingThreadId.load (std::memory_order_acquire);
                mayAskForRealtime && threadId != 0 && ! realtime::budgetWasExceeded()
                && ! realtime::threadIsRealtime (threadId))
            {
                const auto now = juce::Time::getMillisecondCounter();
                if (realtimeWasGranted && ! realtimeLossSeen)
                {
                    realtimeLossSeen = true;
                    realtimeAskNotBefore = now + 2000;
                }
                if (now >= realtimeAskNotBefore)
                {
                    if (realtime::makeThreadRealtime (threadId, 1))
                    {
                        realtimeWasGranted = true;
                        realtimeLossSeen = false;
                    }
                    else
                        realtimeAskNotBefore = now + 5000;
                }
            }
            {
                std::lock_guard<std::mutex> lock (pluginAccessMutex);
                applyStateCommand (shared, *instance, parameterMirror, stateFile);
            }
            editorController.poll();
            if (auto* manager = juce::MessageManager::getInstanceWithoutCreating())
                manager->runDispatchLoopUntil (5);
            else
                juce::Thread::sleep (5);
        }

        shared.shutdown.store (1, std::memory_order_release);
        editorController.closeWindow();
        if (processingThread.joinable()) processingThread.join();

        instance->setPlayHead (nullptr);
        instance->releaseResources();
        if ((SandboxWorkerStatus) shared.workerStatus.load (std::memory_order_acquire)
            == SandboxWorkerStatus::failed)
            return shared.workerErrorCode.load (std::memory_order_relaxed);
        shared.workerStatus.store ((std::uint32_t) SandboxWorkerStatus::stopped,
                                   std::memory_order_release);
        return 0;
    }
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (juce::String::fromUTF8 (argv[i]));

    const bool selfTest = args.contains ("--transport-self-test");
    const juce::File mapFile (valueAfter (args, selfTest ? "--transport-self-test"
                                                        : "--plugin-worker"));
    if (! mapFile.existsAsFile()
        || mapFile.getSize() != (juce::int64) sizeof (dishsoap::dsp::PluginSandboxShared))
        return 2;
    juce::MemoryMappedFile mapping (mapFile, juce::MemoryMappedFile::readWrite);
    if (mapping.getData() == nullptr
        || mapping.getSize() != sizeof (dishsoap::dsp::PluginSandboxShared))
        return 3;
    auto& shared = *static_cast<dishsoap::dsp::PluginSandboxShared*> (mapping.getData());
    if (shared.protocol != dishsoap::dsp::sandboxProtocolVersion
        || shared.bytes != sizeof (dishsoap::dsp::PluginSandboxShared))
        return 4;

    shared.workerStatus.store ((std::uint32_t) dishsoap::dsp::SandboxWorkerStatus::starting,
                               std::memory_order_release);
    if (selfTest)
        return runTransportSelfTest (shared);
    return runPluginWorker (shared, juce::File (valueAfter (args, "--config")),
                            juce::File (valueAfter (args, "--state-exchange")),
                            juce::File (valueAfter (args, "--editor-state-exchange")),
                            args.contains ("--realtime"));
}
