#include "ClapPluginFormat.h"

#include <clap/clap.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/gui.h>
#include <clap/ext/latency.h>
#include <clap/ext/log.h>
#include <clap/ext/note-ports.h>
#include <clap/ext/params.h>
#include <clap/ext/state.h>
#include <clap/ext/tail.h>
#include <clap/ext/thread-check.h>
#include <clap/factory/plugin-factory.h>

#include <juce_gui_extra/juce_gui_extra.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace dishsoap
{
    using namespace juce;

    namespace
    {
        constexpr size_t maxInputEvents = 8192;
        constexpr size_t maxSysexBytes = 64 * 1024;

        String text (const char* value)
        {
            return value != nullptr ? String::fromUTF8 (value) : String();
        }

        bool hasFeature (const clap_plugin_descriptor_t& descriptor, const char* wanted)
        {
            if (descriptor.features == nullptr) return false;
            for (auto feature = descriptor.features; *feature != nullptr; ++feature)
                if (std::strcmp (*feature, wanted) == 0) return true;
            return false;
        }

        String categoryFor (const clap_plugin_descriptor_t& descriptor)
        {
            if (descriptor.features != nullptr)
                for (auto feature = descriptor.features; *feature != nullptr; ++feature)
                    if (std::strcmp (*feature, CLAP_PLUGIN_FEATURE_INSTRUMENT) != 0
                        && std::strcmp (*feature, CLAP_PLUGIN_FEATURE_AUDIO_EFFECT) != 0
                        && std::strcmp (*feature, CLAP_PLUGIN_FEATURE_NOTE_EFFECT) != 0)
                        return text (*feature);
            return hasFeature (descriptor, CLAP_PLUGIN_FEATURE_INSTRUMENT)
                ? String ("Instrument") : String ("Effect");
        }

        File moduleBinary (const File& module)
        {
           #if JUCE_MAC
            if (module.isDirectory())
            {
                Array<File> binaries;
                module.getChildFile ("Contents/MacOS").findChildFiles (
                    binaries, File::findFiles, false);
                if (! binaries.isEmpty()) return binaries.getFirst();
            }
           #endif
            return module;
        }

        struct ClapModule
        {
            struct Registry
            {
                std::mutex mutex;
                std::unordered_map<std::string, std::weak_ptr<ClapModule>> modules;
            };

            static Registry& registry()
            {
                static Registry instance;
                return instance;
            }

            static std::shared_ptr<ClapModule> open (const File& file, String& error)
            {
                const auto binaryPath = moduleBinary (file).getFullPathName();
                const auto key = binaryPath.toStdString();

                auto& reg = registry();
                std::lock_guard<std::mutex> lock (reg.mutex);
                if (const auto it = reg.modules.find (key); it != reg.modules.end())
                    if (auto existing = it->second.lock())
                        return existing;

                auto result = std::shared_ptr<ClapModule> (new ClapModule (file, key));
                if (! result->library.open (binaryPath))
                {
                    error = "Could not open CLAP module";
                    return {};
                }
                result->entry = reinterpret_cast<const clap_plugin_entry_t*> (
                    result->library.getFunction ("clap_entry"));
                if (result->entry == nullptr
                    || ! clap_version_is_compatible (result->entry->clap_version)
                    || result->entry->init == nullptr || result->entry->deinit == nullptr
                    || result->entry->get_factory == nullptr)
                {
                    error = "Module does not expose a compatible CLAP entry";
                    return {};
                }
                const auto utf8 = file.getFullPathName().toUTF8();
                if (! result->entry->init (utf8.getAddress()))
                {
                    error = "CLAP module initialization failed";
                    return {};
                }
                result->initialised = true;
                result->factory = static_cast<const clap_plugin_factory_t*> (
                    result->entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
                if (result->factory == nullptr)
                {
                    error = "CLAP module has no plugin factory";
                    return {};
                }
                result->registered = true;
                reg.modules[key] = result;
                return result;
            }

            ~ClapModule()
            {
                if (registered)
                {
                    auto& reg = registry();
                    std::lock_guard<std::mutex> lock (reg.mutex);
                    if (initialised && entry != nullptr)
                    {
                        entry->deinit();
                        initialised = false;
                    }
                    library.close();
                    if (const auto it = reg.modules.find (registryKey);
                        it != reg.modules.end() && it->second.expired())
                        reg.modules.erase (it);
                }
                else
                {
                    if (initialised && entry != nullptr) entry->deinit();
                }
            }

            File file;
            std::string registryKey;
            DynamicLibrary library;
            const clap_plugin_entry_t* entry = nullptr;
            const clap_plugin_factory_t* factory = nullptr;
            bool initialised = false;
            bool registered = false;

        private:
            ClapModule (File f, std::string key)
                : file (std::move (f)), registryKey (std::move (key)) {}
        };

        struct Port
        {
            String name;
            int channels = 0;
        };

        struct PluginLayout
        {
            std::vector<Port> inputs, outputs;
            bool noteInput = false, noteOutput = false;
            bool inputUsesClapNotes = false;
            bool inputUsesMidi2 = false;
        };

        bool layoutsMatch (const PluginLayout& a, const PluginLayout& b)
        {
            auto portsMatch = [] (const auto& left, const auto& right)
            {
                if (left.size() != right.size()) return false;
                for (size_t i = 0; i < left.size(); ++i)
                    if (left[i].channels != right[i].channels || left[i].name != right[i].name)
                        return false;
                return true;
            };
            return portsMatch (a.inputs, b.inputs) && portsMatch (a.outputs, b.outputs)
                && a.noteInput == b.noteInput && a.noteOutput == b.noteOutput
                && a.inputUsesClapNotes == b.inputUsesClapNotes
                && a.inputUsesMidi2 == b.inputUsesMidi2;
        }

        PluginLayout queryLayout (const clap_plugin_t* plugin);

        class ClapPluginInstance;

        struct HostContext
        {
            HostContext();
            std::atomic<ClapPluginInstance*> owner { nullptr };
            clap_host_t host {};
        };

        class ClapParameter final : public HostedAudioProcessorParameter
        {
        public:
            ClapParameter (ClapPluginInstance&, clap_param_info_t, double initial);

            float getValue() const override                         { return value.load(); }
            void setValue (float) override;
            float getDefaultValue() const override;
            String getName (int maximumLength) const override;
            String getLabel() const override                        { return {}; }
            String getText (float, int maximumLength) const override;
            float getValueForText (const String&) const override;
            int getNumSteps() const override;
            bool isDiscrete() const override;
            bool isBoolean() const override                         { return getNumSteps() == 2; }
            bool isAutomatable() const override;
            String getParameterID() const override                  { return String ((uint32) info.id); }

            bool takePending (clap_event_param_value_t&);
            void updateFromPlugin (double plain, bool notify);
            void updateInfo (clap_param_info_t updated)             { info = updated; }
            clap_id id() const noexcept                             { return info.id; }
            const clap_param_info_t& details() const noexcept       { return info; }

        private:
            float normalise (double) const;
            double denormalise (float) const;

            ClapPluginInstance& owner;
            clap_param_info_t info {};
            std::atomic<float> value { 0.0f };
            std::atomic<double> pendingPlain { 0.0 };
            std::atomic<bool> pending { false };
        };

        class ClapPluginInstance final : public AudioPluginInstance,
                                         public ClapHostChangeSource,
                                         private AsyncUpdater
        {
            static BusesProperties busesFor (const PluginLayout& layout)
            {
                BusesProperties buses;
                auto channelSet = [] (int channels)
                {
                    if (channels == 1) return AudioChannelSet::mono();
                    if (channels == 2) return AudioChannelSet::stereo();
                    return AudioChannelSet::discreteChannels (channels);
                };
                for (const auto& port : layout.inputs)
                    buses = buses.withInput (port.name, channelSet (port.channels), true);
                for (const auto& port : layout.outputs)
                    buses = buses.withOutput (port.name, channelSet (port.channels), true);
                return buses;
            }

        public:
            ClapPluginInstance (PluginDescription d, std::shared_ptr<ClapModule> m,
                                std::shared_ptr<HostContext> h, const clap_plugin_t* p,
                                PluginLayout l)
                : AudioPluginInstance (busesFor (l)), description (std::move (d)),
                  module (std::move (m)), host (std::move (h)), plugin (p),
                  layout (std::move (l))
            {
                host->owner.store (this, std::memory_order_release);
                audioPorts = extension<clap_plugin_audio_ports_t> (CLAP_EXT_AUDIO_PORTS);
                notePorts = extension<clap_plugin_note_ports_t> (CLAP_EXT_NOTE_PORTS);
                pluginParams = extension<clap_plugin_params_t> (CLAP_EXT_PARAMS);
                pluginState = extension<clap_plugin_state_t> (CLAP_EXT_STATE);
                pluginLatency = extension<clap_plugin_latency_t> (CLAP_EXT_LATENCY);
                pluginTail = extension<clap_plugin_tail_t> (CLAP_EXT_TAIL);
                pluginGui = extension<clap_plugin_gui_t> (CLAP_EXT_GUI);
                configureGuiSupport();

                rebuildParameterTree();

                inputEvents.reserve (maxInputEvents);
                midiEvents.reserve (maxInputEvents);
                midi2Events.reserve (maxInputEvents);
                noteEvents.reserve (maxInputEvents);
                noteExpressionEvents.reserve (maxInputEvents);
                sysexEvents.reserve (maxInputEvents);
                sysexData.reserve (maxSysexBytes);
                parameterEvents.resize ((size_t) getParameters().size());
                outputEvents.ctx = this;
                outputEvents.try_push = outputTryPush;
                inputEventList.ctx = this;
                inputEventList.size = inputSize;
                inputEventList.get = inputGet;
                emptyInputEventList.ctx = this;
                emptyInputEventList.size = emptyInputSize;
                emptyInputEventList.get = emptyInputGet;

                configureAudioPorts();
            }

            ~ClapPluginInstance() override
            {
                cancelPendingUpdate();
                closeGui (nullptr);
                releaseResources();
                host->owner.store (nullptr, std::memory_order_release);
                if (plugin != nullptr) plugin->destroy (plugin);
            }

            const String getName() const override                    { return description.name; }
            void fillInPluginDescription (PluginDescription& d) const override { d = description; }

            void prepareToPlay (double sampleRate, int maximumBlockSize) override
            {
                releaseResources();
                midi2InputConverter.reset();
                midi2OutputConverter.reset();
                currentSampleRate = sampleRate;
                currentMaximumBlockSize = jmax (1, maximumBlockSize);
                const int scratchSamples = jmax (4096, currentMaximumBlockSize);
                silentInputScratch.setSize (1, scratchSamples, false, true, true);
                silentInputScratch.clear();
                discardOutputScratch.setSize (1, scratchSamples, false, true, true);
                if (plugin->activate (plugin, sampleRate, 1u,
                                      (uint32_t) currentMaximumBlockSize))
                {
                    active = true;
                    if (pluginLatency != nullptr)
                        setLatencySamples ((int) pluginLatency->get (plugin));
                }
            }

            void releaseResources() override
            {
                if (processing)
                {
                    const auto prevThread = audioThread.exchange (
                        Thread::getCurrentThreadId(), std::memory_order_release);
                    plugin->stop_processing (plugin);
                    audioThread.store (prevThread, std::memory_order_release);
                    processing = false;
                }
                if (active)
                {
                    plugin->deactivate (plugin);
                    active = false;
                }
            }

            void reset() override
            {
                midi2InputConverter.reset();
                midi2OutputConverter.reset();
                if (active)
                {
                    const auto prevThread = audioThread.exchange (
                        Thread::getCurrentThreadId(), std::memory_order_release);
                    plugin->reset (plugin);
                    audioThread.store (prevThread, std::memory_order_release);
                }
            }

            void processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi) override
            {
                ScopedNoDenormals noDenormals;
                if (lifecycleSuspended.load (std::memory_order_seq_cst))
                {
                    buffer.clear();
                    return;
                }
                inProcess.store (true, std::memory_order_seq_cst);
                if (lifecycleSuspended.load (std::memory_order_seq_cst))
                {
                    inProcess.store (false, std::memory_order_seq_cst);
                    buffer.clear();
                    return;
                }
                if (! active)
                {
                    inProcess.store (false, std::memory_order_seq_cst);
                    buffer.clear();
                    return;
                }

                audioThread.store (Thread::getCurrentThreadId(), std::memory_order_release);
                if (! processing && ! (processing = plugin->start_processing (plugin)))
                {
                    audioThread.store ({}, std::memory_order_release);
                    inProcess.store (false, std::memory_order_seq_cst);
                    buffer.clear();
                    return;
                }

                prepareInputEvents (midi, buffer.getNumSamples());
                midi.clear();
                outputMidi = &midi;
                if (flushRequested.exchange (false, std::memory_order_acq_rel)
                    && pluginParams != nullptr)
                    pluginParams->flush (plugin, &emptyInputEventList, &outputEvents);
                configureAudioPointers (buffer);

                clap_process_t process {};
                process.steady_time = steadyTime;
                process.frames_count = (uint32_t) buffer.getNumSamples();
                process.audio_inputs = inputBuffers.data();
                process.audio_outputs = outputBuffers.data();
                process.audio_inputs_count = (uint32_t) inputBuffers.size();
                process.audio_outputs_count = (uint32_t) outputBuffers.size();
                process.in_events = &inputEventList;
                process.out_events = &outputEvents;
                process.transport = prepareTransport() ? &transportEvent : nullptr;

                const auto status = plugin->process (plugin, &process);
                if (status == CLAP_PROCESS_ERROR) buffer.clear();
                steadyTime += buffer.getNumSamples();
                outputMidi = nullptr;
                audioThread.store ({}, std::memory_order_release);
                inProcess.store (false, std::memory_order_seq_cst);
            }

            double getTailLengthSeconds() const override
            {
                if (pluginTail == nullptr || currentSampleRate <= 0.0) return 0.0;
                const auto samples = pluginTail->get (plugin);
                return samples >= (uint32_t) INT32_MAX
                    ? std::numeric_limits<double>::infinity()
                    : (double) samples / currentSampleRate;
            }

            bool acceptsMidi() const override                       { return layout.noteInput; }
            bool producesMidi() const override                      { return layout.noteOutput; }
            bool isMidiEffect() const override
            {
                return layout.noteInput && layout.noteOutput && layout.outputs.empty();
            }
            bool hasEditor() const override
            {
                return nativeEmbeddedGuiAvailable || nativeFloatingGuiAvailable;
            }
            AudioProcessorEditor* createEditor() override;
            std::uint32_t consumeClapHostChanges() noexcept override
            {
                return pendingHostChanges.exchange (0, std::memory_order_acq_rel);
            }
            void resumeAfterClapHostChanges() noexcept override
            {
                topologyAwaitingHost.store (false, std::memory_order_release);
                if (topologyCanResume.load (std::memory_order_acquire))
                    lifecycleSuspended.store (false, std::memory_order_seq_cst);
            }
            void freezeClapParameterTopology() noexcept override
            {
                parameterTopologyFrozen.store (true, std::memory_order_release);
            }
            bool isClapParameterTopologyChanging() const noexcept override
            {
                return parameterTopologyChanging.load (std::memory_order_acquire);
            }
            int getNumPrograms() override                           { return 1; }
            int getCurrentProgram() override                        { return 0; }
            void setCurrentProgram (int) override                   {}
            const String getProgramName (int) override              { return {}; }
            void changeProgramName (int, const String&) override    {}

            void getStateInformation (MemoryBlock& destination) override
            {
                destination.reset();
                if (pluginState == nullptr) return;
                if (auto* messages = MessageManager::getInstanceWithoutCreating();
                    messages != nullptr && ! messages->isThisTheMessageThread())
                {
                    StateSaveRequest request { this, &destination };
                    messages->callFunctionOnMessageThread (saveStateCallback, &request);
                    return;
                }
                saveStateOnMainThread (destination);
            }

            void setStateInformation (const void* data, int bytes) override
            {
                if (pluginState == nullptr || data == nullptr || bytes < 0) return;
                if (auto* messages = MessageManager::getInstanceWithoutCreating();
                    messages != nullptr && ! messages->isThisTheMessageThread())
                {
                    StateLoadRequest request { this, data, bytes };
                    messages->callFunctionOnMessageThread (loadStateCallback, &request);
                    return;
                }
                loadStateOnMainThread (data, bytes);
            }

            const clap_plugin_params_t* params() const noexcept     { return pluginParams; }
            const clap_plugin_t* clapPlugin() const noexcept        { return plugin; }

            void parameterWasSet() noexcept
            {
                // Dish Soap already visits active inserts every audio callback, so a
                // CLAP process request does not need a separate wake-up mechanism.
            }

            void requestMainThreadCallback() noexcept               { triggerAsyncUpdate(); }
            void requestRestart() noexcept
            {
                restartRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }
            void requestParamFlush() noexcept
            {
                flushRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }
            void requestParameterRescan (uint32_t flags) noexcept
            {
                parameterRescanFlags.fetch_or (flags, std::memory_order_acq_rel);
                if ((flags & (CLAP_PARAM_RESCAN_INFO | CLAP_PARAM_RESCAN_ALL)) != 0
                    && ! restartInProgress.load (std::memory_order_acquire))
                    restartRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }
            void requestLatencyUpdate() noexcept
            {
                latencyUpdateRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }
            void requestTailUpdate() noexcept
            {
                tailUpdateRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }
            void requestAudioPortRescan (uint32_t flags) noexcept
            {
                audioPortRescanFlags.fetch_or (flags, std::memory_order_acq_rel);
                constexpr auto namesOnly = (uint32_t) CLAP_AUDIO_PORTS_RESCAN_NAMES;
                if ((flags & ~namesOnly) != 0)
                    restartRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }
            void requestNotePortRescan (uint32_t flags) noexcept
            {
                notePortRescanFlags.fetch_or (flags, std::memory_order_acq_rel);
                if ((flags & CLAP_NOTE_PORTS_RESCAN_ALL) != 0)
                    restartRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }
            bool isAudioThread() const noexcept
            {
                return audioThread.load (std::memory_order_acquire) == Thread::getCurrentThreadId();
            }
            bool openFloatingGui (Component* editor)
            {
                if (! nativeFloatingGuiAvailable || pluginGui == nullptr || guiCreated) return false;
                const auto api = floatingGuiApi.toUTF8();
                if (! pluginGui->create (plugin, api.getAddress(), true)) return false;
                guiCreated = true;
                embeddedGuiActive.store (false, std::memory_order_release);
                activeGuiEditor.store (editor, std::memory_order_release);
                updateFloatingGuiTransient (editor);
                const auto title = (description.name + juce::String::fromUTF8 (" — Dish Soap")).toUTF8();
                pluginGui->suggest_title (plugin, title.getAddress());
                guiVisible = pluginGui->show (plugin);
                return guiVisible;
            }
            bool openEmbeddedGui (Component* editor, void* nativeParent,
                                  double scale, int& width, int& height)
            {
                if (! nativeEmbeddedGuiAvailable || pluginGui == nullptr
                    || guiCreated || nativeParent == nullptr)
                    return false;

                const auto api = embeddedGuiApi.toUTF8();
                if (! pluginGui->create (plugin, api.getAddress(), false)) return false;
                guiCreated = true;
                embeddedGuiActive.store (true, std::memory_order_release);
                activeGuiEditor.store (editor, std::memory_order_release);

               #if ! JUCE_MAC
                guiScale.store (jmax (0.25, scale), std::memory_order_release);
                pluginGui->set_scale (plugin, guiScale.load (std::memory_order_acquire));
               #else
                ignoreUnused (scale);
                guiScale.store (1.0, std::memory_order_release);
               #endif

                uint32_t nativeWidth = 480, nativeHeight = 240;
                pluginGui->get_size (plugin, &nativeWidth, &nativeHeight);

                clap_window_t window {};
                window.api = embeddedGuiApi.toRawUTF8();
               #if JUCE_MAC
                window.cocoa = nativeParent;
               #elif JUCE_WINDOWS
                window.win32 = nativeParent;
               #elif JUCE_LINUX
                window.x11 = (clap_xwnd) (uintptr_t) nativeParent;
               #else
                window.ptr = nativeParent;
               #endif
                if (! pluginGui->set_parent (plugin, &window))
                {
                    closeGui (editor);
                    return false;
                }

                const auto effectiveScale = guiScale.load (std::memory_order_acquire);
                width = jmax (32, roundToInt ((double) nativeWidth / effectiveScale));
                height = jmax (32, roundToInt ((double) nativeHeight / effectiveScale));
                guiVisible = pluginGui->show (plugin);
                if (! guiVisible)
                {
                    closeGui (editor);
                    return false;
                }
                return true;
            }
            void closeGui (Component* editor)
            {
                if (editor != nullptr
                    && activeGuiEditor.load (std::memory_order_acquire) != editor)
                    return;
                if (guiCreated && pluginGui != nullptr)
                {
                    if (guiVisible) pluginGui->hide (plugin);
                    pluginGui->destroy (plugin);
                }
                guiCreated = guiVisible = false;
                embeddedGuiActive.store (false, std::memory_order_release);
                activeGuiEditor.store (nullptr, std::memory_order_release);
            }
            void updateFloatingGuiTransient (Component* editor)
            {
                if (! guiCreated || pluginGui == nullptr || editor == nullptr) return;
                auto* top = editor->getTopLevelComponent();
                auto* handle = top != nullptr ? top->getWindowHandle() : nullptr;
                if (handle == nullptr) return;
                clap_window_t window {};
                window.api = floatingGuiApi.toRawUTF8();
               #if JUCE_MAC
                window.cocoa = handle;
               #elif JUCE_WINDOWS
                window.win32 = handle;
               #elif JUCE_LINUX
                window.x11 = (clap_xwnd) (uintptr_t) handle;
               #else
                window.ptr = handle;
               #endif
                pluginGui->set_transient (plugin, &window);
            }
            bool isFloatingGuiVisible() const noexcept              { return guiVisible; }
            bool resizeEmbeddedGui (int logicalWidth, int logicalHeight, double scale)
            {
                if (! embeddedGuiActive.load (std::memory_order_acquire)
                    || pluginGui == nullptr || logicalWidth < 1 || logicalHeight < 1)
                    return false;

               #if ! JUCE_MAC
                const auto wantedScale = jmax (0.25, scale);
                const auto previousScale = guiScale.exchange (wantedScale,
                                                               std::memory_order_acq_rel);
                if (std::abs (previousScale - wantedScale) > 0.001)
                    pluginGui->set_scale (plugin, wantedScale);
               #else
                ignoreUnused (scale);
               #endif

                if (! pluginGui->can_resize (plugin)) return true;
                auto nativeWidth = (uint32_t) jmax (1, roundToInt (
                    logicalWidth * guiScale.load (std::memory_order_acquire)));
                auto nativeHeight = (uint32_t) jmax (1, roundToInt (
                    logicalHeight * guiScale.load (std::memory_order_acquire)));
                pluginGui->adjust_size (plugin, &nativeWidth, &nativeHeight);
                return pluginGui->set_size (plugin, nativeWidth, nativeHeight);
            }
            void applyEmbeddedResizePolicy (AudioProcessorEditor& editor)
            {
                if (! embeddedGuiActive.load (std::memory_order_acquire)
                    || pluginGui == nullptr)
                    return;
                const auto canResize = pluginGui->can_resize (plugin);
                editor.setResizable (canResize, false);
                if (! canResize) return;
                if (auto* constrainer = editor.getConstrainer())
                {
                    constexpr int maximumEditorDimension = 16384;
                    int minimumWidth = 32, maximumWidth = maximumEditorDimension;
                    int minimumHeight = 32, maximumHeight = maximumEditorDimension;
                    constrainer->setFixedAspectRatio (0.0);
                    clap_gui_resize_hints_t hints {};
                    if (pluginGui->get_resize_hints (plugin, &hints))
                    {
                        if (! hints.can_resize_horizontally)
                            minimumWidth = maximumWidth = editor.getWidth();
                        if (! hints.can_resize_vertically)
                            minimumHeight = maximumHeight = editor.getHeight();
                        constrainer->setFixedAspectRatio (hints.preserve_aspect_ratio
                            && hints.aspect_ratio_width > 0 && hints.aspect_ratio_height > 0
                                ? (double) hints.aspect_ratio_width / hints.aspect_ratio_height
                                : 0.0);
                    }
                    constrainer->setSizeLimits (minimumWidth, minimumHeight,
                                                maximumWidth, maximumHeight);
                }
            }
            bool requestGuiResize (uint32_t width, uint32_t height) noexcept
            {
                if (! embeddedGuiActive.load (std::memory_order_acquire)
                    || width == 0 || height == 0)
                    return false;
                requestedGuiWidth.store (width, std::memory_order_release);
                requestedGuiHeight.store (height, std::memory_order_release);
                guiResizeRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
                return true;
            }
            void requestGuiResizeHintsChanged() noexcept
            {
                if (! embeddedGuiActive.load (std::memory_order_acquire)) return;
                guiResizeHintsChanged.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }
            bool requestGuiShow() noexcept
            {
                if (activeGuiEditor.load (std::memory_order_acquire) == nullptr) return false;
                guiShowRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
                return true;
            }
            bool requestGuiHide() noexcept
            {
                if (activeGuiEditor.load (std::memory_order_acquire) == nullptr) return false;
                guiHideRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
                return true;
            }
            void notifyGuiClosed (bool wasDestroyed) noexcept
            {
                (void) wasDestroyed;
                guiClosedRequested.store (true, std::memory_order_release);
                triggerAsyncUpdate();
            }

        private:
            bool canAddBus (bool isInput) const override
            {
                const auto& ports = isInput ? pendingLayout.inputs : pendingLayout.outputs;
                return pendingLayoutValid && getBusCount (isInput) < (int) ports.size();
            }

            bool canRemoveBus (bool isInput) const override
            {
                const auto& ports = isInput ? pendingLayout.inputs : pendingLayout.outputs;
                return pendingLayoutValid && getBusCount (isInput) > (int) ports.size();
            }

            bool canApplyBusCountChange (bool isInput, bool adding,
                                         BusProperties& properties) override
            {
                const auto& ports = isInput ? pendingLayout.inputs : pendingLayout.outputs;
                if (! pendingLayoutValid) return false;
                if (! adding) return getBusCount (isInput) > (int) ports.size();
                const auto index = getBusCount (isInput);
                if (index < 0 || index >= (int) ports.size()) return false;
                properties.busName = ports[(size_t) index].name;
                properties.defaultLayout = channelSetFor (ports[(size_t) index].channels);
                properties.isActivatedByDefault = true;
                return true;
            }

            bool isBusesLayoutSupported (const BusesLayout& buses) const override
            {
                const auto& target = pendingLayoutValid ? pendingLayout : layout;
                if (buses.inputBuses.size() != (int) target.inputs.size()
                    || buses.outputBuses.size() != (int) target.outputs.size())
                    return false;
                for (int i = 0; i < buses.inputBuses.size(); ++i)
                    if (buses.inputBuses[i].size() != target.inputs[(size_t) i].channels)
                        return false;
                for (int i = 0; i < buses.outputBuses.size(); ++i)
                    if (buses.outputBuses[i].size() != target.outputs[(size_t) i].channels)
                        return false;
                return true;
            }

            static AudioChannelSet channelSetFor (int channels)
            {
                if (channels == 1) return AudioChannelSet::mono();
                if (channels == 2) return AudioChannelSet::stereo();
                return AudioChannelSet::discreteChannels (channels);
            }

            bool applyDynamicLayout (PluginLayout updated)
            {
                pendingLayout = updated;
                pendingLayoutValid = true;
                struct PendingGuard { bool& valid; ~PendingGuard() { valid = false; } } guard { pendingLayoutValid };
                for (const bool input : { true, false })
                {
                    const auto wanted = (int) (input ? updated.inputs.size()
                                                      : updated.outputs.size());
                    while (getBusCount (input) < wanted)
                        if (! addBus (input)) return false;
                    while (getBusCount (input) > wanted)
                        if (! removeBus (input)) return false;
                }

                BusesLayout buses;
                for (const auto& port : updated.inputs)
                    buses.inputBuses.add (channelSetFor (port.channels));
                for (const auto& port : updated.outputs)
                    buses.outputBuses.add (channelSetFor (port.channels));
                if (! setBusesLayout (buses)) return false;
                layout = std::move (updated);
                configureAudioPorts();
                return true;
            }

            struct StateSaveRequest
            {
                ClapPluginInstance* instance;
                MemoryBlock* destination;
            };
            struct StateLoadRequest
            {
                ClapPluginInstance* instance;
                const void* data;
                int bytes;
            };

            static void* saveStateCallback (void* context)
            {
                auto& request = *static_cast<StateSaveRequest*> (context);
                request.instance->saveStateOnMainThread (*request.destination);
                return nullptr;
            }

            static void* loadStateCallback (void* context)
            {
                const auto& request = *static_cast<StateLoadRequest*> (context);
                request.instance->loadStateOnMainThread (request.data, request.bytes);
                return nullptr;
            }

            template <typename Callback>
            bool withQuiescentProcessing (Callback&& callback)
            {
                const bool wasSuspended = lifecycleSuspended.exchange (
                    true, std::memory_order_seq_cst);
                const auto maximumWaitMs = jlimit (100.0, 2000.0,
                    currentSampleRate > 0.0
                        ? 2000.0 * currentMaximumBlockSize / currentSampleRate : 100.0);
                const auto started = Time::getMillisecondCounterHiRes();
                while (inProcess.load (std::memory_order_seq_cst)
                       && Time::getMillisecondCounterHiRes() - started < maximumWaitMs)
                    Thread::sleep (1);
                if (inProcess.load (std::memory_order_seq_cst))
                {
                    if (! wasSuspended)
                        lifecycleSuspended.store (false, std::memory_order_seq_cst);
                    return false;
                }
                callback();
                if (! wasSuspended)
                    lifecycleSuspended.store (false, std::memory_order_seq_cst);
                return true;
            }

            void saveStateOnMainThread (MemoryBlock& destination)
            {
                destination.reset();
                withQuiescentProcessing ([&]
                {
                clap_ostream_t stream { &destination,
                    [] (const clap_ostream_t* out, const void* data, uint64_t size) -> int64_t
                    {
                        auto& block = *static_cast<MemoryBlock*> (out->ctx);
                        block.append (data, (size_t) size);
                        return (int64_t) size;
                    } };
                if (! pluginState->save (plugin, &stream)) destination.reset();
                });
            }

            void loadStateOnMainThread (const void* data, int bytes)
            {
                withQuiescentProcessing ([&]
                {
                struct Reader { const uint8_t* data; size_t size; size_t offset = 0; } reader {
                    static_cast<const uint8_t*> (data), (size_t) bytes };
                clap_istream_t stream { &reader,
                    [] (const clap_istream_t* in, void* output, uint64_t requested) -> int64_t
                    {
                        auto& r = *static_cast<Reader*> (in->ctx);
                        const auto amount = jmin ((size_t) requested, r.size - r.offset);
                        std::memcpy (output, r.data + r.offset, amount);
                        r.offset += amount;
                        return (int64_t) amount;
                    } };
                if (pluginState->load (plugin, &stream)) refreshParameterValues (true);
                });
            }

            template <typename Type>
            const Type* extension (const char* id) const
            {
                return static_cast<const Type*> (plugin->get_extension (plugin, id));
            }

            void handleAsyncUpdate() override
            {
                auto rescanFlags = parameterRescanFlags.load (std::memory_order_acquire);
                const bool needsRestart = restartRequested.exchange (false,
                                                                      std::memory_order_acq_rel);
                if (needsRestart)
                {
                    lifecycleSuspended.store (true, std::memory_order_seq_cst);
                    if (inProcess.load (std::memory_order_seq_cst))
                    {
                        restartRequested.store (true, std::memory_order_release);
                        triggerAsyncUpdate();
                        return;
                    }

                    restartInProgress.store (true, std::memory_order_release);
                    const bool wasActive = active;
                    releaseResources();
                    const auto audioRescan = audioPortRescanFlags.exchange (
                        0, std::memory_order_acq_rel);
                    const auto noteRescan = notePortRescanFlags.exchange (
                        0, std::memory_order_acq_rel);
                    rescanFlags = parameterRescanFlags.exchange (0,
                                                                  std::memory_order_acq_rel);
                    const bool parameterTopologyChanged =
                        (rescanFlags & CLAP_PARAM_RESCAN_ALL) != 0;
                    if (parameterTopologyChanged)
                    {
                        if (parameterTopologyFrozen.load (std::memory_order_acquire))
                        {
                            refreshParameterValues (true);
                        }
                        else
                        {
                            // Dish Soap detaches parameter listeners synchronously
                            // from this pre-change notification. A second notification
                            // below refreshes controls after the new tree exists.
                            parameterTopologyChanging.store (true,
                                                             std::memory_order_release);
                            updateHostDisplay (AudioProcessor::ChangeDetails{}
                                .withParameterInfoChanged (true));
                            rebuildParameterTree();
                            parameterTopologyChanging.store (false,
                                                             std::memory_order_release);
                        }
                        pendingHostChanges.fetch_or (
                            ClapHostChangeSource::parameterTopology,
                            std::memory_order_acq_rel);
                        topologyAwaitingHost.store (true, std::memory_order_release);
                        topologyCanResume.store (true, std::memory_order_release);
                    }
                    else if ((rescanFlags & CLAP_PARAM_RESCAN_INFO) != 0)
                        refreshParameterInfo();
                    if ((rescanFlags & CLAP_PARAM_RESCAN_VALUES) != 0)
                        refreshParameterValues (true);

                    constexpr auto namesOnly = (uint32_t) CLAP_AUDIO_PORTS_RESCAN_NAMES;
                    const bool audioTopologyMayHaveChanged =
                        (audioRescan & ~namesOnly) != 0;
                    const bool noteTopologyMayHaveChanged =
                        (noteRescan & CLAP_NOTE_PORTS_RESCAN_ALL) != 0;
                    bool topologyChanged = false;
                    if (audioTopologyMayHaveChanged || noteTopologyMayHaveChanged)
                    {
                        auto updated = queryLayout (plugin);
                        topologyChanged = ! layoutsMatch (layout, updated);
                        if (topologyChanged && applyDynamicLayout (std::move (updated)))
                        {
                            topologyCanResume.store (true, std::memory_order_release);
                            std::uint32_t changes = 0;
                            if (audioTopologyMayHaveChanged)
                                changes |= ClapHostChangeSource::audioPorts;
                            if (noteTopologyMayHaveChanged)
                                changes |= ClapHostChangeSource::notePorts;
                            pendingHostChanges.fetch_or (changes, std::memory_order_acq_rel);
                            topologyAwaitingHost.store (true, std::memory_order_release);
                            updateHostDisplay (AudioProcessor::ChangeDetails{}
                                .withNonParameterStateChanged (true));
                        }
                        else if (topologyChanged)
                        {
                            topologyCanResume.store (false, std::memory_order_release);
                            Logger::writeToLog (
                                "CLAP topology change could not be represented safely");
                            pendingHostChanges.fetch_or (
                                ClapHostChangeSource::audioPorts
                                    | ClapHostChangeSource::notePorts,
                                std::memory_order_acq_rel);
                            topologyAwaitingHost.store (true, std::memory_order_release);
                        }
                    }

                    const bool hostRebuildRequired = topologyChanged
                        || parameterTopologyChanged;
                    if (! hostRebuildRequired && wasActive && currentSampleRate > 0.0)
                        prepareToPlay (currentSampleRate, currentMaximumBlockSize);
                    restartInProgress.store (false, std::memory_order_release);
                    if (! hostRebuildRequired)
                        lifecycleSuspended.store (false, std::memory_order_seq_cst);
                    updateHostDisplay (AudioProcessor::ChangeDetails{}
                        .withParameterInfoChanged (
                            (rescanFlags & (CLAP_PARAM_RESCAN_INFO
                                            | CLAP_PARAM_RESCAN_ALL
                                            | CLAP_PARAM_RESCAN_TEXT)) != 0));
                }
                else
                {
                    rescanFlags = parameterRescanFlags.exchange (0,
                                                                  std::memory_order_acq_rel);
                    if ((rescanFlags & CLAP_PARAM_RESCAN_VALUES) != 0)
                        refreshParameterValues (true);
                    if ((rescanFlags & CLAP_PARAM_RESCAN_TEXT) != 0)
                        updateHostDisplay (AudioProcessor::ChangeDetails{}
                            .withParameterInfoChanged (true));
                }

                if (latencyUpdateRequested.exchange (false, std::memory_order_acq_rel)
                    && pluginLatency != nullptr)
                    setLatencySamples ((int) pluginLatency->get (plugin));
                if (tailUpdateRequested.exchange (false, std::memory_order_acq_rel))
                    updateHostDisplay();

                if (guiResizeRequested.exchange (false, std::memory_order_acq_rel)
                    && embeddedGuiActive.load (std::memory_order_acquire))
                {
                    if (auto* editor = activeGuiEditor.load (std::memory_order_acquire))
                    {
                        const auto scale = guiScale.load (std::memory_order_acquire);
                        const auto width = jmax (32, roundToInt (
                            requestedGuiWidth.load (std::memory_order_acquire) / scale));
                        const auto height = jmax (32, roundToInt (
                            requestedGuiHeight.load (std::memory_order_acquire) / scale));
                        editor->setSize (width, height);
                    }
                }
                if (guiResizeHintsChanged.exchange (false, std::memory_order_acq_rel)
                    && embeddedGuiActive.load (std::memory_order_acquire))
                    if (auto* editor = dynamic_cast<AudioProcessorEditor*> (
                            activeGuiEditor.load (std::memory_order_acquire)))
                        applyEmbeddedResizePolicy (*editor);

                if (flushRequested.load (std::memory_order_acquire)
                    && pluginParams != nullptr)
                {
                    withQuiescentProcessing ([&]
                    {
                        if (! flushRequested.exchange (false, std::memory_order_acq_rel))
                            return;
                        prepareParameterEvents();
                        if (active)
                        {
                            const auto prevThread = audioThread.exchange (
                                Thread::getCurrentThreadId(), std::memory_order_release);
                            pluginParams->flush (plugin, &inputEventList, &outputEvents);
                            audioThread.store (prevThread, std::memory_order_release);
                        }
                        else
                        {
                            pluginParams->flush (plugin, &inputEventList, &outputEvents);
                        }
                    });
                }
                if (guiShowRequested.exchange (false, std::memory_order_acq_rel)
                    && guiCreated && pluginGui != nullptr)
                    guiVisible = pluginGui->show (plugin);
                if (guiHideRequested.exchange (false, std::memory_order_acq_rel)
                    && guiCreated && pluginGui != nullptr)
                {
                    pluginGui->hide (plugin);
                    guiVisible = false;
                }
                if (guiClosedRequested.exchange (false, std::memory_order_acq_rel))
                {
                    if (guiCreated && pluginGui != nullptr)
                        pluginGui->destroy (plugin);
                    guiCreated = guiVisible = false;
                    embeddedGuiActive.store (false, std::memory_order_release);
                    if (auto* editor = activeGuiEditor.load (std::memory_order_acquire))
                        editor->repaint();
                }
                plugin->on_main_thread (plugin);
            }

            void configureGuiSupport()
            {
                if (pluginGui == nullptr) return;
               #if JUCE_MAC
                constexpr auto platformApi = CLAP_WINDOW_API_COCOA;
               #elif JUCE_WINDOWS
                constexpr auto platformApi = CLAP_WINDOW_API_WIN32;
               #elif JUCE_LINUX
                constexpr auto platformApi = CLAP_WINDOW_API_X11;
               #else
                constexpr const char* platformApi = nullptr;
               #endif
                if (platformApi == nullptr) return;

                if (pluginGui->is_api_supported (plugin, platformApi, false))
                    embeddedGuiApi = platformApi;
                if (pluginGui->is_api_supported (plugin, platformApi, true))
                    floatingGuiApi = platformApi;

                const char* preferred = nullptr;
                bool preferredFloating = false;
                if (pluginGui->get_preferred_api != nullptr
                    && pluginGui->get_preferred_api (plugin, &preferred, &preferredFloating)
                    && preferred != nullptr
                    && std::strcmp (preferred, platformApi) == 0
                    && pluginGui->is_api_supported (plugin, preferred, preferredFloating))
                {
                    if (preferredFloating) floatingGuiApi = text (preferred);
                    else embeddedGuiApi = text (preferred);
                }

                nativeEmbeddedGuiAvailable = embeddedGuiApi.isNotEmpty();
                nativeFloatingGuiAvailable = floatingGuiApi.isNotEmpty();
            }

            void rebuildParameterTree()
            {
                AudioProcessorParameterGroup tree;
                parametersById.clear();
                if (pluginParams != nullptr)
                {
                    const auto count = jmin ((uint32_t) 16384,
                                             pluginParams->count (plugin));
                    parametersById.reserve (count);
                    for (uint32_t i = 0; i < count; ++i)
                    {
                        clap_param_info_t info {};
                        if (! pluginParams->get_info (plugin, i, &info)) continue;
                        double initial = info.default_value;
                        pluginParams->get_value (plugin, info.id, &initial);
                        auto parameter = std::make_unique<ClapParameter> (*this, info, initial);
                        parametersById.emplace (info.id, parameter.get());
                        tree.addChild (std::move (parameter));
                    }
                }
                setHostedParameterTree (std::move (tree));
                parameterEvents.clear();
                parameterEvents.resize ((size_t) getParameters().size());
            }

            void refreshParameterInfo()
            {
                if (pluginParams == nullptr) return;
                const auto count = jmin ((uint32_t) getParameters().size(),
                                         pluginParams->count (plugin));
                for (uint32_t i = 0; i < count; ++i)
                {
                    clap_param_info_t info {};
                    if (! pluginParams->get_info (plugin, i, &info)) continue;
                    if (const auto found = parametersById.find (info.id);
                        found != parametersById.end())
                        found->second->updateInfo (info);
                }
            }

            void refreshParameterValues (bool notify)
            {
                if (pluginParams == nullptr) return;
                for (auto& [id, parameter] : parametersById)
                {
                    double plain = 0.0;
                    if (pluginParams->get_value (plugin, id, &plain))
                        parameter->updateFromPlugin (plain, notify);
                }
            }

            void configureAudioPorts()
            {
                inputChannelPointers.resize (layout.inputs.size());
                outputChannelPointers.resize (layout.outputs.size());
                inputBuffers.resize (layout.inputs.size());
                outputBuffers.resize (layout.outputs.size());
                for (size_t i = 0; i < layout.inputs.size(); ++i)
                    inputChannelPointers[i].resize ((size_t) layout.inputs[i].channels);
                for (size_t i = 0; i < layout.outputs.size(); ++i)
                    outputChannelPointers[i].resize ((size_t) layout.outputs[i].channels);
            }

            void configureAudioPointers (AudioBuffer<float>& buffer)
            {
                const int neededSamples = jmax (1, buffer.getNumSamples());
                if (silentInputScratch.getNumSamples() < neededSamples)
                {
                    silentInputScratch.setSize (1, neededSamples, false, true, true);
                    silentInputScratch.clear();
                }
                if (discardOutputScratch.getNumSamples() < neededSamples)
                    discardOutputScratch.setSize (1, neededSamples, false, true, true);

                auto* silentPtr = silentInputScratch.getWritePointer (0);
                auto* discardPtr = discardOutputScratch.getWritePointer (0);
                const int bufferChannels = buffer.getNumChannels();

                const int inputBusCount = getBusCount (true);
                for (size_t i = 0; i < inputBuffers.size(); ++i)
                {
                    for (size_t c = 0; c < inputChannelPointers[i].size(); ++c)
                    {
                        const int idx = (int) i < inputBusCount
                            ? getChannelIndexInProcessBlockBuffer (true, (int) i, (int) c) : -1;
                        inputChannelPointers[i][c] = (idx >= 0 && idx < bufferChannels)
                            ? buffer.getWritePointer (idx) : silentPtr;
                    }
                    inputBuffers[i] = { inputChannelPointers[i].data(), nullptr,
                                        (uint32_t) inputChannelPointers[i].size(), 0, 0 };
                }
                const int outputBusCount = getBusCount (false);
                for (size_t i = 0; i < outputBuffers.size(); ++i)
                {
                    for (size_t c = 0; c < outputChannelPointers[i].size(); ++c)
                    {
                        const int idx = (int) i < outputBusCount
                            ? getChannelIndexInProcessBlockBuffer (false, (int) i, (int) c) : -1;
                        outputChannelPointers[i][c] = (idx >= 0 && idx < bufferChannels)
                            ? buffer.getWritePointer (idx) : discardPtr;
                    }
                    outputBuffers[i] = { outputChannelPointers[i].data(), nullptr,
                                         (uint32_t) outputChannelPointers[i].size(), 0, 0 };
                }
            }

            void prepareParameterEvents()
            {
                inputEvents.clear();
                size_t index = 0;
                for (auto* base : getParameters())
                    if (auto* parameter = dynamic_cast<ClapParameter*> (base))
                        if (index < parameterEvents.size()
                            && parameter->takePending (parameterEvents[index]))
                        {
                            inputEvents.push_back (&parameterEvents[index].header);
                            ++index;
                        }
            }

            void prepareInputEvents (const MidiBuffer& midi, int numSamples)
            {
                prepareParameterEvents();
                midiEvents.clear();
                midi2Events.clear();
                noteEvents.clear();
                noteExpressionEvents.clear();
                sysexEvents.clear();
                sysexData.clear();
                for (const auto metadata : midi)
                {
                    if (inputEvents.size() >= maxInputEvents) break;
                    const auto message = metadata.getMessage();
                    const auto time = (uint32_t) jlimit (0, jmax (0, numSamples - 1),
                                                        metadata.samplePosition);
                    if (layout.inputUsesClapNotes)
                    {
                        const auto channel = jlimit (0, 15, message.getChannel() - 1);
                        auto& channelState = midiExpressionChannels[(size_t) channel];
                        auto addExpression = [&] (clap_note_expression expression,
                                                  int key, double value)
                        {
                            clap_event_note_expression_t event {};
                            event.header = { sizeof (event), time, CLAP_CORE_EVENT_SPACE_ID,
                                             CLAP_EVENT_NOTE_EXPRESSION, 0 };
                            event.expression_id = expression;
                            event.note_id = -1;
                            event.port_index = 0;
                            event.channel = (int16_t) channel;
                            event.key = (int16_t) key;
                            event.value = value;
                            noteExpressionEvents.push_back (event);
                            inputEvents.push_back (&noteExpressionEvents.back().header);
                        };

                        bool convertedExpression = false;
                        if (message.isPitchWheel())
                        {
                            const auto normalised = (message.getPitchWheelValue() - 8192) / 8192.0;
                            addExpression (CLAP_NOTE_EXPRESSION_TUNING, -1,
                                           jlimit (-120.0, 120.0,
                                                   normalised * channelState.bendRange));
                            convertedExpression = true;
                        }
                        else if (message.isChannelPressure())
                        {
                            addExpression (CLAP_NOTE_EXPRESSION_PRESSURE, -1,
                                           message.getChannelPressureValue() / 127.0);
                            convertedExpression = true;
                        }
                        else if (message.isAftertouch())
                        {
                            addExpression (CLAP_NOTE_EXPRESSION_PRESSURE,
                                           message.getNoteNumber(),
                                           message.getAfterTouchValue() / 127.0);
                            convertedExpression = true;
                        }
                        else if (message.isController())
                        {
                            const auto controller = message.getControllerNumber();
                            const auto controllerValue = message.getControllerValue();
                            if (controller == 101)
                            {
                                channelState.rpnMsb = controllerValue;
                                convertedExpression = true;
                            }
                            else if (controller == 100)
                            {
                                channelState.rpnLsb = controllerValue;
                                convertedExpression = true;
                            }
                            else if (controller == 6 && channelState.rpnMsb == 0
                                     && channelState.rpnLsb == 0)
                            {
                                channelState.bendRange = jlimit (1.0, 120.0,
                                                                 (double) controllerValue);
                                convertedExpression = true;
                            }
                            else
                            {
                                clap_note_expression expression = -1;
                                if (controller == 1) expression = CLAP_NOTE_EXPRESSION_VIBRATO;
                                else if (controller == 10) expression = CLAP_NOTE_EXPRESSION_PAN;
                                else if (controller == 11) expression = CLAP_NOTE_EXPRESSION_EXPRESSION;
                                else if (controller == 74) expression = CLAP_NOTE_EXPRESSION_BRIGHTNESS;
                                if (expression >= 0)
                                {
                                    addExpression (expression, -1, controllerValue / 127.0);
                                    convertedExpression = true;
                                }
                            }
                        }
                        if (convertedExpression) continue;
                    }
                    if (layout.inputUsesClapNotes && (message.isNoteOn() || message.isNoteOff()))
                    {
                        clap_event_note_t event {};
                        event.header = { sizeof (event), time, CLAP_CORE_EVENT_SPACE_ID,
                                         (uint16_t) (message.isNoteOn() ? CLAP_EVENT_NOTE_ON
                                                                       : CLAP_EVENT_NOTE_OFF), 0 };
                        event.note_id = -1;
                        event.port_index = 0;
                        event.channel = (int16_t) (message.getChannel() - 1);
                        event.key = (int16_t) message.getNoteNumber();
                        event.velocity = message.getFloatVelocity();
                        noteEvents.push_back (event);
                        inputEvents.push_back (&noteEvents.back().header);
                    }
                    else if (message.isSysEx())
                    {
                        const auto bytes = (size_t) message.getRawDataSize();
                        if (bytes == 0 || bytes > maxSysexBytes - sysexData.size()) continue;
                        const auto offset = sysexData.size();
                        sysexData.resize (offset + bytes);
                        std::memcpy (sysexData.data() + offset, message.getRawData(), bytes);
                        clap_event_midi_sysex_t event {};
                        event.header = { sizeof (event), time, CLAP_CORE_EVENT_SPACE_ID,
                                         CLAP_EVENT_MIDI_SYSEX, 0 };
                        event.port_index = 0;
                        event.buffer = sysexData.data() + offset;
                        event.size = (uint32_t) bytes;
                        sysexEvents.push_back (event);
                        inputEvents.push_back (&sysexEvents.back().header);
                    }
                    else if (layout.inputUsesMidi2 && message.getRawDataSize() <= 3)
                    {
                        const ump::BytesOnGroup bytes { 0, message.asSpan() };
                        midi2InputConverter.convert (bytes, [&] (const ump::View& packet)
                        {
                            if (inputEvents.size() >= maxInputEvents) return;
                            clap_event_midi2_t event {};
                            event.header = { sizeof (event), time, CLAP_CORE_EVENT_SPACE_ID,
                                             CLAP_EVENT_MIDI2, 0 };
                            event.port_index = 0;
                            std::copy (packet.begin(), packet.end(), std::begin (event.data));
                            midi2Events.push_back (event);
                            inputEvents.push_back (&midi2Events.back().header);
                        });
                    }
                    else if (message.getRawDataSize() <= 3)
                    {
                        clap_event_midi_t event {};
                        event.header = { sizeof (event), time, CLAP_CORE_EVENT_SPACE_ID,
                                         CLAP_EVENT_MIDI, 0 };
                        event.port_index = 0;
                        std::memcpy (event.data, message.getRawData(),
                                     (size_t) message.getRawDataSize());
                        midiEvents.push_back (event);
                        inputEvents.push_back (&midiEvents.back().header);
                    }
                }
                std::stable_sort (inputEvents.begin(), inputEvents.end(),
                                  [] (auto* a, auto* b) { return a->time < b->time; });
            }

            bool prepareTransport()
            {
                transportEvent = {};
                transportEvent.header = { sizeof (transportEvent), 0,
                    CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };

                const auto* playHead = getPlayHead();
                if (playHead == nullptr) return false;
                const auto position = playHead->getPosition();
                if (! position.hasValue()) return false;

                const auto fixed = [] (double value, int64_t factor)
                {
                    constexpr auto limit = (double) std::numeric_limits<int64_t>::max();
                    return (int64_t) std::llround (
                        jlimit (-limit, limit, value * (double) factor));
                };
                const auto& p = *position;
                if (const auto bpm = p.getBpm())
                {
                    transportEvent.flags |= CLAP_TRANSPORT_HAS_TEMPO;
                    transportEvent.tempo = *bpm;
                }
                if (const auto ppq = p.getPpqPosition())
                {
                    transportEvent.flags |= CLAP_TRANSPORT_HAS_BEATS_TIMELINE;
                    transportEvent.song_pos_beats = fixed (*ppq, CLAP_BEATTIME_FACTOR);
                }
                if (const auto seconds = p.getTimeInSeconds())
                {
                    transportEvent.flags |= CLAP_TRANSPORT_HAS_SECONDS_TIMELINE;
                    transportEvent.song_pos_seconds = fixed (*seconds, CLAP_SECTIME_FACTOR);
                }
                if (const auto signature = p.getTimeSignature())
                {
                    transportEvent.flags |= CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
                    transportEvent.tsig_num = (uint16_t) jlimit (1, 65535,
                                                                 signature->numerator);
                    transportEvent.tsig_denom = (uint16_t) jlimit (1, 65535,
                                                                   signature->denominator);
                }
                if (const auto loop = p.getLoopPoints())
                {
                    transportEvent.loop_start_beats = fixed (loop->ppqStart,
                                                              CLAP_BEATTIME_FACTOR);
                    transportEvent.loop_end_beats = fixed (loop->ppqEnd,
                                                            CLAP_BEATTIME_FACTOR);
                    if (const auto bpm = p.getBpm(); bpm.hasValue() && *bpm > 0.0)
                        if (const auto ppq = p.getPpqPosition())
                            if (const auto seconds = p.getTimeInSeconds())
                            {
                                const auto secondsPerBeat = 60.0 / *bpm;
                                transportEvent.loop_start_seconds = fixed (
                                    *seconds + (loop->ppqStart - *ppq) * secondsPerBeat,
                                    CLAP_SECTIME_FACTOR);
                                transportEvent.loop_end_seconds = fixed (
                                    *seconds + (loop->ppqEnd - *ppq) * secondsPerBeat,
                                    CLAP_SECTIME_FACTOR);
                            }
                }
                if (const auto barStart = p.getPpqPositionOfLastBarStart())
                    transportEvent.bar_start = fixed (*barStart, CLAP_BEATTIME_FACTOR);
                if (const auto bar = p.getBarCount())
                    transportEvent.bar_number = (int32_t) jlimit (
                        (int64_t) INT32_MIN, (int64_t) INT32_MAX, *bar);
                if (p.getIsPlaying()) transportEvent.flags |= CLAP_TRANSPORT_IS_PLAYING;
                if (p.getIsRecording()) transportEvent.flags |= CLAP_TRANSPORT_IS_RECORDING;
                if (p.getIsLooping()) transportEvent.flags |= CLAP_TRANSPORT_IS_LOOP_ACTIVE;
                return true;
            }

            static uint32_t CLAP_ABI inputSize (const clap_input_events_t* events)
            {
                return (uint32_t) static_cast<ClapPluginInstance*> (events->ctx)->inputEvents.size();
            }
            static const clap_event_header_t* CLAP_ABI inputGet (
                const clap_input_events_t* events, uint32_t index)
            {
                const auto& list = static_cast<ClapPluginInstance*> (events->ctx)->inputEvents;
                return index < list.size() ? list[index] : nullptr;
            }
            static uint32_t CLAP_ABI emptyInputSize (const clap_input_events_t*) { return 0; }
            static const clap_event_header_t* CLAP_ABI emptyInputGet (
                const clap_input_events_t*, uint32_t) { return nullptr; }
            static bool CLAP_ABI outputTryPush (const clap_output_events_t* events,
                                                const clap_event_header_t* header)
            {
                auto& self = *static_cast<ClapPluginInstance*> (events->ctx);
                if (header == nullptr || header->space_id != CLAP_CORE_EVENT_SPACE_ID) return false;
                if (header->type == CLAP_EVENT_MIDI && self.outputMidi != nullptr
                    && header->size >= sizeof (clap_event_midi_t))
                {
                    const auto& e = *reinterpret_cast<const clap_event_midi_t*> (header);
                    const auto bytes = jlimit (1, 3,
                        MidiMessage::getMessageLengthFromFirstByte (e.data[0]));
                    self.outputMidi->addEvent (e.data, bytes, (int) e.header.time);
                    return true;
                }
                if (header->type == CLAP_EVENT_MIDI2 && self.outputMidi != nullptr
                    && header->size >= sizeof (clap_event_midi2_t))
                {
                    const auto& e = *reinterpret_cast<const clap_event_midi2_t*> (header);
                    bool converted = false;
                    self.midi2OutputConverter.convert (
                        ump::View (e.data), (double) e.header.time,
                        [&] (const ump::BytesOnGroup& bytes, double)
                        {
                            if (bytes.bytes.empty()
                                || bytes.bytes.size() > (size_t) INT32_MAX)
                                return;
                            self.outputMidi->addEvent (
                                reinterpret_cast<const uint8_t*> (bytes.bytes.data()),
                                (int) bytes.bytes.size(), (int) e.header.time);
                            converted = true;
                        });
                    return converted;
                }
                if (header->type == CLAP_EVENT_MIDI_SYSEX && self.outputMidi != nullptr
                    && header->size >= sizeof (clap_event_midi_sysex_t))
                {
                    const auto& e = *reinterpret_cast<const clap_event_midi_sysex_t*> (header);
                    if (e.buffer == nullptr || e.size == 0 || e.size > maxSysexBytes) return false;
                    self.outputMidi->addEvent (e.buffer, (int) e.size, (int) e.header.time);
                    return true;
                }
                if ((header->type == CLAP_EVENT_NOTE_ON || header->type == CLAP_EVENT_NOTE_OFF)
                    && self.outputMidi != nullptr && header->size >= sizeof (clap_event_note_t))
                {
                    const auto& e = *reinterpret_cast<const clap_event_note_t*> (header);
                    const auto message = header->type == CLAP_EVENT_NOTE_ON
                        ? MidiMessage::noteOn (jlimit (1, 16, (int) e.channel + 1),
                                               jlimit (0, 127, (int) e.key), (float) e.velocity)
                        : MidiMessage::noteOff (jlimit (1, 16, (int) e.channel + 1),
                                                jlimit (0, 127, (int) e.key), (float) e.velocity);
                    self.outputMidi->addEvent (message, (int) e.header.time);
                    return true;
                }
                if (header->type == CLAP_EVENT_NOTE_EXPRESSION
                    && self.outputMidi != nullptr
                    && header->size >= sizeof (clap_event_note_expression_t))
                {
                    const auto& e = *reinterpret_cast<const clap_event_note_expression_t*> (header);
                    const auto channel = jlimit (1, 16, (int) e.channel + 1);
                    const auto sevenBit = jlimit (0, 127, roundToInt (e.value * 127.0));
                    Optional<MidiMessage> message;
                    if (e.expression_id == CLAP_NOTE_EXPRESSION_PRESSURE)
                        message = e.key >= 0
                            ? MidiMessage::aftertouchChange (channel, jlimit (0, 127, (int) e.key),
                                                             sevenBit)
                            : MidiMessage::channelPressureChange (channel, sevenBit);
                    else if (e.expression_id == CLAP_NOTE_EXPRESSION_BRIGHTNESS)
                        message = MidiMessage::controllerEvent (channel, 74, sevenBit);
                    else if (e.expression_id == CLAP_NOTE_EXPRESSION_EXPRESSION)
                        message = MidiMessage::controllerEvent (channel, 11, sevenBit);
                    else if (e.expression_id == CLAP_NOTE_EXPRESSION_PAN)
                        message = MidiMessage::controllerEvent (channel, 10, sevenBit);
                    else if (e.expression_id == CLAP_NOTE_EXPRESSION_VIBRATO)
                        message = MidiMessage::controllerEvent (channel, 1, sevenBit);
                    else if (e.expression_id == CLAP_NOTE_EXPRESSION_TUNING)
                    {
                        const auto range = self.midiExpressionChannels[(size_t) (channel - 1)].bendRange;
                        const auto wheel = roundToInt (8192.0 + 8192.0
                            * jlimit (-1.0, 1.0, e.value / jmax (1.0, range)));
                        message = MidiMessage::pitchWheel (channel, jlimit (0, 16383, wheel));
                    }
                    if (message.hasValue())
                    {
                        self.outputMidi->addEvent (*message, (int) e.header.time);
                        return true;
                    }
                    return false;
                }
                if (header->type == CLAP_EVENT_PARAM_VALUE
                    && header->size >= sizeof (clap_event_param_value_t))
                {
                    const auto& e = *reinterpret_cast<const clap_event_param_value_t*> (header);
                    if (const auto found = self.parametersById.find (e.param_id);
                        found != self.parametersById.end())
                        found->second->updateFromPlugin (e.value, true);
                    return true;
                }
                if ((header->type == CLAP_EVENT_PARAM_GESTURE_BEGIN
                     || header->type == CLAP_EVENT_PARAM_GESTURE_END)
                    && header->size >= sizeof (clap_event_param_gesture_t))
                {
                    const auto& e = *reinterpret_cast<const clap_event_param_gesture_t*> (header);
                    if (const auto found = self.parametersById.find (e.param_id);
                        found != self.parametersById.end())
                    {
                        if (header->type == CLAP_EVENT_PARAM_GESTURE_BEGIN)
                            found->second->beginChangeGesture();
                        else
                            found->second->endChangeGesture();
                    }
                    return true;
                }
                return false;
            }

            PluginDescription description;
            std::shared_ptr<ClapModule> module;
            std::shared_ptr<HostContext> host;
            const clap_plugin_t* plugin = nullptr;
            PluginLayout layout;
            const clap_plugin_audio_ports_t* audioPorts = nullptr;
            const clap_plugin_note_ports_t* notePorts = nullptr;
            const clap_plugin_params_t* pluginParams = nullptr;
            const clap_plugin_state_t* pluginState = nullptr;
            const clap_plugin_latency_t* pluginLatency = nullptr;
            const clap_plugin_tail_t* pluginTail = nullptr;
            const clap_plugin_gui_t* pluginGui = nullptr;
            std::unordered_map<clap_id, ClapParameter*> parametersById;
            std::vector<clap_event_param_value_t> parameterEvents;
            std::vector<clap_event_midi_t> midiEvents;
            std::vector<clap_event_midi2_t> midi2Events;
            std::vector<clap_event_note_t> noteEvents;
            std::vector<clap_event_note_expression_t> noteExpressionEvents;
            std::vector<clap_event_midi_sysex_t> sysexEvents;
            std::vector<uint8_t> sysexData;
            std::vector<const clap_event_header_t*> inputEvents;
            clap_input_events_t inputEventList {};
            clap_input_events_t emptyInputEventList {};
            clap_output_events_t outputEvents {};
            clap_event_transport_t transportEvent {};
            MidiBuffer* outputMidi = nullptr;
            ump::ToUMP2Converter midi2InputConverter;
            ump::ToBytestreamConverter midi2OutputConverter { (int) maxSysexBytes };
            std::vector<std::vector<float*>> inputChannelPointers, outputChannelPointers;
            std::vector<clap_audio_buffer_t> inputBuffers, outputBuffers;
            AudioBuffer<float> silentInputScratch, discardOutputScratch;
            struct MidiExpressionChannel
            {
                int rpnMsb = 127, rpnLsb = 127;
                double bendRange = 2.0;
            };
            std::array<MidiExpressionChannel, 16> midiExpressionChannels;
            std::atomic<Thread::ThreadID> audioThread {};
            std::atomic<bool> restartRequested { false }, flushRequested { false };
            std::atomic<bool> latencyUpdateRequested { false }, tailUpdateRequested { false };
            std::atomic<bool> lifecycleSuspended { false }, inProcess { false };
            std::atomic<bool> restartInProgress { false };
            std::atomic<bool> topologyAwaitingHost { false };
            std::atomic<bool> topologyCanResume { true };
            std::atomic<bool> parameterTopologyFrozen { false };
            std::atomic<bool> parameterTopologyChanging { false };
            std::atomic<bool> guiShowRequested { false }, guiHideRequested { false };
            std::atomic<bool> guiClosedRequested { false };
            std::atomic<bool> guiResizeRequested { false }, guiResizeHintsChanged { false };
            std::atomic<bool> embeddedGuiActive { false };
            std::atomic<Component*> activeGuiEditor { nullptr };
            std::atomic<uint32_t> requestedGuiWidth { 0 }, requestedGuiHeight { 0 };
            std::atomic<double> guiScale { 1.0 };
            std::atomic<uint32_t> parameterRescanFlags { 0 };
            std::atomic<uint32_t> audioPortRescanFlags { 0 }, notePortRescanFlags { 0 };
            std::atomic<uint32_t> pendingHostChanges { 0 };
            int64_t steadyTime = 0;
            double currentSampleRate = 0.0;
            int currentMaximumBlockSize = 1;
            String embeddedGuiApi, floatingGuiApi;
            PluginLayout pendingLayout;
            bool pendingLayoutValid = false;
            bool nativeEmbeddedGuiAvailable = false, nativeFloatingGuiAvailable = false;
            bool guiCreated = false, guiVisible = false;
            bool active = false, processing = false;
        };

       #if JUCE_MAC
        class ClapNativeGuiHost final : public NSViewComponent
        {
        public:
            ClapNativeGuiHost()
            {
                inner.addToDesktop (0);
                if (auto* peer = inner.getPeer()) setView (peer->getNativeHandle());
            }

            void* nativeParent() const noexcept { return getView(); }

        private:
            struct Inner final : Component
            {
                Inner() { setOpaque (true); }
                void paint (Graphics& graphics) override { graphics.fillAll (Colours::black); }
            };

            Inner inner;
        };
       #elif JUCE_WINDOWS
        class ClapNativeGuiHost final : public HWNDComponent
        {
        public:
            ClapNativeGuiHost()
            {
                inner.addToDesktop (0);
                if (auto* peer = inner.getPeer()) setHWND (peer->getNativeHandle());
            }

            void* nativeParent() const noexcept { return getHWND(); }

        private:
            struct Inner final : Component
            {
                Inner() { setOpaque (true); }
                void paint (Graphics& graphics) override { graphics.fillAll (Colours::black); }
            };

            Inner inner;
        };
       #elif JUCE_LINUX
        class ClapNativeGuiHost final : public XEmbedComponent
        {
        public:
            ClapNativeGuiHost() : XEmbedComponent (true, false) {}
            void* nativeParent()
            {
                return reinterpret_cast<void*> ((uintptr_t) getHostWindowID());
            }
        };
       #endif

       #if JUCE_MAC || JUCE_WINDOWS || JUCE_LINUX
        class ClapEmbeddedEditor final : public AudioProcessorEditor
        {
        public:
            explicit ClapEmbeddedEditor (ClapPluginInstance& instance)
                : AudioProcessorEditor (instance), owner (instance)
            {
                setOpaque (true);
                addAndMakeVisible (nativeHost);
                int width = 480, height = 240;
                opened = owner.openEmbeddedGui (this, nativeHost.nativeParent(),
                                                 currentScale(), width, height);
                if (opened)
                {
                    setSize (width, height);
                    owner.applyEmbeddedResizePolicy (*this);
                }
            }

            ~ClapEmbeddedEditor() override
            {
                owner.closeGui (this);
            }

            bool openedSuccessfully() const noexcept { return opened; }

            void paint (Graphics& graphics) override
            {
                graphics.fillAll (Colours::black);
            }

            void resized() override
            {
                nativeHost.setBounds (getLocalBounds());
               #if JUCE_LINUX
                nativeHost.updateEmbeddedBounds();
               #endif
                if (opened)
                    owner.resizeEmbeddedGui (getWidth(), getHeight(),
                                             currentScale());
            }

            void parentHierarchyChanged() override
            {
                if (opened)
                    owner.resizeEmbeddedGui (getWidth(), getHeight(),
                                             currentScale());
            }

        private:
            double currentScale() const
            {
                if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
                    return top->getDesktopScaleFactor();
                return getDesktopScaleFactor();
            }

            ClapPluginInstance& owner;
            ClapNativeGuiHost nativeHost;
            bool opened = false;
        };
       #endif

        class ClapFloatingEditor final : public AudioProcessorEditor
        {
        public:
            explicit ClapFloatingEditor (ClapPluginInstance& instance)
                : AudioProcessorEditor (instance), owner (instance)
            {
                setOpaque (true);
                setSize (420, 112);
                opened = owner.openFloatingGui (this);
            }

            ~ClapFloatingEditor() override
            {
                owner.closeGui (this);
            }

            bool openedSuccessfully() const noexcept { return opened; }

            void paint (Graphics& graphics) override
            {
                graphics.fillAll (Colour (0xff171922));
                graphics.setColour (Colour (0xfff1f2f7));
                graphics.setFont (FontOptions (16.0f, Font::bold));
                graphics.drawText (owner.isFloatingGuiVisible()
                        ? "Native CLAP editor opened in its own window"
                        : "Native CLAP editor is closed",
                    getLocalBounds().reduced (18).removeFromTop (30),
                    Justification::centredLeft);
                graphics.setColour (Colour (0xffa7adbd));
                graphics.setFont (FontOptions (13.0f));
                graphics.drawFittedText (
                    "Dish Soap keeps preset controls and automation here while the plugin owns its native window.",
                    getLocalBounds().reduced (18).withTrimmedTop (40),
                    Justification::topLeft, 2);
            }

            void parentHierarchyChanged() override
            {
                owner.updateFloatingGuiTransient (this);
            }

            void visibilityChanged() override
            {
                if (! opened) return;
                if (isShowing()) owner.requestGuiShow();
                else owner.requestGuiHide();
            }

        private:
            ClapPluginInstance& owner;
            bool opened = false;
        };

        AudioProcessorEditor* ClapPluginInstance::createEditor()
        {
           #if JUCE_MAC || JUCE_WINDOWS || JUCE_LINUX
            if (nativeEmbeddedGuiAvailable)
            {
                auto embedded = std::make_unique<ClapEmbeddedEditor> (*this);
                if (embedded->openedSuccessfully()) return embedded.release();
            }
           #endif
            if (! nativeFloatingGuiAvailable) return nullptr;
            auto editor = std::make_unique<ClapFloatingEditor> (*this);
            if (! editor->openedSuccessfully()) return nullptr;
            return editor.release();
        }

        ClapParameter::ClapParameter (ClapPluginInstance& o, clap_param_info_t i, double initial)
            : owner (o), info (i)
        {
            value.store (normalise (initial));
            pendingPlain.store (initial);
        }

        float ClapParameter::normalise (double plain) const
        {
            const auto width = info.max_value - info.min_value;
            return width > 0.0 ? (float) jlimit (0.0, 1.0, (plain - info.min_value) / width) : 0.0f;
        }

        double ClapParameter::denormalise (float normalised) const
        {
            auto plain = info.min_value + jlimit (0.0f, 1.0f, normalised)
                                         * (info.max_value - info.min_value);
            if ((info.flags & CLAP_PARAM_IS_STEPPED) != 0) plain = std::round (plain);
            return jlimit (info.min_value, info.max_value, plain);
        }

        void ClapParameter::setValue (float normalised)
        {
            value.store (jlimit (0.0f, 1.0f, normalised), std::memory_order_relaxed);
            pendingPlain.store (denormalise (normalised), std::memory_order_relaxed);
            pending.store (true, std::memory_order_release);
            owner.parameterWasSet();
        }

        float ClapParameter::getDefaultValue() const { return normalise (info.default_value); }

        String ClapParameter::getName (int maximumLength) const
        {
            auto result = text (info.module);
            if (result.isNotEmpty()) result += " / ";
            result += text (info.name);
            return result.substring (0, maximumLength);
        }

        String ClapParameter::getText (float normalised, int maximumLength) const
        {
            if (const auto* params = owner.params(); params != nullptr)
            {
                char output[256] {};
                if (params->value_to_text (owner.clapPlugin(), info.id,
                                           denormalise (normalised), output, sizeof (output)))
                    return text (output).substring (0, maximumLength);
            }
            return String (denormalise (normalised), 3).substring (0, maximumLength);
        }

        float ClapParameter::getValueForText (const String& input) const
        {
            if (const auto* params = owner.params(); params != nullptr)
            {
                double plain = 0.0;
                const auto utf8 = input.toUTF8();
                if (params->text_to_value (owner.clapPlugin(), info.id, utf8.getAddress(), &plain))
                    return normalise (plain);
            }
            return normalise (input.getDoubleValue());
        }

        int ClapParameter::getNumSteps() const
        {
            if ((info.flags & CLAP_PARAM_IS_STEPPED) == 0)
                return AudioProcessor::getDefaultNumParameterSteps();
            return jlimit (2, AudioProcessor::getDefaultNumParameterSteps(),
                           roundToInt (info.max_value - info.min_value) + 1);
        }

        bool ClapParameter::isDiscrete() const
        {
            return (info.flags & CLAP_PARAM_IS_STEPPED) != 0;
        }

        bool ClapParameter::isAutomatable() const
        {
            return (info.flags & CLAP_PARAM_IS_AUTOMATABLE) != 0
                && (info.flags & CLAP_PARAM_IS_READONLY) == 0;
        }

        bool ClapParameter::takePending (clap_event_param_value_t& event)
        {
            if (! pending.exchange (false, std::memory_order_acq_rel)) return false;
            event = {};
            event.header = { sizeof (event), 0, CLAP_CORE_EVENT_SPACE_ID,
                             CLAP_EVENT_PARAM_VALUE, 0 };
            event.param_id = info.id;
            event.cookie = info.cookie;
            event.note_id = -1;
            event.port_index = event.channel = event.key = -1;
            event.value = pendingPlain.load (std::memory_order_relaxed);
            return true;
        }

        void ClapParameter::updateFromPlugin (double plain, bool notify)
        {
            const auto normalised = normalise (plain);
            value.store (normalised, std::memory_order_relaxed);
            if (notify) sendValueChangedMessageToListeners (normalised);
        }

        ClapPluginInstance* ownerOf (const clap_host_t* host)
        {
            return static_cast<HostContext*> (host->host_data)->owner.load (
                std::memory_order_acquire);
        }

        // These lambdas leave out CLAP_ABI: MSVC rejects a calling convention
        // after a lambda's parameters, and one that captures nothing converts
        // to the function type CLAP asks for without it.
        const clap_host_log_t hostLog {
            [] (const clap_host_t*, clap_log_severity severity, const char* message)
            {
                Logger::writeToLog ("CLAP[" + String (severity) + "]: " + text (message));
            } };
        const clap_host_thread_check_t hostThreadCheck {
            [] (const clap_host_t*) { return MessageManager::getInstance()->isThisTheMessageThread(); },
            [] (const clap_host_t* host)
            {
                if (auto* owner = ownerOf (host)) return owner->isAudioThread();
                return false;
            } };
        const clap_host_params_t hostParams {
            [] (const clap_host_t* host, clap_param_rescan_flags flags)
            { if (auto* owner = ownerOf (host)) owner->requestParameterRescan (flags); },
            [] (const clap_host_t*, clap_id, clap_param_clear_flags) {},
            [] (const clap_host_t* host)
            { if (auto* owner = ownerOf (host)) owner->requestParamFlush(); } };
        const clap_host_state_t hostState {
            [] (const clap_host_t* host)
            {
                if (auto* owner = ownerOf (host))
                    owner->updateHostDisplay (
                        AudioProcessor::ChangeDetails{}.withNonParameterStateChanged (true));
            } };
        const clap_host_latency_t hostLatency {
            [] (const clap_host_t* host)
            { if (auto* owner = ownerOf (host)) owner->requestLatencyUpdate(); } };
        const clap_host_tail_t hostTail {
            [] (const clap_host_t* host)
            { if (auto* owner = ownerOf (host)) owner->requestTailUpdate(); } };
        const clap_host_note_ports_t hostNotePorts {
            [] (const clap_host_t*) -> uint32_t
            {
                return CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI
                    | CLAP_NOTE_DIALECT_MIDI_MPE | CLAP_NOTE_DIALECT_MIDI2;
            },
            [] (const clap_host_t* host, uint32_t flags)
            { if (auto* owner = ownerOf (host)) owner->requestNotePortRescan (flags); } };
        const clap_host_audio_ports_t hostAudioPorts {
            [] (const clap_host_t*, uint32_t flag)
            {
                constexpr uint32_t supported = CLAP_AUDIO_PORTS_RESCAN_NAMES
                    | CLAP_AUDIO_PORTS_RESCAN_FLAGS | CLAP_AUDIO_PORTS_RESCAN_CHANNEL_COUNT
                    | CLAP_AUDIO_PORTS_RESCAN_PORT_TYPE
                    | CLAP_AUDIO_PORTS_RESCAN_IN_PLACE_PAIR | CLAP_AUDIO_PORTS_RESCAN_LIST;
                return flag != 0 && (flag & ~supported) == 0;
            },
            [] (const clap_host_t* host, uint32_t flags)
            { if (auto* owner = ownerOf (host)) owner->requestAudioPortRescan (flags); } };
        const clap_host_gui_t hostGui {
            [] (const clap_host_t* host)
            { if (auto* owner = ownerOf (host)) owner->requestGuiResizeHintsChanged(); },
            [] (const clap_host_t* host, uint32_t width, uint32_t height)
            {
                if (auto* owner = ownerOf (host)) return owner->requestGuiResize (width, height);
                return false;
            },
            [] (const clap_host_t* host)
            {
                if (auto* owner = ownerOf (host)) return owner->requestGuiShow();
                return false;
            },
            [] (const clap_host_t* host)
            {
                if (auto* owner = ownerOf (host)) return owner->requestGuiHide();
                return false;
            },
            [] (const clap_host_t* host, bool wasDestroyed)
            { if (auto* owner = ownerOf (host)) owner->notifyGuiClosed (wasDestroyed); } };

        HostContext::HostContext()
        {
            host.clap_version = CLAP_VERSION_INIT;
            host.host_data = this;
            host.name = "Dish Soap";
            host.vendor = "Dish Soap";
            host.url = "https://github.com/Dish-Soap-Apps/DishSoapDaw";
           #ifdef JUCE_APPLICATION_VERSION_STRING
            host.version = JUCE_APPLICATION_VERSION_STRING;
           #else
            host.version = "0.1.1";
           #endif
            host.get_extension = [] (const clap_host_t*, const char* id) -> const void*
            {
                if (std::strcmp (id, CLAP_EXT_LOG) == 0) return &hostLog;
                if (std::strcmp (id, CLAP_EXT_THREAD_CHECK) == 0) return &hostThreadCheck;
                if (std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &hostParams;
                if (std::strcmp (id, CLAP_EXT_STATE) == 0) return &hostState;
                if (std::strcmp (id, CLAP_EXT_LATENCY) == 0) return &hostLatency;
                if (std::strcmp (id, CLAP_EXT_TAIL) == 0) return &hostTail;
                if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0) return &hostNotePorts;
                if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &hostAudioPorts;
                if (std::strcmp (id, CLAP_EXT_GUI) == 0) return &hostGui;
                return nullptr;
            };
            host.request_restart = [] (const clap_host_t* h)
            { if (auto* instance = ownerOf (h)) instance->requestRestart(); };
            host.request_process = [] (const clap_host_t* h)
            { if (auto* instance = ownerOf (h)) instance->parameterWasSet(); };
            host.request_callback = [] (const clap_host_t* h)
            { if (auto* instance = ownerOf (h)) instance->requestMainThreadCallback(); };
        }

        PluginLayout queryLayout (const clap_plugin_t* plugin)
        {
            PluginLayout result;
            if (const auto* ports = static_cast<const clap_plugin_audio_ports_t*> (
                    plugin->get_extension (plugin, CLAP_EXT_AUDIO_PORTS)))
            {
                auto read = [&] (bool input, std::vector<Port>& destination)
                {
                    const auto count = ports->count (plugin, input);
                    for (uint32_t i = 0; i < count; ++i)
                    {
                        clap_audio_port_info_t info {};
                        if (ports->get (plugin, i, input, &info) && info.channel_count > 0)
                            destination.push_back ({ text (info.name), (int) info.channel_count });
                    }
                };
                read (true, result.inputs);
                read (false, result.outputs);
            }
            if (const auto* notes = static_cast<const clap_plugin_note_ports_t*> (
                    plugin->get_extension (plugin, CLAP_EXT_NOTE_PORTS)))
            {
                result.noteInput = notes->count (plugin, true) > 0;
                result.noteOutput = notes->count (plugin, false) > 0;
                if (result.noteInput)
                {
                    clap_note_port_info_t info {};
                    if (notes->get (plugin, 0, true, &info))
                    {
                        constexpr uint32_t supportedByHost = CLAP_NOTE_DIALECT_CLAP
                            | CLAP_NOTE_DIALECT_MIDI | CLAP_NOTE_DIALECT_MIDI_MPE
                            | CLAP_NOTE_DIALECT_MIDI2;
                        const auto available = info.supported_dialects & supportedByHost;
                        auto selected = info.preferred_dialect & available;
                        if (selected == 0)
                        {
                            if ((available & CLAP_NOTE_DIALECT_CLAP) != 0)
                                selected = CLAP_NOTE_DIALECT_CLAP;
                            else if ((available & CLAP_NOTE_DIALECT_MIDI2) != 0)
                                selected = CLAP_NOTE_DIALECT_MIDI2;
                            else if ((available & CLAP_NOTE_DIALECT_MIDI_MPE) != 0)
                                selected = CLAP_NOTE_DIALECT_MIDI_MPE;
                            else if ((available & CLAP_NOTE_DIALECT_MIDI) != 0)
                                selected = CLAP_NOTE_DIALECT_MIDI;
                        }
                        result.inputUsesClapNotes = selected == CLAP_NOTE_DIALECT_CLAP;
                        result.inputUsesMidi2 = selected == CLAP_NOTE_DIALECT_MIDI2;
                    }
                }
            }
            return result;
        }

        const clap_plugin_descriptor_t* findDescriptor (const ClapModule& module,
                                                        const PluginDescription& wanted)
        {
            const auto count = module.factory->get_plugin_count (module.factory);
            for (uint32_t i = 0; i < count; ++i)
                if (const auto* descriptor = module.factory->get_plugin_descriptor (module.factory, i))
                    if (String (descriptor->id).hashCode() == wanted.uniqueId
                        && text (descriptor->name).equalsIgnoreCase (wanted.name)
                        && text (descriptor->vendor).equalsIgnoreCase (wanted.manufacturerName))
                        return descriptor;
            return nullptr;
        }
    }

    String ClapPluginFormat::getName() const { return "CLAP"; }

    void ClapPluginFormat::findAllTypesForFile (OwnedArray<PluginDescription>& results,
                                                 const String& identifier)
    {
        String error;
        const File file (identifier);
        auto module = ClapModule::open (file, error);
        if (module == nullptr) return;
        const auto count = jmin ((uint32_t) 512,
                                module->factory->get_plugin_count (module->factory));
        for (uint32_t i = 0; i < count; ++i)
        {
            const auto* descriptor = module->factory->get_plugin_descriptor (module->factory, i);
            if (descriptor == nullptr || descriptor->id == nullptr || descriptor->name == nullptr
                || ! clap_version_is_compatible (descriptor->clap_version))
                continue;
            auto description = std::make_unique<PluginDescription>();
            description->name = text (descriptor->name);
            description->descriptiveName = description->name;
            description->pluginFormatName = getName();
            description->category = categoryFor (*descriptor);
            description->manufacturerName = text (descriptor->vendor);
            description->version = text (descriptor->version);
            description->fileOrIdentifier = identifier;
            description->lastFileModTime = file.getLastModificationTime();
            description->lastInfoUpdateTime = Time::getCurrentTime();
            description->uniqueId = String (descriptor->id).hashCode();
            description->deprecatedUid = description->uniqueId;
            description->isInstrument = hasFeature (*descriptor, CLAP_PLUGIN_FEATURE_INSTRUMENT);
            description->numInputChannels = description->isInstrument ? 0 : 2;
            description->numOutputChannels = hasFeature (*descriptor, CLAP_PLUGIN_FEATURE_NOTE_EFFECT)
                ? 0 : 2;
            description->hasSharedContainer = count > 1;
            results.add (description.release());
        }
    }

    bool ClapPluginFormat::fileMightContainThisPluginType (const String& identifier)
    {
        const File file (identifier);
        return file.hasFileExtension ("clap") && (file.existsAsFile() || file.isDirectory());
    }

    String ClapPluginFormat::getNameOfPluginFromIdentifier (const String& identifier)
    {
        return File (identifier).getFileNameWithoutExtension();
    }

    bool ClapPluginFormat::pluginNeedsRescanning (const PluginDescription& description)
    {
        return File (description.fileOrIdentifier).getLastModificationTime()
            != description.lastFileModTime;
    }

    bool ClapPluginFormat::doesPluginStillExist (const PluginDescription& description)
    {
        const File file (description.fileOrIdentifier);
        return file.existsAsFile() || file.isDirectory();
    }

    StringArray ClapPluginFormat::searchPathsForPlugins (const FileSearchPath& paths,
                                                          bool recursive, bool)
    {
        StringArray result;
        for (int i = 0; i < paths.getNumPaths(); ++i)
        {
            Array<File> found;
            paths[i].findChildFiles (found, File::findFilesAndDirectories, recursive, "*.clap");
            for (const auto& file : found) result.addIfNotAlreadyThere (file.getFullPathName());
        }
        return result;
    }

    FileSearchPath ClapPluginFormat::getDefaultLocationsToSearch()
    {
        FileSearchPath paths;
       #if JUCE_MAC
        paths.add (File ("/Library/Audio/Plug-Ins/CLAP"));
        paths.add (File::getSpecialLocation (File::userHomeDirectory)
                       .getChildFile ("Library/Audio/Plug-Ins/CLAP"));
       #elif JUCE_WINDOWS
        paths.add (File (SystemStats::getEnvironmentVariable ("COMMONPROGRAMFILES", {}))
                       .getChildFile ("CLAP"));
        paths.add (File (SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {}))
                       .getChildFile ("Programs/Common/CLAP"));
       #else
        paths.add (File::getSpecialLocation (File::userHomeDirectory).getChildFile (".clap"));
        paths.add (File ("/usr/lib/clap"));
       #endif
        StringArray environmentPaths;
       #if JUCE_WINDOWS
        constexpr const char* pathSeparator = ";";
       #else
        constexpr const char* pathSeparator = ":";
       #endif
        environmentPaths.addTokens (SystemStats::getEnvironmentVariable ("CLAP_PATH", {}),
                                    pathSeparator, "\"");
        for (const auto& path : environmentPaths) paths.add (File (path));
        return paths;
    }

    void ClapPluginFormat::createPluginInstance (const PluginDescription& description,
                                                  double sampleRate, int blockSize,
                                                  PluginCreationCallback callback)
    {
        String error;
        auto module = ClapModule::open (File (description.fileOrIdentifier), error);
        if (module == nullptr)
        {
            callback (nullptr, error);
            return;
        }
        const auto* descriptor = findDescriptor (*module, description);
        if (descriptor == nullptr)
        {
            callback (nullptr, "CLAP plugin descriptor is no longer present in the module");
            return;
        }
        auto host = std::make_shared<HostContext>();
        const auto* plugin = module->factory->create_plugin (module->factory, &host->host,
                                                              descriptor->id);
        if (plugin == nullptr || plugin->init == nullptr || plugin->destroy == nullptr
            || plugin->activate == nullptr || plugin->deactivate == nullptr
            || plugin->start_processing == nullptr || plugin->stop_processing == nullptr
            || plugin->reset == nullptr || plugin->process == nullptr
            || plugin->get_extension == nullptr || plugin->on_main_thread == nullptr)
        {
            if (plugin != nullptr && plugin->destroy != nullptr) plugin->destroy (plugin);
            callback (nullptr, "CLAP plugin exposes an incomplete core interface");
            return;
        }
        if (! plugin->init (plugin))
        {
            plugin->destroy (plugin);
            callback (nullptr, "CLAP plugin initialization failed");
            return;
        }

        auto instance = std::make_unique<ClapPluginInstance> (
            description, std::move (module), std::move (host), plugin, queryLayout (plugin));
        instance->setRateAndBufferSizeDetails (sampleRate, blockSize);
        callback (std::move (instance), {});
    }

    void addClapFormatToManager (AudioPluginFormatManager& manager)
    {
        manager.addFormat (std::make_unique<ClapPluginFormat>());
    }
}
